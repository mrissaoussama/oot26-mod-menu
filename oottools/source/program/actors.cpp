#include "actors.hpp"
#include "game.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::actors {

    namespace {
        /* Heap window used by the viewer for actors and drop blackboards. */
        constexpr u64 ScanLo = 0x2140000000, ScanHi = 0x2160000000;
        constexpr u64 ActorVt = 0x4B25E18;

        struct Scan {
            bool active;
            u64 addr, regionEnd;
            bool regionOk;
            u64 done, total;
        } s_Scan;

        u64 s_Actors[MaxActors];
        int s_ActorCount;
        u64 s_NewActors[MaxActors];
        int s_NewActorCount;

        u64 s_Drops[MaxDrops];
        int s_DropCount;
        u64 s_NewDrops[MaxDrops];
        int s_NewDropCount;

        /* Original drop names for RestoreDrops. */
        char s_DropOrig[MaxDrops][0x80];
        u64 s_DropOrigAddr[MaxDrops];
        int s_DropOrigCount;

        constexpr u8 DropHeader[16] = {4, 0, 0, 0, 4, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0};

        bool IsActor(u64 a) {
            u64 vt = 0;
            return mem::Read(a, vt) && vt == mem::MainBase() + ActorVt;
        }

        void ReadName(u64 actor, char* out, int size) {
            out[0] = 0;
            u64 np = 0;
            if (!mem::Read(actor + 0x20, np) || !mem::Accessible(np, 48, Perm_R)) return;
            auto s = reinterpret_cast<const char*>(np);
            int i = 0;
            for (; i < size - 1 && s[i] >= 0x20 && s[i] < 0x7f; i++) out[i] = s[i];
            out[i] = 0;
        }

        /* A drop blackboard: 16-byte header, then three pointers, then three String128 {ptr, cap 0x80, buf[0x80]}. */
        bool IsDropSlot(u64 header) {
            u64 x = header + 0x30;
            if (!mem::Accessible(x, 0x1B0, Perm_Rw)) return false;
            for (int k = 0; k < 3; k++) {
                u64 p = *reinterpret_cast<const u64*>(x + k * 0x90);
                u32 cap = *reinterpret_cast<const u32*>(x + k * 0x90 + 8);
                if (p != x + k * 0x90 + 0x10 || cap != 0x80) return false;
            }
            auto table = reinterpret_cast<const char*>(x + 0x10);
            return table[0] == 0 || !memcmp(table, "Drop", 4) || !memcmp(table, "None", 4);
        }

        /* Slots come from an earlier scan; after a map change the memory may belong to something else. */
        bool StillDropSlot(u64 x) {
            u64 h = x - 0x30;
            return mem::Accessible(h, 16, Perm_R) && !memcmp(reinterpret_cast<const void*>(h), DropHeader, 16) && IsDropSlot(h);
        }

        void Finish() {
            s_Scan.active = false;
            memcpy(s_Actors, s_NewActors, s_NewActorCount * 8);
            s_ActorCount = s_NewActorCount;
            memcpy(s_Drops, s_NewDrops, s_NewDropCount * 8);
            s_DropCount = s_NewDropCount;
            Line l; l << "[oottools] actor scan: "; l.Dec(s_ActorCount) << " actors, "; l.Dec(s_DropCount) << " drop slots";
        }
    }

    void StartScan() {
        s_Scan = {};
        s_Scan.active = true;
        s_Scan.addr = ScanLo;
        s_NewActorCount = 0;
        s_NewDropCount = 0;
        for (u64 a = ScanLo; a < ScanHi;) {
            MemoryInfo info{};
            u32 page = 0;
            if (R_FAILED(svcQueryMemory(&info, &page, a)) || info.addr + info.size <= a) break;
            u64 e = info.addr + info.size < ScanHi ? info.addr + info.size : ScanHi;
            if (info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw) s_Scan.total += e - a;
            a = info.addr + info.size;
        }
    }

    int ScanPercent() {
        if (!s_Scan.active) return -1;
        return s_Scan.total ? int(s_Scan.done * 100 / s_Scan.total) : 0;
    }

    void Step(u64 budget) {
        if (!s_Scan.active) return;
        u64 vt = mem::MainBase() + ActorVt;
        while (budget && s_Scan.addr < ScanHi) {
            if (s_Scan.addr >= s_Scan.regionEnd) {
                MemoryInfo info{};
                u32 page = 0;
                if (R_FAILED(svcQueryMemory(&info, &page, s_Scan.addr)) || info.addr + info.size <= s_Scan.addr) { s_Scan.addr = ScanHi; break; }
                s_Scan.regionEnd = info.addr + info.size < ScanHi ? info.addr + info.size : ScanHi;
                s_Scan.regionOk = info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw;
                s_Scan.addr = (s_Scan.addr + 7) & ~7ull;
                if (!s_Scan.regionOk) { s_Scan.addr = s_Scan.regionEnd; continue; }
            }
            u64 stop = s_Scan.regionEnd - 0x200;
            if (stop > s_Scan.addr + budget) stop = s_Scan.addr + budget;
            u64 a = s_Scan.addr;
            for (; a < stop; a += 8) {
                u64 v = *reinterpret_cast<const u64*>(a);
                if (v == vt) {
                    if (s_NewActorCount < MaxActors) s_NewActors[s_NewActorCount++] = a;
                } else if (v == 0x0000000400000004ull && !memcmp(reinterpret_cast<const void*>(a), DropHeader, 16)) {
                    if (s_NewDropCount < MaxDrops && IsDropSlot(a)) s_NewDrops[s_NewDropCount++] = a + 0x30;
                }
            }
            u64 d = a - s_Scan.addr;
            budget = d >= budget ? 0 : budget - d;
            s_Scan.done += d;
            s_Scan.addr = a;
            if (a >= s_Scan.regionEnd - 0x200) s_Scan.addr = s_Scan.regionEnd;
        }
        if (s_Scan.addr >= ScanHi) Finish();
    }

    int Nearest(Actor* out, int max) {
        static u64 addr[MaxActors];
        static float dist[MaxActors];
        auto li = game::ReadLink();
        int n = 0;
        for (int i = 0; i < s_ActorCount; i++) {
            u64 a = s_Actors[i];
            if (!IsActor(a) || !mem::Accessible(a + 0x31C, 12, Perm_R)) continue;
            float p[3];
            memcpy(p, reinterpret_cast<const void*>(a + 0x31C), 12);
            float dx = p[0] - li.pos[0], dy = p[1] - li.pos[1], dz = p[2] - li.pos[2];
            float d = __builtin_sqrtf(dx * dx + dy * dy + dz * dz);
            if (d != d || d > 1e5f) continue;
            addr[n] = a;
            dist[n] = d;
            n++;
        }
        int m = 0;
        for (; m < max && m < n; m++) {
            int best = m;
            for (int k = m + 1; k < n; k++) if (dist[k] < dist[best]) best = k;
            u64 ta = addr[m]; addr[m] = addr[best]; addr[best] = ta;
            float td = dist[m]; dist[m] = dist[best]; dist[best] = td;
            out[m].addr = addr[m];
            out[m].dist = dist[m];
            ReadName(addr[m], out[m].name, sizeof(out[m].name));
        }
        return m;
    }

    int DropCount() { return s_DropCount; }

    bool Position(u64 actor, float pos[3]) {
        if (!IsActor(actor) || !mem::Accessible(actor + 0x31C, 12, Perm_R)) return false;
        memcpy(pos, reinterpret_cast<const void*>(actor + 0x31C), 12);
        return true;
    }

    /* Port of viewer delete_actor: state 7 at +0x2C and the +0x190 link appended to the manager's
       pending-delete list ([actor+0x188] + 0x390: first, last, u32 count, u32 link offset). */
    bool Delete(u64 actor) {
        if (!IsActor(actor)) return false;
        u32 state = *reinterpret_cast<const u32*>(actor + 0x2C);
        if (state >= 7) return true;
        u64 mgr = *reinterpret_cast<const u64*>(actor + 0x188);
        if (!mem::Accessible(mgr + 0x390, 24, Perm_Rw)) return false;
        u64 head = mgr + 0x390;
        auto H = reinterpret_cast<u64*>(head);
        if (*reinterpret_cast<const u32*>(head + 20) != 0x190) return false;
        u64 node = actor + 0x190;
        auto N = reinterpret_cast<u64*>(node);
        u64 nx = N[0], pv = N[1];
        if (nx || pv) {
            u64 own = 0, n = nx;
            for (int i = 0; i < 5000 && n; i++) {
                if (n >= mgr && n < mgr + 0x1000) { own = n; break; }
                if (!mem::Read(n, n)) break;
            }
            if (!own || !mem::Accessible(pv, 8, Perm_Rw) || !mem::Accessible(nx + 8, 8, Perm_Rw)) return false;
            *reinterpret_cast<u64*>(pv) = nx;
            *reinterpret_cast<u64*>(nx + 8) = pv;
            auto oc = reinterpret_cast<u32*>(own + 0x10);
            if (*oc) (*oc)--;
        }
        u64 last = H[1];
        u32 cnt = *reinterpret_cast<const u32*>(head + 16);
        N[0] = head;
        N[1] = last;
        if (last == head) H[0] = node;
        else *reinterpret_cast<u64*>(last) = node;
        H[1] = node;
        *reinterpret_cast<u32*>(head + 16) = cnt + 1;
        *reinterpret_cast<u32*>(actor + 0x1B8) = 0xFFFFFFFF;
        *reinterpret_cast<u32*>(actor + 0x2C) = 7;
        return true;
    }

    /* Port of viewer freeze_actor: out of the update list ([actor+0x188] + 0x48, link +0x190) with state 3. */
    bool Freeze(u64 actor, bool frozen) {
        if (!IsActor(actor)) return false;
        u64 mgr = *reinterpret_cast<const u64*>(actor + 0x188);
        if (!mem::Accessible(mgr + 0x48, 24, Perm_Rw)) return false;
        u64 head = mgr + 0x48, node = actor + 0x190;
        auto N = reinterpret_cast<u64*>(node);
        u64 nx = N[0], pv = N[1];
        if (frozen) {
            if (nx || pv) {
                if (!mem::Accessible(pv, 8, Perm_Rw) || !mem::Accessible(nx + 8, 8, Perm_Rw)) return false;
                *reinterpret_cast<u64*>(pv) = nx;
                *reinterpret_cast<u64*>(nx + 8) = pv;
                auto c = reinterpret_cast<u32*>(head + 0x10);
                if (*c) (*c)--;
                N[0] = N[1] = 0;
            }
            *reinterpret_cast<u32*>(actor + 0x2C) = 3;
        } else {
            if (!(nx || pv)) {
                u64 last = *reinterpret_cast<const u64*>(head + 8);
                u32 c = *reinterpret_cast<const u32*>(head + 0x10);
                if (!mem::Accessible(last, 8, Perm_Rw)) return false;
                N[0] = head;
                N[1] = last;
                *reinterpret_cast<u64*>(last) = node;
                *reinterpret_cast<u64*>(head + 8) = node;
                *reinterpret_cast<u32*>(head + 0x10) = c + 1;
            }
            *reinterpret_cast<u32*>(actor + 0x2C) = 4;
        }
        return true;
    }

    int SetDrops(const char* actorName) {
        int changed = 0;
        for (int i = 0; i < s_DropCount; i++) {
            u64 x = s_Drops[i];
            if (!StillDropSlot(x)) continue;
            char* buf = reinterpret_cast<char*>(x + 0xA0);
            /* keep the first original only */
            bool saved = false;
            for (int k = 0; k < s_DropOrigCount; k++) if (s_DropOrigAddr[k] == x) saved = true;
            if (!saved && s_DropOrigCount < MaxDrops) {
                memcpy(s_DropOrig[s_DropOrigCount], buf, 0x80);
                s_DropOrigAddr[s_DropOrigCount++] = x;
            }
            int n = 0;
            for (; actorName[n] && n < 0x7F; n++) buf[n] = actorName[n];
            for (; n < 0x80; n++) buf[n] = 0;
            changed++;
        }
        return changed;
    }

    int RestoreDrops() {
        int n = 0;
        for (int k = 0; k < s_DropOrigCount; k++) {
            if (!StillDropSlot(s_DropOrigAddr[k])) continue;
            memcpy(reinterpret_cast<void*>(s_DropOrigAddr[k] + 0xA0), s_DropOrig[k], 0x80);
            n++;
        }
        s_DropOrigCount = 0;
        return n;
    }

}
