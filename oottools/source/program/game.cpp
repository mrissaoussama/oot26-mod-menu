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

        constexpr double PhysYOffset = 0.585;
        constexpr int MaxPhys = 16;
        u64 s_Phys[MaxPhys];
        int s_PhysCount;

        bool Near(double a, double b, double tol) { return a - b < tol && b - a < tol; }

        bool PhysMatches(u64 a, const float pos[3], double tol) {
            if (!mem::Accessible(a, 24, Perm_Rw)) return false;
            auto d = reinterpret_cast<const double*>(a);
            return Near(d[0], pos[0], tol) && Near(d[1], pos[1] + PhysYOffset, tol) && Near(d[2], pos[2], tol);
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
        double ylo = li.pos[1] + PhysYOffset - 0.05, yhi = li.pos[1] + PhysYOffset + 0.05;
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
                    if (d[1] >= ylo && d[1] <= yhi && d[2] >= zlo && d[2] <= zhi && s_Scan.n < MaxPhys) s_Scan.found[s_Scan.n++] = a;
                }
            }
            u64 done = a - s_Scan.addr;
            budget = done >= budget ? 0 : budget - done;
            s_Scan.bytesDone += done;
            s_Scan.addr = a;
            if (a >= s_Scan.regionEnd - 24) s_Scan.addr = s_Scan.regionEnd;
        }
        if (s_Scan.narrow && s_Scan.addr >= s_Scan.end && s_Scan.n == 0) {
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

    void AirControl(const AirSettings& s, u64 buttons, u64 prevButtons, s32 lx, s32 ly) {
        static bool s_Arc;
        static double s_Y0[MaxPhys];
        static u64 s_T0;
        static bool s_Hovering;
        static double s_HoverY[MaxPhys];
        static float s_PrevY;
        static u64 s_LastAirTick;
        if (!s.airJump && !s.steer && !s.hover) { s_Arc = s_Hovering = false; return; }
        LinkInfo li = ReadLink();
        if (!li.valid) { s_Arc = s_Hovering = false; return; }
        /* Bit 0x40 of the state byte also stays set while standing after some landings, so "in the air"
           also needs vertical motion (or one of our own arcs / hovers running). */
        float vy = li.vel[1];
        float dyFrame = li.pos[1] - s_PrevY;
        s_PrevY = li.pos[1];
        bool moving = vy > 0.05f || vy < -0.05f || dyFrame > 0.01f || dyFrame < -0.01f;
        u64 now = svcGetSystemTick();
        if ((li.stateBits & 0x40) && moving) s_LastAirTick = now;
        bool inAir = (li.stateBits & 0x40) && (s_Arc || s_Hovering || now - s_LastAirTick < 19200000ull / 5);
        bool jumpEdge = (buttons & pad::X) && !(prevButtons & pad::X);
        if (s.airJump && inAir && jumpEdge && FindPhysics(false)) {
            /* Air jump v3: give Link the take-off speed the way the game's own jump does. The live records
               (about 0.585 above Link) carry this frame's vertical speed at +0x2C and next frame's at +0x44;
               the game keeps integrating from there, with its own gravity and collision. */
            int n = 0;
            for (int i = 0; i < s_PhysCount; i++) {
                auto d = reinterpret_cast<const double*>(s_Phys[i]);
                double off = d[1] - li.pos[1];
                if (off < 0.56 || off > 0.61 || !mem::Accessible(s_Phys[i] + 0x2C, 0x1C, Perm_Rw)) continue;
                *reinterpret_cast<float*>(s_Phys[i] + 0x2C) = s.launchSpeed;
                *reinterpret_cast<float*>(s_Phys[i] + 0x44) = s.launchSpeed;
                n++;
            }
            s_Hovering = false;
            Line l; l << "[oottools] air jump (speed) on "; l.Dec(n) << " records";
        } else if (s.airJump && jumpEdge && (li.stateBits & 0x40) && !inAir) {
            Line l; l << "[oottools] air jump ignored: not moving vertically";
        } else if (s.airJump && jumpEdge && inAir) {
            Line l; l << "[oottools] air jump ignored: no physics records";
        }
        /* Arc in real time (the present rate varies): y = y0 + v0 t - g t^2 / 2, g from the per-frame value at 30 fps. */
        if (s_Arc) {
            double t = double(now - s_T0) / 19200000.0;
            double g = double(s.gravityPerFrame) * 30.0;
            double vNow = s.launchSpeed - g * t;
            if ((!(li.stateBits & 0x40) && t > 0.1) || vNow < -12.0 || (s.hover && vNow < 0)) {
                s_Arc = false;
                Line l; l << "[oottools] air jump end after "; l.Dec(u64(t * 1000)) << " ms";
            } else {
                double dy = s.launchSpeed * t - 0.5 * g * t * t;
                for (int i = 0; i < s_PhysCount; i++) {
                    if (!mem::Accessible(s_Phys[i], 24, Perm_Rw)) { s_Arc = false; break; }
                    reinterpret_cast<double*>(s_Phys[i])[1] = s_Y0[i] + dy;
                }
            }
        }
        /* Hover: once Link starts to fall, hold the height he had. */
        if (s.hover && !s_Arc && (li.stateBits & 0x40)) {
            if (!s_Hovering && FindPhysics(false) && (vy < -0.05f || dyFrame < -0.01f)) {
                for (int i = 0; i < s_PhysCount; i++) s_HoverY[i] = reinterpret_cast<const double*>(s_Phys[i])[1];
                s_Hovering = true;
            }
            if (s_Hovering) {
                for (int i = 0; i < s_PhysCount; i++) {
                    if (!mem::Accessible(s_Phys[i], 24, Perm_Rw)) { s_Hovering = false; break; }
                    reinterpret_cast<double*>(s_Phys[i])[1] = s_HoverY[i];
                }
            }
        } else if (!(li.stateBits & 0x40) || !s.hover) {
            s_Hovering = false;
        }
        if (s.steer && inAir && (lx || ly) && FindPhysics(false)) {
            float r[2], f[2];
            if (CameraAxes(r, f)) {
                static u64 s_LastSteer;
                double dt = s_LastSteer && now - s_LastSteer < 19200000ull / 5 ? double(now - s_LastSteer) / 19200000.0 : 1.0 / 30.0;
                s_LastSteer = now;
                float sx = lx / 32767.0f, sy = ly / 32767.0f;
                double dx = (r[0] * sx + f[0] * sy) * s.steerSpeed * dt;
                double dz = (r[1] * sx + f[1] * sy) * s.steerSpeed * dt;
                for (int i = 0; i < s_PhysCount; i++) {
                    if (!mem::Accessible(s_Phys[i], 24, Perm_Rw)) break;
                    auto p = reinterpret_cast<double*>(s_Phys[i]);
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
