#include "server.hpp"
#include "pad.hpp"
#include "log.hpp"
#include "mem.hpp"
#include "menu.hpp"
#include "freecam.hpp"
#include "spawn.hpp"
#include "anchorprobe.hpp"
#include "voidmap.hpp"
#include "abyss.hpp"
#include "overlay.hpp"
#include "game.hpp"
#include "control.hpp"
#include <cstring>

/* nn::socket C API (exported by sdk, already initialized by the game). */
extern "C" {
    struct oot_sockaddr_in { u8 len; u8 family; u16 port; u32 addr; u8 zero[8]; };
    struct oot_pollfd { s32 fd; s16 events; s16 revents; };
    s32 nnsocketSocket(s32 domain, s32 type, s32 protocol);
    s32 nnsocketBind(s32 fd, const void* addr, u32 len);
    s32 nnsocketListen(s32 fd, s32 backlog);
    s32 nnsocketAccept(s32 fd, void* addr, u32* len);
    s64 nnsocketRecv(s32 fd, void* buf, u64 len, s32 flags);
    s64 nnsocketSend(s32 fd, const void* buf, u64 len, s32 flags);
    s32 nnsocketPoll(oot_pollfd* fds, u64 nfds, s32 timeout);
    s32 nnsocketClose(s32 fd);
    s32 nnsocketSetSockOpt(s32 fd, s32 level, s32 option, const void* value, u32 len);
    s32 nnsocketGetLastErrno();
}

namespace oot::server {

    namespace {

        constexpr u16 FirstPort = 7331, LastPort = 7340;
        u16 s_Port;
        constexpr s32 AF_INET_ = 2, SOCK_STREAM_ = 1, SOL_SOCKET_ = 0xffff;
        constexpr s16 POLLIN_ = 1, POLLERR_ = 8, POLLHUP_ = 0x10, POLLNVAL_ = 0x20;
        constexpr u64 RxSize = 512 << 10;
        constexpr u64 TxSize = 0x10100;
        constexpr u32 MaxRead = 0x10000;

        enum Cmd : u8 { Ping = 1, Read = 2, Write = 3, Status = 4, TasLoad = 5, TasPlay = 6, TasStop = 7, Pad = 8,
                       Batch = 9, Scan = 10, RecStart = 11, RecStop = 12, PlayFile = 13, Menu = 14, OverlayInfo = 15, Link = 16,
                       Teleport = 17, Physics = 18, Health = 19, Pause = 20, Step = 21, PatternSearch = 22, Air = 23, PhysicsList = 24, Freecam = 25, Spawn = 26, Toggle = 27, TickWrite = 28, AnchorProbe = 29, VoidMap = 30 };
        enum Result : u8 { Ok = 0, BadCommand = 1, BadArgs = 2, BadAddress = 3 };

        s32 s_Listen = -1;
        s32 s_Client = -1;
        u64 s_RetryFrame;
        u8 s_Rx[RxSize];
        u64 s_RxUsed;
        u8 s_Tx[TxSize];
        u8 s_Batch[0x10000];
        constexpr u32 MaxScan = 0x2000;
        u64 s_ScanOut[MaxScan];

        /* Pattern search: find a base where element[index] == value for a list of known pairs. */
        struct PatternPair { u32 index; u32 value; };
        constexpr u32 MaxPairs = 0x4000;
        PatternPair s_Pairs[MaxPairs];

        u32 ElementAt(u64 base, u32 mode, u32 stride, u32 index) {
            if (mode == 1) return (reinterpret_cast<const u8*>(base)[index >> 3] >> (index & 7)) & 1;
            u64 a = base + u64(index) * stride;
            switch (mode) {
                case 0: return *reinterpret_cast<const u8*>(a);
                case 2: return *reinterpret_cast<const u32*>(a);
                default: return *reinterpret_cast<const u16*>(a);
            }
        }

        u16 Htons(u16 v) { return static_cast<u16>((v >> 8) | (v << 8)); }

        void CloseClient() {
            if (s_Client >= 0) nnsocketClose(s_Client);
            s_Client = -1;
            s_RxUsed = 0;
        }

        int s_Failures;

        bool Fail(const char* step, s32 fd) {
            if (s_Failures++ < 5) {
                Line l; l << "[oottools] server " << step << " failed, errno="; l.Dec(nnsocketGetLastErrno());
            }
            if (fd >= 0) nnsocketClose(fd);
            return false;
        }

        bool StartListening() {
            /* No SO_REUSEADDR: after a game restart inside the emulator the old listening socket
               survives on the host and keeps the port, where either bind or listen fails. Take the
               next port with a fresh socket. */
            for (u16 port = FirstPort; port <= LastPort; port++) {
                s32 fd = nnsocketSocket(AF_INET_, SOCK_STREAM_, 0);
                if (fd < 0) return Fail("socket", -1);
                oot_sockaddr_in a{};
                a.len = sizeof(a);
                a.family = AF_INET_;
                a.port = Htons(port);
                a.addr = 0;
                if (nnsocketBind(fd, &a, sizeof(a)) == 0 && nnsocketListen(fd, 1) == 0) {
                    s_Listen = fd;
                    s_Port = port;
                    Line l; l << "[oottools] server listening on port "; l.Dec(s_Port);
                    return true;
                }
                nnsocketClose(fd);
            }
            return Fail("bind/listen on every port", -1);
        }

        bool Readable(s32 fd) {
            oot_pollfd p{fd, POLLIN_, 0};
            return nnsocketPoll(&p, 1, 0) > 0 && (p.revents & POLLIN_);
        }

        /* POLLIN, or hangup/error (Lichii reports a closed peer as POLLHUP without POLLIN). */
        bool ReadableOrClosed(s32 fd, bool& closed) {
            oot_pollfd p{fd, POLLIN_, 0};
            closed = false;
            if (nnsocketPoll(&p, 1, 0) <= 0) return false;
            closed = (p.revents & (POLLERR_ | POLLHUP_ | POLLNVAL_)) && !(p.revents & POLLIN_);
            return true;
        }

        bool SendAll(const void* data, u64 size) {
            auto p = static_cast<const u8*>(data);
            while (size) {
                s64 n = nnsocketSend(s_Client, p, size, 0);
                if (n <= 0) return false;
                p += n;
                size -= static_cast<u64>(n);
            }
            return true;
        }

        void Reply(Result r, const void* payload = nullptr, u32 size = 0) {
            u32 len = size + 1;
            memcpy(s_Tx, &len, 4);
            s_Tx[4] = r;
            if (size) memcpy(s_Tx + 5, payload, size);
            if (!SendAll(s_Tx, size + 5)) CloseClient();
        }

        using mem::Accessible;

        template<typename T>
        T Get(const u8* p) { T v; memcpy(&v, p, sizeof(T)); return v; }

        void Handle(u8 cmd, const u8* p, u32 size) {
            switch (cmd) {
                case Ping: {
                    static const char pong[] = "oottools 1";
                    Reply(Ok, pong, sizeof(pong) - 1);
                    return;
                }
                case Read: {
                    if (size != 12) return Reply(BadArgs);
                    u64 addr = Get<u64>(p);
                    u32 n = Get<u32>(p + 8);
                    if (n > MaxRead) return Reply(BadArgs);
                    if (!Accessible(addr, n, Perm_R)) return Reply(BadAddress);
                    return Reply(Ok, reinterpret_cast<const void*>(addr), n);
                }
                case Write: {
                    if (size < 8) return Reply(BadArgs);
                    u64 addr = Get<u64>(p);
                    u32 n = size - 8;
                    if (!Accessible(addr, n, Perm_Rw)) return Reply(BadAddress);
                    memcpy(reinterpret_cast<void*>(addr), p + 8, n);
                    return Reply(Ok);
                }
                case Status: {
                    struct {
                        u64 main_base, main_size, heap_base, heap_size, frames, polls;
                        u32 tas_state, tas_frame, tas_length, layout_ok;
                    } s{};
                    auto& m = exl::util::GetMainModuleInfo();
                    s.main_base = m.m_Total.m_Start;
                    s.main_size = m.m_Total.m_Size;
                    s.heap_base = exl::util::mem_layout::s_Heap.m_Start;
                    s.heap_size = exl::util::mem_layout::s_Heap.m_Size;
                    s.frames = GetFrame();
                    s.polls = pad::GetPollCount();
                    s.tas_state = static_cast<u32>(pad::GetTasState());
                    s.tas_frame = pad::GetTasFrame();
                    s.tas_length = pad::GetTasLength();
                    s.layout_ok = pad::LayoutConfirmed();
                    return Reply(Ok, &s, sizeof(s));
                }
                case TasLoad: {
                    s32 n = pad::LoadScript(reinterpret_cast<const char*>(p), size);
                    return Reply(Ok, &n, sizeof(n));
                }
                case TasPlay: pad::Play(); return Reply(Ok);
                case TasStop: pad::Stop(); return Reply(Ok);
                case Pad: {
                    pad::State states[16];
                    int n = 0;
                    pad::CopyLastReal(states, 16, &n);
                    return Reply(Ok, states, n * sizeof(pad::State));
                }
                case Batch: {
                    /* u32 count, then count x (u64 addr, u32 size); reply: per item u8 ok + data when ok. */
                    if (size < 4) return Reply(BadArgs);
                    u32 count = Get<u32>(p);
                    if (size != 4 + count * 12ull) return Reply(BadArgs);
                    u64 out = 0;
                    for (u32 i = 0; i < count; i++) {
                        u64 addr = Get<u64>(p + 4 + i * 12);
                        u32 n = Get<u32>(p + 12 + i * 12);
                        if (out + 1 + n > sizeof(s_Batch)) return Reply(BadArgs);
                        bool ok = Accessible(addr, n, Perm_R);
                        s_Batch[out++] = ok;
                        if (ok) { memcpy(s_Batch + out, reinterpret_cast<const void*>(addr), n); out += n; }
                    }
                    return Reply(Ok, s_Batch, static_cast<u32>(out));
                }
                case Scan: {
                    /* u8 kind (0 u32, 1 u64, 2 f32, 3 f64), u8 align, u16 pad, u32 max, u64 lo, u64 hi, u64 start, u64 end.
                       start = end = 0 scans the heap. Runs inside one frame. */
                    if (size != 40) return Reply(BadArgs);
                    u8 kind = p[0];
                    u64 align = p[1] ? p[1] : 4;
                    u32 max = Get<u32>(p + 4);
                    u64 lo = Get<u64>(p + 8), hi = Get<u64>(p + 16), start = Get<u64>(p + 24), end = Get<u64>(p + 32);
                    if (!start && !end) { start = exl::util::mem_layout::s_Heap.m_Start; end = exl::util::mem_layout::s_Heap.GetEnd(); }
                    if (kind > 3) return Reply(BadArgs);
                    if (max > MaxScan) max = MaxScan;
                    float flo = 0, fhi = 0;
                    double dlo = 0, dhi = 0;
                    { u32 a = u32(lo), b = u32(hi); memcpy(&flo, &a, 4); memcpy(&fhi, &b, 4); }
                    memcpy(&dlo, &lo, 8);
                    memcpy(&dhi, &hi, 8);
                    u32 found = 0;
                    u64 addr = start;
                    while (addr < end && found < max) {
                        MemoryInfo info{};
                        u32 page = 0;
                        if (R_FAILED(svcQueryMemory(&info, &page, addr))) break;
                        u64 regionEnd = info.addr + info.size;
                        if (regionEnd <= addr) break;
                        if (info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw) {
                            u64 rs = (addr + align - 1) & ~(align - 1);
                            u64 re = regionEnd < end ? regionEnd : end;
                            for (u64 a = rs; a + (kind & 1 ? 8 : 4) <= re && found < max; a += align) {
                                bool hit;
                                switch (kind) {
                                    case 0: { u32 v = *reinterpret_cast<const u32*>(a); hit = v >= lo && v <= hi; break; }
                                    case 1: { u64 v = *reinterpret_cast<const u64*>(a); hit = v >= lo && v <= hi; break; }
                                    case 2: { float v = *reinterpret_cast<const float*>(a); hit = v >= flo && v <= fhi; break; }
                                    default: { double v = *reinterpret_cast<const double*>(a); hit = v >= dlo && v <= dhi; break; }
                                }
                                if (hit) s_ScanOut[found++] = a;
                            }
                        }
                        addr = regionEnd;
                    }
                    return Reply(Ok, s_ScanOut, found * 8);
                }
                case RecStart: pad::RecordStart(); return Reply(Ok);
                case RecStop: {
                    u64 n = 0;
                    const char* text = pad::RecordStop(&n);
                    u32 len = static_cast<u32>(n) + 1;
                    u8 hdr[5];
                    memcpy(hdr, &len, 4);
                    hdr[4] = Ok;
                    if (!SendAll(hdr, 5) || !SendAll(text, n)) CloseClient();
                    return;
                }
                case PlayFile: {
                    char path[256];
                    if (size == 0 || size >= sizeof(path)) return Reply(BadArgs);
                    memcpy(path, p, size);
                    path[size] = 0;
                    s32 n = pad::PlayFile(path);
                    return Reply(Ok, &n, sizeof(n));
                }
                case Menu: menu::Toggle(); return Reply(Ok);
                case OverlayInfo: {
                    auto info = overlay::GetInfo();
                    return Reply(Ok, &info, sizeof(info));
                }
                case Link: {
                    auto li = game::ReadLink();
                    return Reply(Ok, &li, sizeof(li));
                }
                case Teleport: {
                    if (size != 12) return Reply(BadArgs);
                    float pos[3];
                    memcpy(pos, p, 12);
                    return Reply(game::Teleport(pos) ? Ok : BadAddress);
                }
                case Physics: {
                    s32 n = game::FindPhysics(size > 0 && p[0]);
                    return Reply(Ok, &n, sizeof(n));
                }
                case Health: {
                    s32 hp[2] = {-1, -1};
                    if (size > 0 && p[0]) game::RefillHealth();
                    game::ReadHealth(&hp[0], &hp[1]);
                    return Reply(Ok, hp, sizeof(hp));
                }
                case Pause: {
                    if (size > 0) control::SetPaused(p[0] != 0);
                    u8 paused = control::Paused();
                    return Reply(Ok, &paused, 1);
                }
                case Step: {
                    u32 n = size >= 4 ? Get<u32>(p) : 1;
                    control::Step(n);
                    return Reply(Ok);
                }
                case Air: {
                    /* u8 airJump, u8 steer, u16 pad, f32 launch, f32 gravityPerFrame, f32 steerSpeed */
                    if (size != 16) return Reply(BadArgs);
                    float f[3];
                    memcpy(f, p + 4, 12);
                    menu::SetAir(p[0], p[1], f[0], f[1], f[2]);
                    return Reply(Ok);
                }
                case Freecam: {
                    /* u8 op (0 off, 1 on, 2 move: f32 dx dy dz yaw pitch, 3 status) */
                    if (size >= 1 && p[0] < 2) freecam::SetActive(p[0] == 1);
                    if (size == 21 && p[0] == 2) {
                        float f[5];
                        memcpy(f, p + 1, 20);
                        freecam::Move(f, f[3], f[4]);
                    }
                    auto d = freecam::GetDebug();
                    return Reply(Ok, &d, sizeof(d));
                }
                case AnchorProbe: {
                    /* u32 calls, u32 moves, u32 hitAttr, u32 phase, f32 point[3], u8 moved, u8 checkOff, u8 valid, u8 reset,
                       f32 distance3d, f32 sideways, f32 link[3], u32 abyssCount, u32 abyssBlocked */
                    struct Out { u32 calls, moves, attr, phase; float point[3]; u8 moved, checkOff, valid, reset; float distance, sideways; float link[3]; u32 abyss, blocked; } o{};
                    const auto& st = anchorprobe::Last();
                    o.calls = anchorprobe::Calls(); o.moves = anchorprobe::Moves(); o.attr = st.hitAttr; o.phase = st.phase;
                    for (int i = 0; i < 3; i++) o.point[i] = st.point[i];
                    o.moved = st.moved; o.checkOff = st.checkOff; o.valid = st.valid; o.reset = st.reset;
                    o.distance = st.distance; o.sideways = st.sideways;
                    auto li = game::ReadLink();
                    if (li.valid) for (int i = 0; i < 3; i++) o.link[i] = li.pos[i];
                    o.abyss = abyss::Count(); o.blocked = abyss::Blocked();
                    return Reply(Ok, &o, sizeof(o));
                }
                case VoidMap: {
                    /* u8 op: 0 start (f32 center[3], f32 half, f32 step, u32 raysPerFrame), 1 stop,
                       2 fetch (u32 first): u32 status, done, total, side, f32 center[3], half, step, u32 count, then samples */
                    if (size < 1) return Reply(BadArgs);
                    if (p[0] == 0) {
                        if (size != 25) return Reply(BadArgs);
                        float f[5];
                        memcpy(f, p + 1, 20);
                        voidmap::Start(f, f[3], f[4], Get<u32>(p + 21));
                        return Reply(Ok);
                    }
                    if (p[0] == 1) { voidmap::Stop(); return Reply(Ok); }
                    if (p[0] == 6 && size == 49) {
                        /* plane: f32 origin[3], u[3], v[3], u32 nu, nv, raysPerFrame */
                        float f[9];
                        memcpy(f, p + 1, 36);
                        voidmap::StartPlane(f, f + 3, f + 6, Get<u32>(p + 37), Get<u32>(p + 41), Get<u32>(p + 45));
                        return Reply(Ok);
                    }
                    if (p[0] == 4 && size >= 13 && (size - 13) % 12 == 0) {
                        /* ground test: u32 first, u32 raysPerFrame, u32 pad, then f32 xyz points */
                        u32 n = (size - 13) / 12;
                        static float pts[MaxRead / 12 + 1][3];
                        if (n > sizeof(pts) / 12) return Reply(BadArgs);
                        memcpy(pts, p + 13, n * 12);
                        return Reply(voidmap::AddDown(Get<u32>(p + 1), &pts[0][0], n, Get<u32>(p + 5)) ? Ok : BadArgs);
                    }
                    if (p[0] == 5 && size == 5) {
                        /* ground test results from u32 first: u32 total, done, count, then f32 hit y (NaN = none) */
                        u32 total = voidmap::DownTotal(), done = voidmap::DownDone(), first = Get<u32>(p + 1);
                        constexpr u32 FitD = (TxSize - 32) / 4;
                        u32 count = first < done ? (done - first < FitD ? done - first : FitD) : 0;
                        static u8 dout[12 + FitD * 4];
                        memcpy(dout, &total, 4); memcpy(dout + 4, &done, 4); memcpy(dout + 8, &count, 4);
                        if (count) memcpy(dout + 12, voidmap::DownHits() + first, count * 4);
                        return Reply(Ok, dout, 12 + count * 4);
                    }
                    if (p[0] == 3 && size == 5) {
                        /* u32 first: u32 total, u32 count, then count x (s16 x, y, z, pad) */
                        u32 total = voidmap::VoxelCount(), first = Get<u32>(p + 1);
                        constexpr u32 FitV = (TxSize - 32) / sizeof(voidmap::Voxel);
                        u32 count = first < total ? (total - first < FitV ? total - first : FitV) : 0;
                        static u8 vout[8 + FitV * sizeof(voidmap::Voxel)];
                        memcpy(vout, &total, 4); memcpy(vout + 4, &count, 4);
                        if (count) memcpy(vout + 8, voidmap::Voxels() + first, count * sizeof(voidmap::Voxel));
                        return Reply(Ok, vout, 8 + count * u32(sizeof(voidmap::Voxel)));
                    }
                    if (p[0] != 2 || size != 5) return Reply(BadArgs);
                    struct Head { u32 status, done, total, side; float center[3]; float half, step; u32 count; } h{};
                    h.status = u32(voidmap::GetStatus()); h.done = voidmap::Done(); h.total = voidmap::Total();
                    voidmap::Grid(h.center, &h.half, &h.step, &h.side);
                    u32 first = Get<u32>(p + 1);
                    constexpr u32 Fit = (TxSize - 16 - sizeof(Head)) / sizeof(voidmap::Sample);
                    if (first < h.done) h.count = h.done - first < Fit ? h.done - first : Fit;
                    static u8 out[sizeof(Head) + Fit * sizeof(voidmap::Sample)];
                    memcpy(out, &h, sizeof(h));
                    if (h.count) memcpy(out + sizeof(h), voidmap::Samples() + first, h.count * sizeof(voidmap::Sample));
                    return Reply(Ok, out, u32(sizeof(h) + h.count * sizeof(voidmap::Sample)));
                }
                case Toggle: {
                    if (size != 2) return Reply(BadArgs);
                    menu::SetToggle(p[0], p[1] != 0);
                    return Reply(Ok);
                }
                case TickWrite: {
                    /* u64 addr, u32 value, u32 frames (several entries allowed) */
                    if (size == 0 || size % 16) return Reply(BadArgs);
                    for (u32 i = 0; i < size; i += 16) menu::TickWrite(Get<u64>(p + i), Get<u32>(p + i + 8), Get<u32>(p + i + 12));
                    return Reply(Ok);
                }
                case Spawn: {
                    /* actor name (no terminator needed); spawned 3 units in front of Link */
                    char name[96];
                    u32 n = size < 95 ? size : 95;
                    memcpy(name, p, n);
                    name[n] = 0;
                    float pos[3];
                    if (!spawn::InFrontOfLink(3.0f, 0.5f, pos) || !spawn::Request(name, pos)) return Reply(BadArgs);
                    return Reply(Ok, pos, sizeof(pos));
                }
                case PhysicsList: {
                    u64 a[16];
                    int n = game::PhysicsCount();
                    for (int i = 0; i < n && i < 16; i++) a[i] = game::PhysicsRecord(i);
                    return Reply(Ok, a, n * 8);
                }
                case PatternSearch: {
                    /* u32 mode (0 u8, 1 bits, 2 u32, 3 u16), u32 stride, u32 maxMismatch, u32 align, u32 count, count x (u32 index, u32 value) */
                    if (size < 20) return Reply(BadArgs);
                    u32 mode = Get<u32>(p), stride = Get<u32>(p + 4), maxMis = Get<u32>(p + 8), align = Get<u32>(p + 12), count = Get<u32>(p + 16);
                    if (count == 0 || count > MaxPairs || size != 20 + count * 8ull || align == 0) return Reply(BadArgs);
                    memcpy(s_Pairs, p + 20, count * 8ull);
                    u32 maxIndex = 0;
                    for (u32 i = 0; i < count; i++) if (s_Pairs[i].index > maxIndex) maxIndex = s_Pairs[i].index;
                    u64 span = mode == 1 ? (maxIndex >> 3) + 1 : u64(maxIndex) * stride + (mode == 2 ? 4 : mode == 3 ? 2 : 1);
                    struct Hit { u64 base; u32 mismatches; u32 pad; };
                    Hit hits[32];
                    u32 found = 0;
                    auto& heap = exl::util::mem_layout::s_Heap;
                    u64 addr = heap.m_Start, end = heap.GetEnd();
                    while (addr < end && found < 32) {
                        MemoryInfo info{};
                        u32 page = 0;
                        if (R_FAILED(svcQueryMemory(&info, &page, addr))) break;
                        u64 regionEnd = info.addr + info.size;
                        if (regionEnd <= addr) break;
                        if (info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw && info.size > span) {
                            for (u64 b = (info.addr + align - 1) / align * align; b + span <= regionEnd && found < 32; b += align) {
                                u32 mis = 0;
                                for (u32 i = 0; i < count; i++) {
                                    if (ElementAt(b, mode, stride, s_Pairs[i].index) != s_Pairs[i].value && ++mis > maxMis) break;
                                }
                                if (mis <= maxMis) hits[found++] = Hit{b, mis, 0};
                            }
                        }
                        addr = regionEnd;
                    }
                    return Reply(Ok, hits, found * sizeof(Hit));
                }
                default: return Reply(BadCommand);
            }
        }

        void Pump() {
            bool closed = false;
            for (int rounds = 0; rounds < 64 && s_Client >= 0 && ReadableOrClosed(s_Client, closed); rounds++) {
                if (closed || s_RxUsed == RxSize) { CloseClient(); return; }
                s64 n = nnsocketRecv(s_Client, s_Rx + s_RxUsed, RxSize - s_RxUsed, 0);
                if (n <= 0) { CloseClient(); return; }
                s_RxUsed += static_cast<u64>(n);
            }
            /* Messages: u32 length (cmd + payload), u8 cmd, payload. */
            u64 off = 0;
            while (s_Client >= 0 && s_RxUsed - off >= 5) {
                u32 len = Get<u32>(s_Rx + off);
                if (len == 0 || len > RxSize - 4) { CloseClient(); return; }
                if (s_RxUsed - off < 4ull + len) break;
                Handle(s_Rx[off + 4], s_Rx + off + 5, len - 1);
                off += 4ull + len;
            }
            if (s_Client >= 0 && off) {
                memmove(s_Rx, s_Rx + off, s_RxUsed - off);
                s_RxUsed -= off;
            }
        }

    }

    u16 Port() { return s_Port; }
    bool HasClient() { return s_Client >= 0; }

    void OnFrame() {
        u64 frame = GetFrame();
        if (frame == 1) { Line l; l << "[oottools] first frame"; }
        if (s_Listen < 0) {
            if (frame < s_RetryFrame) return;
            if (!StartListening()) { s_RetryFrame = frame + 300; return; }
        }
        if (Readable(s_Listen)) {
            /* A new connection replaces the current one, so a client that vanished cannot block the server. */
            CloseClient();
            oot_sockaddr_in a{};
            u32 len = sizeof(a);
            s_Client = nnsocketAccept(s_Listen, &a, &len);
            s_RxUsed = 0;
            if (s_Client >= 0) { Line l; l << "[oottools] client connected"; }
        }
        if (s_Client >= 0) Pump();
    }

}
