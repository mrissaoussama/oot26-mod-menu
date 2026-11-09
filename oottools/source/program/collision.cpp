#include "collision.hpp"
#include "game.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::collision {

    namespace {
        struct Range { u64 lo, hi; };
        constexpr Range Ranges[] = {{0x1000000000, 0x1400000000}, {0x2000000000, 0x2400000000}};

        struct Scan {
            bool active;
            int range;
            u64 addr, regionStart, regionEnd;
            u64 done, total;
            float center[3];
            float radius;
        } s_Scan;

        u64 s_Recs[MaxRecords];
        int s_Count;
        u64 s_New[MaxRecords];
        int s_NewCount;

        struct Saved { u64 rec; float scale[3]; };
        Saved s_Saved[MaxRecords];
        int s_SavedCount;

        bool Valid(u64 rec) {
            auto f = reinterpret_cast<const float*>(rec);
            float q = f[0] * f[0] + f[1] * f[1] + f[2] * f[2] + f[3] * f[3];
            if (q < 0.999f || q > 1.001f) return false;
            if (!(*reinterpret_cast<const u8*>(rec + 28) & 0x20)) return false;
            if (*reinterpret_cast<const u16*>(rec + 30) != 0xFFFF) return false;
            for (int i = 0; i < 3; i++) { float s = f[8 + i]; if (!(s > 1e-6f && s < 1e4f)) return false; }
            return true;
        }

        int SavedIndex(u64 rec) {
            for (int i = 0; i < s_SavedCount; i++) if (s_Saved[i].rec == rec) return i;
            return -1;
        }

        void Disable(u64 rec) {
            if (SavedIndex(rec) >= 0 || s_SavedCount == MaxRecords) return;
            auto sc = reinterpret_cast<float*>(rec + 32);
            s_Saved[s_SavedCount++] = Saved{rec, {sc[0], sc[1], sc[2]}};
            sc[0] = sc[1] = sc[2] = 1e-4f;
        }

        void Restore(int i) {
            if (mem::Accessible(s_Saved[i].rec + 32, 12, Perm_Rw)) memcpy(reinterpret_cast<void*>(s_Saved[i].rec + 32), s_Saved[i].scale, 12);
            s_Saved[i] = s_Saved[--s_SavedCount];
        }

        u64 RangeTotal() {
            u64 t = 0;
            for (auto& r : Ranges)
                for (u64 a = r.lo; a < r.hi;) {
                    MemoryInfo info{};
                    u32 page = 0;
                    if (R_FAILED(svcQueryMemory(&info, &page, a)) || info.addr + info.size <= a) break;
                    u64 e = info.addr + info.size < r.hi ? info.addr + info.size : r.hi;
                    if (info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw) t += e - a;
                    a = info.addr + info.size;
                }
            return t;
        }
    }

    void StartScan(float radius) {
        auto li = game::ReadLink();
        s_Scan = {};
        s_Scan.active = true;
        s_Scan.addr = Ranges[0].lo;
        memcpy(s_Scan.center, li.pos, 12);
        s_Scan.radius = radius;
        s_Scan.total = RangeTotal();
        s_NewCount = 0;
    }

    void StopScan() {
        if (!s_Scan.active) return;
        s_Scan.active = false;
        memcpy(s_Recs, s_New, s_NewCount * sizeof(u64));
        s_Count = s_NewCount;
        Line l; l << "[oottools] collision scan stopped, "; l.Dec(s_Count) << " records";
    }

    int ScanPercent() {
        if (!s_Scan.active) return -1;
        return s_Scan.total ? int(s_Scan.done * 100 / s_Scan.total) : 0;
    }

    void Step(u64 budget) {
        if (!s_Scan.active) return;
        float cx = s_Scan.center[0], cy = s_Scan.center[1], cz = s_Scan.center[2], r = s_Scan.radius;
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
                s_Scan.regionStart = info.addr;
                s_Scan.regionEnd = info.addr + info.size < R.hi ? info.addr + info.size : R.hi;
                s_Scan.addr = (s_Scan.addr + 3) & ~3ull;
                if (!(info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw)) { s_Scan.addr = s_Scan.regionEnd; continue; }
            }
            u64 stop = s_Scan.regionEnd - 48;
            if (stop > s_Scan.addr + budget) stop = s_Scan.addr + budget;
            u64 a = s_Scan.addr;
            /* a = address of the translation x (record + 16), 4-byte steps */
            for (; a < stop; a += 4) {
                float x = *reinterpret_cast<const float*>(a);
                if (x < cx - r || x > cx + r) continue;
                float z = *reinterpret_cast<const float*>(a + 8);
                if (z < cz - r || z > cz + r) continue;
                float y = *reinterpret_cast<const float*>(a + 4);
                if (y < cy - r || y > cy + r || a < s_Scan.regionStart + 16) continue;
                if (Valid(a - 16) && s_NewCount < MaxRecords) s_New[s_NewCount++] = a - 16;
            }
            u64 d = a - s_Scan.addr;
            budget = d >= budget ? 0 : budget - d;
            s_Scan.done += d;
            s_Scan.addr = a;
            if (a >= s_Scan.regionEnd - 48) s_Scan.addr = s_Scan.regionEnd;
        }
        if (s_Scan.range >= 2) {
            s_Scan.active = false;
            memcpy(s_Recs, s_New, s_NewCount * 8);
            s_Count = s_NewCount;
            Line l; l << "[oottools] collision scan: "; l.Dec(s_Count) << " instance records";
        }
    }

    int Nearest(Piece* out, int max) {
        auto li = game::ReadLink();
        static Piece all[MaxRecords];
        int n = 0;
        for (int i = 0; i < s_Count; i++) {
            u64 rec = s_Recs[i];
            if (!mem::Accessible(rec, 48, Perm_R)) continue;
            Piece p{};
            p.rec = rec;
            memcpy(p.pos, reinterpret_cast<const void*>(rec + 16), 12);
            float dx = p.pos[0] - li.pos[0], dy = p.pos[1] - li.pos[1], dz = p.pos[2] - li.pos[2];
            p.dist = __builtin_sqrtf(dx * dx + dy * dy + dz * dz);
            p.disabled = SavedIndex(rec) >= 0;
            all[n++] = p;
        }
        int m = 0;
        for (; m < max && m < n; m++) {
            int best = m;
            for (int k = m + 1; k < n; k++) if (all[k].dist < all[best].dist) best = k;
            Piece t = all[m]; all[m] = all[best]; all[best] = t;
            out[m] = all[m];
        }
        return m;
    }

    bool Toggle(u64 rec) {
        if (!mem::Accessible(rec, 48, Perm_Rw)) return false;
        int i = SavedIndex(rec);
        if (i >= 0) Restore(i);
        else Disable(rec);
        return true;
    }

    int DisableWithin(float radius) {
        auto li = game::ReadLink();
        int n = 0;
        for (int i = 0; i < s_Count; i++) {
            u64 rec = s_Recs[i];
            if (!mem::Accessible(rec, 48, Perm_Rw)) continue;
            auto t = reinterpret_cast<const float*>(rec + 16);
            float dx = t[0] - li.pos[0], dy = t[1] - li.pos[1], dz = t[2] - li.pos[2];
            if (dx * dx + dy * dy + dz * dz <= radius * radius && SavedIndex(rec) < 0) { Disable(rec); n++; }
        }
        return n;
    }

    int RestoreAll() {
        int n = s_SavedCount;
        while (s_SavedCount) Restore(s_SavedCount - 1);
        return n;
    }

}
