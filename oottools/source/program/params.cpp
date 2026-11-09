#include "params.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::params {

    namespace {
        constexpr u32 FallTime = 0x40800000;      /* 4.0 */
        constexpr u32 JumpHeight = 0x3F333333;    /* 0.7, at +0x18 from InvalidFallTime */
        constexpr u32 LargeLand = 0x40A00000;     /* 5.0, at +0x24 */
        constexpr u32 PlayerHeight = 0x3FD70A3D;  /* 1.68, at +0xB4 */
        constexpr float NoVoidTime = 1.0e6f;
        constexpr int MaxFound = 8;

        u64 s_Found[MaxFound];
        int s_Count;
        bool s_NoVoid;
        u32 s_Frame;

        struct Scan {
            bool active;
            u64 addr, end, regionEnd;
            bool regionOk;
            u64 done, total;
            u64 found[MaxFound];
            int n;
        } s_Scan;

        bool Matches(u64 a) {
            if (!mem::Accessible(a, 0xB8, Perm_Rw)) return false;
            auto u = [&](u64 off) { return *reinterpret_cast<const u32*>(a + off); };
            u32 ft = u(0);
            return (ft == FallTime || ft == 0x49742400 /* 1e6 */) && u(0x18) == JumpHeight && u(0x24) == LargeLand && u(0xB4) == PlayerHeight;
        }

        void Apply() {
            u32 v = s_NoVoid ? 0x49742400 : FallTime;
            for (int i = 0; i < s_Count; i++) *reinterpret_cast<u32*>(s_Found[i]) = v;
        }

        void StartScan() {
            auto& heap = exl::util::mem_layout::s_Heap;
            s_Scan = {};
            s_Scan.active = true;
            s_Scan.addr = heap.m_Start;
            s_Scan.end = heap.GetEnd();
            for (u64 a = s_Scan.addr; a < s_Scan.end;) {
                MemoryInfo info{};
                u32 page = 0;
                if (R_FAILED(svcQueryMemory(&info, &page, a)) || info.addr + info.size <= a) break;
                if (info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw) s_Scan.total += info.addr + info.size - a;
                a = info.addr + info.size;
            }
            Line l; l << "[oottools] player param scan started";
        }

        void Step(u64 budget) {
            while (budget && s_Scan.addr < s_Scan.end) {
                if (s_Scan.addr >= s_Scan.regionEnd) {
                    MemoryInfo info{};
                    u32 page = 0;
                    if (R_FAILED(svcQueryMemory(&info, &page, s_Scan.addr)) || info.addr + info.size <= s_Scan.addr) { s_Scan.addr = s_Scan.end; break; }
                    s_Scan.regionEnd = info.addr + info.size;
                    s_Scan.regionOk = info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw;
                    if (!s_Scan.regionOk) { s_Scan.addr = s_Scan.regionEnd; continue; }
                }
                u64 limit = s_Scan.regionEnd >= 0xB8 ? s_Scan.regionEnd - 0xB8 : s_Scan.addr;
                u64 a = (s_Scan.addr + 3) & ~3ull;
                u64 stop = limit < a + budget ? limit : a + budget;
                for (; a < stop; a += 4) {
                    if (*reinterpret_cast<const u32*>(a + 0x18) != JumpHeight) continue;
                    u32 v = *reinterpret_cast<const u32*>(a);
                    if ((v == FallTime || v == 0x49742400) && *reinterpret_cast<const u32*>(a + 0xB4) == PlayerHeight &&
                        *reinterpret_cast<const u32*>(a + 0x24) == LargeLand && s_Scan.n < MaxFound)
                        s_Scan.found[s_Scan.n++] = a;
                }
                u64 done = a > s_Scan.addr ? a - s_Scan.addr : 0;
                budget = budget > done ? budget - done : 0;
                s_Scan.done += done;
                s_Scan.addr = a >= limit ? s_Scan.regionEnd : a;
            }
            if (s_Scan.addr >= s_Scan.end) {
                s_Scan.active = false;
                memcpy(s_Found, s_Scan.found, sizeof(s_Found));
                s_Count = s_Scan.n;
                Apply();
                Line l; l << "[oottools] player params found: "; l.Dec(s_Count);
            }
        }
    }

    void SetNoVoid(bool on) {
        s_NoVoid = on;
        Apply();
        if (on && !s_Count && !s_Scan.active) StartScan();
    }

    bool NoVoid() { return s_NoVoid; }
    int Found() { return s_Count; }
    int ScanPercent() { return s_Scan.active ? (s_Scan.total ? int(s_Scan.done * 100 / s_Scan.total) : 0) : -1; }

    void OnFrame() {
        if (s_Scan.active) Step(32ull << 20);
        if (!s_NoVoid || s_Scan.active) return;
        if ((s_Frame++ % 60) != 0) return;
        /* Blocks are reloaded with Link (age change, map change): re-check, rescan when gone. */
        int ok = 0;
        for (int i = 0; i < s_Count; i++) if (Matches(s_Found[i])) s_Found[ok++] = s_Found[i];
        s_Count = ok;
        if (!ok) StartScan();
        else Apply();
    }

}
