#include "params.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::params {

    namespace {
        /* The block starts with this vtable (found with CE: the only match for 4.0 / 0.7 / 5.0 / 1.68 at
           +0x31C / +0x334 / +0x340 / +0x3D0 was in the alias region, guest 0x11d842f098). */
        constexpr u64 VtPlayerGameParam = 0x4b6d1a8;
        constexpr u64 FallTimeOff = 0x31C;
        constexpr u32 FallTime = 0x40800000;  /* 4.0 */
        constexpr u32 NoVoidTime = 0x49742400; /* 1e6 */
        constexpr int MaxFound = 8;
        struct Range { u64 lo, hi; };
        constexpr Range Ranges[] = {{0x1000000000, 0x1400000000}, {0x2000000000, 0x2600000000}};

        u64 s_Found[MaxFound];
        int s_Count;
        bool s_NoVoid;
        u32 s_Frame;
        u32 s_RetryAt;

        struct Scan {
            bool active;
            int range;
            u64 addr, regionEnd;
            u64 found[MaxFound];
            int n;
        } s_Scan;

        bool Valid(u64 a) {
            u64 vt = 0;
            return mem::Read(a, vt) && vt == mem::MainBase() + VtPlayerGameParam && mem::Accessible(a + FallTimeOff, 4, Perm_Rw);
        }

        void Apply() {
            for (int i = 0; i < s_Count; i++) {
                u32* p = reinterpret_cast<u32*>(s_Found[i] + FallTimeOff);
                if (s_NoVoid) { if (*p != NoVoidTime) *p = NoVoidTime; }
                else if (*p == NoVoidTime) *p = FallTime;
            }
        }

        void StartScan() {
            s_Scan = {};
            s_Scan.active = true;
            s_Scan.addr = Ranges[0].lo;
            Line l; l << "[oottools] player param scan started";
        }

        void Step(u64 budget) {
            const u64 vt = mem::MainBase() + VtPlayerGameParam;
            while (budget && s_Scan.range < 2) {
                const Range& R = Ranges[s_Scan.range];
                if (s_Scan.addr >= R.hi) {
                    if (++s_Scan.range < 2) { s_Scan.addr = Ranges[s_Scan.range].lo; s_Scan.regionEnd = 0; }
                    continue;
                }
                if (s_Scan.addr >= s_Scan.regionEnd) {
                    MemoryInfo info{};
                    u32 page = 0;
                    if (R_FAILED(svcQueryMemory(&info, &page, s_Scan.addr)) || info.addr + info.size <= s_Scan.addr) { s_Scan.addr = R.hi; continue; }
                    s_Scan.regionEnd = info.addr + info.size < R.hi ? info.addr + info.size : R.hi;
                    if (info.type == 0 || (info.perm & Perm_Rw) != Perm_Rw) { s_Scan.addr = s_Scan.regionEnd; continue; }
                }
                u64 a = (s_Scan.addr + 7) & ~7ull;
                u64 stop = s_Scan.regionEnd < a + budget ? s_Scan.regionEnd : a + budget;
                for (; a + 8 <= stop; a += 8)
                    if (*reinterpret_cast<const u64*>(a) == vt && s_Scan.n < MaxFound && Valid(a)) s_Scan.found[s_Scan.n++] = a;
                u64 done = a > s_Scan.addr ? a - s_Scan.addr : 8;
                budget = budget > done ? budget - done : 0;
                s_Scan.addr = a + 8 > s_Scan.regionEnd ? s_Scan.regionEnd : a;
            }
            if (s_Scan.range >= 2) {
                s_Scan.active = false;
                memcpy(s_Found, s_Scan.found, sizeof(s_Found));
                s_Count = s_Scan.n;
                Apply();
                if (!s_Count) s_RetryAt = s_Frame + 900;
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
    int Count() { return s_Count; }
    u64 Block(int i) { return i >= 0 && i < s_Count && Valid(s_Found[i]) ? s_Found[i] : 0; }
    void Require() { if (!s_Count && !s_Scan.active) StartScan(); }
    int Found() { return s_Count; }
    int ScanPercent() {
        if (!s_Scan.active) return -1;
        const Range& R = Ranges[s_Scan.range < 2 ? s_Scan.range : 1];
        u64 part = s_Scan.addr > R.lo ? (s_Scan.addr - R.lo) * 50 / (R.hi - R.lo) : 0;
        return int(s_Scan.range * 50 + part);
    }

    void OnFrame() {
        s_Frame++;
        if (s_Scan.active) { Step(64ull << 20); return; }
        if ((s_Frame % 60) != 0) return;
        /* Blocks are reloaded with Link (age or map change): re-check, rescan when gone. */
        int ok = 0;
        for (int i = 0; i < s_Count; i++) if (Valid(s_Found[i])) s_Found[ok++] = s_Found[i];
        s_Count = ok;
        if (ok) Apply();
        else if (s_NoVoid && s64(s_Frame - s_RetryAt) >= 0) StartScan();
    }

}
