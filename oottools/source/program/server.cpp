#include "server.hpp"
#include "pad.hpp"
#include "log.hpp"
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

        constexpr u16 Port = 7331;
        constexpr s32 AF_INET_ = 2, SOCK_STREAM_ = 1, SOL_SOCKET_ = 0xffff, SO_REUSEADDR_ = 4;
        constexpr s16 POLLIN_ = 1, POLLERR_ = 8, POLLHUP_ = 0x10, POLLNVAL_ = 0x20;
        constexpr u64 RxSize = 4 << 20;
        constexpr u64 TxSize = 0x10100;
        constexpr u32 MaxRead = 0x10000;

        enum Cmd : u8 { Ping = 1, Read = 2, Write = 3, Status = 4, TasLoad = 5, TasPlay = 6, TasStop = 7, Pad = 8 };
        enum Result : u8 { Ok = 0, BadCommand = 1, BadArgs = 2, BadAddress = 3 };

        s32 s_Listen = -1;
        s32 s_Client = -1;
        u64 s_RetryFrame;
        u8 s_Rx[RxSize];
        u64 s_RxUsed;
        u8 s_Tx[TxSize];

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
            s32 fd = nnsocketSocket(AF_INET_, SOCK_STREAM_, 0);
            if (fd < 0) return Fail("socket", -1);
            s32 one = 1;
            nnsocketSetSockOpt(fd, SOL_SOCKET_, SO_REUSEADDR_, &one, sizeof(one));
            oot_sockaddr_in a{};
            a.len = sizeof(a);
            a.family = AF_INET_;
            a.port = Htons(Port);
            a.addr = 0;
            if (nnsocketBind(fd, &a, sizeof(a)) < 0) return Fail("bind", fd);
            if (nnsocketListen(fd, 1) < 0) return Fail("listen", fd);
            s_Listen = fd;
            Line l; l << "[oottools] server listening on port "; l.Dec(Port);
            return true;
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

        /* True if every byte of [addr, addr+size) is mapped with the given permission bits. */
        bool Accessible(u64 addr, u64 size, u32 perm) {
            if (!size || addr + size < addr) return false;
            u64 end = addr + size;
            while (addr < end) {
                MemoryInfo info{};
                u32 page = 0;
                if (R_FAILED(svcQueryMemory(&info, &page, addr))) return false;
                if (info.type == 0 || (info.perm & perm) != perm) return false;
                u64 next = info.addr + info.size;
                if (next <= addr) return false;
                addr = next;
            }
            return true;
        }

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
