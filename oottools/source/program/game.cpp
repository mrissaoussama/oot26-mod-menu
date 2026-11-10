#include "game.hpp"
#include "mem.hpp"
#include "pad.hpp"
#include "log.hpp"

namespace oot::game {

    namespace {
        struct PtrPath { u64 global; u64 field; };
        constexpr PtrPath LinkObjPaths[] = {
            {0x4E371D0, 0x480}, {0x4E94858, 0x2E0}, {0x4E935B8, 0xEF8}, {0x4E94860, 0x328}, {0x4E94368, 0xD70},
        };

        /* Height of Link's physics record above his drawn position: 0.585 child, 0.84 adult (measured). */
        constexpr double PhysYChild = 0.585, PhysYAdult = 0.84;
        bool MoverOffset(double off) { return (off > 0.575 && off < 0.595) || (off > 0.83 && off < 0.85); }
        constexpr int MaxPhys = 16;
        u64 s_Phys[MaxPhys];
        int s_PhysCount;

        bool Near(double a, double b, double tol) { return a - b < tol && b - a < tol; }

        bool PhysMatches(u64 a, const float pos[3], double tol) {
            if (!mem::Accessible(a, 24, Perm_Rw)) return false;
            auto d = reinterpret_cast<const double*>(a);
            return Near(d[0], pos[0], tol) && (Near(d[1], pos[1] + PhysYChild, tol) || Near(d[1], pos[1] + PhysYAdult, tol)) &&
                   Near(d[2], pos[2], tol);
        }

        u64 HealthBlock() {
            u64 obj = FindLinkObj(), a = 0, b = 0;
            if (!obj || !mem::Read(obj + 8, a) || !a || !mem::Read(a + 0x6A0, b)) return 0;
            return b;
        }

        u64 ParamAt(u64 block, u64 off) {
            u64 p = 0, vt = 0;
            if (!block || !mem::Read(block + off, p) || !p || !mem::Read(p, vt) || vt != mem::MainBase() + VtParam) return 0;
            return p;
        }
    }

    u64 FindLinkObj() {
        u64 m = mem::MainBase();
        for (auto& p : LinkObjPaths) {
            u64 st = 0, obj = 0, vt = 0;
            if (!mem::Read(m + p.global, st) || !st) continue;
            if (!mem::Read(st + p.field, obj) || !obj) continue;
            if (mem::Read(obj, vt) && vt == m + VtLinkObj) return obj;
        }
        return 0;
    }

    LinkInfo ReadLink() {
        LinkInfo info{};
        u64 obj = FindLinkObj();
        if (obj && mem::Accessible(obj, 0x4B0, Perm_R)) {
            info.valid = true;
            info.obj = obj;
            memcpy(info.pos, reinterpret_cast<const void*>(obj + 0x31C), sizeof(info.pos));
            memcpy(info.vel, reinterpret_cast<const void*>(obj + 0x388), sizeof(info.vel));
            info.stateBits = *reinterpret_cast<const u8*>(obj + 0x4AA);
        }
        u64 g = 0, q = 0;
        if (mem::Read(mem::MainBase() + DisplayPosPtr, g) && g && mem::Read(g, q) && q && mem::Accessible(q + 0x29C, 12, Perm_R))
            memcpy(info.display, reinterpret_cast<const void*>(q + 0x29C), sizeof(info.display));
        return info;
    }

    bool ReadHealth(s32* hp, s32* max) {
        u64 block = HealthBlock();
        u64 p = ParamAt(block, 0x1C10), m = ParamAt(block, 0x1C18);
        if (!p || !m) return false;
        return mem::Read(p + 8, *hp) && mem::Read(m + 8, *max);
    }

    bool RefillHealth() {
        u64 block = HealthBlock();
        u64 p = ParamAt(block, 0x1C10), m = ParamAt(block, 0x1C18);
        s32 max = 0;
        if (!p || !m || !mem::Read(m + 8, max) || !mem::Accessible(p + 8, 4, Perm_Rw)) return false;
        *reinterpret_cast<s32*>(p + 8) = max;
        return true;
    }

    int PhysicsCount() { return s_PhysCount; }
    u64 PhysicsRecord(int i) { return i >= 0 && i < s_PhysCount ? s_Phys[i] : 0; }

    namespace {
        /* Incremental heap scan: a slice per frame so the game keeps running. */
        struct PhysScan {
            bool active;
            u64 addr, end, regionEnd;
            bool regionOk;
            u64 bytesDone, bytesTotal, t0;
            int n;
            bool narrow; /* first pass over the range where Link's record usually is */
            u64 found[MaxPhys];
        } s_Scan;

        void StartScan() {
            s_Scan = {};
            s_Scan.active = true;
            /* Link's record has always been in 0x2160000000..0x2168000000 (PracticeROM POS_RANGES): try that first. */
            s_Scan.narrow = true;
            s_Scan.addr = 0x2160000000;
            s_Scan.end = 0x2168000000;
            s_Scan.t0 = svcGetSystemTick();
            /* Mapped size for the progress display. */
            for (u64 a = s_Scan.addr; a < s_Scan.end;) {
                MemoryInfo info{};
                u32 page = 0;
                if (R_FAILED(svcQueryMemory(&info, &page, a)) || info.addr + info.size <= a) break;
                if (info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw) s_Scan.bytesTotal += info.addr + info.size - a;
                a = info.addr + info.size;
            }
            Line l; l << "[oottools] physics scan started, mapped heap "; l.Dec(s_Scan.bytesTotal >> 20) << " MB";
        }
    }

    void PhysicsScanStep(u64 budget) {
        if (!s_Scan.active) return;
        LinkInfo li = ReadLink();
        if (!li.valid) return;
        double lo = li.pos[0] - 0.05, hi = li.pos[0] + 0.05;
        double ylo = li.pos[1] + PhysYChild - 0.05, yhi = li.pos[1] + PhysYChild + 0.05;
        double ylo2 = li.pos[1] + PhysYAdult - 0.05, yhi2 = li.pos[1] + PhysYAdult + 0.05;
        double zlo = li.pos[2] - 0.05, zhi = li.pos[2] + 0.05;
        while (budget && s_Scan.addr < s_Scan.end && s_Scan.n < MaxPhys) {
            if (s_Scan.addr >= s_Scan.regionEnd) {
                MemoryInfo info{};
                u32 page = 0;
                if (R_FAILED(svcQueryMemory(&info, &page, s_Scan.addr)) || info.addr + info.size <= s_Scan.addr) { s_Scan.addr = s_Scan.end; break; }
                s_Scan.regionEnd = info.addr + info.size;
                s_Scan.regionOk = info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw;
                s_Scan.addr = (s_Scan.addr + 7) & ~7ull;
                if (!s_Scan.regionOk) { s_Scan.addr = s_Scan.regionEnd; continue; }
            }
            u64 stop = s_Scan.regionEnd - 24;
            if (stop > s_Scan.addr + budget) stop = s_Scan.addr + budget;
            u64 a = s_Scan.addr;
            for (; a < stop; a += 8) {
                double x = *reinterpret_cast<const double*>(a);
                if (x >= lo && x <= hi) {
                    auto d = reinterpret_cast<const double*>(a);
                    bool yok = (d[1] >= ylo && d[1] <= yhi) || (d[1] >= ylo2 && d[1] <= yhi2);
                    if (yok && d[2] >= zlo && d[2] <= zhi && s_Scan.n < MaxPhys) s_Scan.found[s_Scan.n++] = a;
                }
            }
            u64 done = a - s_Scan.addr;
            budget = done >= budget ? 0 : budget - done;
            s_Scan.bytesDone += done;
            s_Scan.addr = a;
            if (a >= s_Scan.regionEnd - 24) s_Scan.addr = s_Scan.regionEnd;
        }
        /* The usual range sometimes only holds the copies at +0.55: keep going through the whole heap until
           a record about 0.585 above Link (the one that moves him) is found. */
        bool haveMover = false;
        if (s_Scan.narrow && s_Scan.addr >= s_Scan.end) {
            LinkInfo li = ReadLink();
            for (int i = 0; i < s_Scan.n && li.valid; i++) {
                double off = reinterpret_cast<const double*>(s_Scan.found[i])[1] - li.pos[1];
                if (MoverOffset(off)) haveMover = true;
            }
        }
        if (s_Scan.narrow && s_Scan.addr >= s_Scan.end && !haveMover) {
            /* nothing in the usual range: scan the whole heap */
            auto& heap = exl::util::mem_layout::s_Heap;
            s_Scan.narrow = false;
            s_Scan.addr = heap.m_Start;
            s_Scan.end = heap.GetEnd();
            s_Scan.regionEnd = 0;
            return;
        }
        if (s_Scan.addr >= s_Scan.end || s_Scan.n >= MaxPhys) {
            s_Scan.active = false;
            for (int i = 0; i < s_Scan.n; i++) s_Phys[i] = s_Scan.found[i];
            s_PhysCount = s_Scan.n;
            u64 ms = (svcGetSystemTick() - s_Scan.t0) / 19200;
            Line l; l << "[oottools] physics scan found "; l.Dec(s_PhysCount) << " in "; l.Dec(ms) << " ms";
        }
    }

    void StopPhysicsScan() {
        if (!s_Scan.active) return;
        s_Scan.active = false;
        Line l; l << "[oottools] physics scan stopped";
    }

    int PhysicsScanPercent() {
        if (!s_Scan.active) return -1;
        if (!s_Scan.bytesTotal) return 0;
        return static_cast<int>(s_Scan.bytesDone * 100 / s_Scan.bytesTotal);
    }

    int FindPhysics(bool force) {
        LinkInfo li = ReadLink();
        if (!li.valid) return 0;
        if (!force && s_PhysCount) {
            int ok = 0;
            for (int i = 0; i < s_PhysCount; i++) if (PhysMatches(s_Phys[i], li.pos, 1.0)) s_Phys[ok++] = s_Phys[i];
            s_PhysCount = ok;
            if (ok) return ok;
        }
        if (force || !s_Scan.active) {
            s_PhysCount = 0;
            StartScan();
        }
        return 0;
    }

    bool Teleport(const float pos[3]) {
        LinkInfo li = ReadLink();
        if (!li.valid || !FindPhysics(false)) return false;
        double d[3] = {double(pos[0]) - li.pos[0], double(pos[1]) - li.pos[1], double(pos[2]) - li.pos[2]};
        for (int i = 0; i < s_PhysCount; i++) {
            /* Each record keeps its own height above Link; moving them all by the same amount keeps that. */
            auto p = reinterpret_cast<double*>(s_Phys[i]);
            p[0] += d[0]; p[1] += d[1]; p[2] += d[2];
            /* Motion state after the position: all zero while Link stands, and then the game ignores the
               position (PracticeROM FINDINGS 5.10). A tiny vertical speed makes it take the new position
               without pushing Link anywhere. */
            if (mem::Accessible(s_Phys[i] + 0x18, 0x30, Perm_Rw)) {
                auto m = reinterpret_cast<float*>(s_Phys[i] + 0x18);
                bool still = true;
                for (int k = 0; k < 12; k++) if (m[k] != 0) still = false;
                if (still) { m[1] = 1e-3f; m[7] = 1e-3f; }
            }
        }
        return true;
    }

    void MoonJump(bool held, double metersPerSecond) {
        static bool s_Active;
        static double s_Base[MaxPhys];
        static double s_Lift;
        static u64 s_Tick;
        if (!held) { s_Active = false; return; }
        if (!s_Active) {
            if (!FindPhysics(false)) return;
            for (int i = 0; i < s_PhysCount; i++) s_Base[i] = reinterpret_cast<const double*>(s_Phys[i])[1];
            s_Lift = 0;
            s_Tick = svcGetSystemTick();
            s_Active = true;
            return;
        }
        u64 now = svcGetSystemTick();
        double dt = double(now - s_Tick) / 19200000.0;
        s_Tick = now;
        if (dt > 0.1) dt = 0.1;
        s_Lift += metersPerSecond * dt;
        for (int i = 0; i < s_PhysCount; i++) {
            if (!mem::Accessible(s_Phys[i], 24, Perm_Rw)) { s_Active = false; return; }
            reinterpret_cast<double*>(s_Phys[i])[1] = s_Base[i] + s_Lift;
        }
    }

    bool CameraAxes(float right[2], float forward[2]) {
        u64 p = 0, c = 0;
        if (!mem::Read(mem::MainBase() + CameraPtr, p) || !p || !mem::Read(p + 0x68, c) || !c) return false;
        if (!mem::Accessible(c + 8, 48, Perm_R)) return false;
        auto v = reinterpret_cast<const float*>(c + 8);
        float rx = v[0], rz = v[2], fx = -v[8], fz = -v[10];
        float rn = __builtin_sqrtf(rx * rx + rz * rz), fn = __builtin_sqrtf(fx * fx + fz * fz);
        if (rn < 1e-3f || fn < 1e-3f) return false;
        right[0] = rx / rn; right[1] = rz / rn;
        forward[0] = fx / fn; forward[1] = fz / fn;
        return true;
    }

    namespace {
        /* Records that follow Link: about 0.585 (child) / 0.84 (adult) above his drawn position. Others hold stale copies, and
           writing heights into those once put Link under the floor. */
        int LiveRecords(const LinkInfo& li, u64* out) {
            int n = 0;
            for (int i = 0; i < s_PhysCount; i++) {
                if (!mem::Accessible(s_Phys[i], 0x48, Perm_Rw)) continue;
                double off = reinterpret_cast<const double*>(s_Phys[i])[1] - li.pos[1];
                if (MoverOffset(off)) out[n++] = s_Phys[i];
            }
            return n;
        }
    }

    /* Called once per game frame from Link's update, before the physics step. */
    void AirControl(const AirSettings& s, u64 buttons, u64 prevButtons, s32 lx, s32 ly) {
        static int s_ArcFrame = -1;             /* frames since an air jump started, -1 = none */
        static double s_ArcBase[MaxPhys];       /* each live record's height when it started */
        static double s_LastWritten;            /* height written into the first live record last frame */
        static int s_ArcCount;
        static bool s_Holding;
        static double s_HoldY[MaxPhys];
        static float s_PrevY;
        static int s_AirFrames;
        if (!s.airJump && !s.steer && !s.hover) { s_ArcFrame = -1; s_Holding = false; return; }
        LinkInfo li = ReadLink();
        if (!li.valid) { s_ArcFrame = -1; s_Holding = false; return; }
        float dyFrame = li.pos[1] - s_PrevY;
        s_PrevY = li.pos[1];
        bool air = li.stateBits & 0x40;
        bool moving = dyFrame > 0.005f || dyFrame < -0.005f;
        if (air && (moving || s_ArcFrame >= 0 || s_Holding)) s_AirFrames++;
        else s_AirFrames = 0;
        bool inAir = s_AirFrames >= 2 || s_ArcFrame >= 0 || s_Holding;
        bool jumpEdge = (buttons & pad::X) && !(prevButtons & pad::X);
        u64 live[MaxPhys];
        int nLive = FindPhysics(false) ? LiveRecords(li, live) : 0;
        auto recY = [&](int i) -> double& { return reinterpret_cast<double*>(live[i])[1]; };

        if (s.airJump && jumpEdge && inAir) {
            if (nLive) {
                for (int i = 0; i < nLive; i++) s_ArcBase[i] = recY(i);
                s_ArcCount = nLive;
                s_ArcFrame = 0;
                s_LastWritten = recY(0);
                s_Holding = false;
                Line l; l << "[oottools] air jump start, live records "; l.Dec(nLive);
            } else {
                Line l; l << "[oottools] air jump ignored: no live physics records";
            }
        }
        /* Air jump: a whole jump arc written into the live records each game frame (rise and fall). It ends when
           Link lands, or when the floor pushes him up against what was written (then the game takes over). */
        if (s_ArcFrame >= 0) {
            bool pushed = nLive && recY(0) > s_LastWritten + 0.02;
            if (!nLive || nLive != s_ArcCount || pushed || (!air && s_ArcFrame > 2) || s_ArcFrame > 150) {
                Line l; l << "[oottools] air jump end after "; l.Dec(s_ArcFrame) << " frames" << (pushed ? " (floor)" : "");
                s_ArcFrame = -1;
            } else {
                s_ArcFrame++;
                double t = s_ArcFrame / 30.0, g = double(s.gravityPerFrame) * 30.0;
                double v = s.launchSpeed - g * t;
                if (v < -15.0) t = (s.launchSpeed + 15.0) / g;  /* terminal speed: keep the curve continuous */
                double dy = s.launchSpeed * t - 0.5 * g * t * t;
                if (v < -15.0) dy += -15.0 * (s_ArcFrame / 30.0 - t);
                for (int i = 0; i < nLive; i++) recY(i) = s_ArcBase[i] + dy;
                s_LastWritten = recY(0);
            }
        }
        /* Hold height: once Link starts to fall, keep the height he had. */
        if (s.hover && s_ArcFrame < 0 && air && nLive) {
            if (!s_Holding && dyFrame < -0.005f) {
                for (int i = 0; i < nLive; i++) s_HoldY[i] = recY(i) - dyFrame;
                s_Holding = true;
            }
            if (s_Holding) for (int i = 0; i < nLive; i++) recY(i) = s_HoldY[i];
        } else if (!air || !s.hover) {
            s_Holding = false;
        }
        if (s.steer && inAir && (lx || ly) && nLive) {
            float r[2], f[2];
            if (CameraAxes(r, f)) {
                float sx = lx / 32767.0f, sy = ly / 32767.0f;
                double dx = (r[0] * sx + f[0] * sy) * s.steerSpeed / 30.0;
                double dz = (r[1] * sx + f[1] * sy) * s.steerSpeed / 30.0;
                for (int i = 0; i < nLive; i++) {
                    auto p = reinterpret_cast<double*>(live[i]);
                    p[0] += dx;
                    p[2] += dz;
                }
            }
        }
    }

    bool Lift(double dy) {
        if (!FindPhysics(false)) return false;
        for (int i = 0; i < s_PhysCount; i++) reinterpret_cast<double*>(s_Phys[i])[1] += dy;
        return true;
    }

}
