#include "enemyhp.hpp"
#include "game.hpp"
#include "mem.hpp"
#include <cstring>

namespace oot::enemyhp {

    namespace {
        /* Actor table: +0x4C capacity, +0x50 slot array of actor pointers (0 = free). */
        constexpr u64 ActorTable = 0x4E94870;
        constexpr u64 ActorVt = 0x4B25E18;
        /* Enemy HP object (value at +8); Link's uses another class. */
        constexpr u64 HpVt = 0x4B4C400;
        constexpr u64 LifeSlot = 0x6A0, HpPtr = 0x1C10, MaxPtr = 0x1C18, Pos = 0x31C, NamePtr = 0x20;
        constexpr int MaxSlots = 8192;

        struct Entry { u64 actor, hp, max; };

        bool s_Enabled;
        float s_Range = 30.0f;
        u32 s_Frame;
        Entry s_List[Max];
        volatile int s_Count;

        template<typename T> T At(u64 a) { return *reinterpret_cast<const T*>(a); }

        bool Starts(const char* s, const char* p) { return !strncmp(s, p, strlen(p)); }

        /* Anything with an HP object except scenery and projectiles: bosses are not always Enemy_* (Ganondorf's fight
           actor is Dm_Npc_Gerudo_Ganondorf), while spider webs, chairs and barrier cores also carry HP. */
        bool IsEnemy(u64 actor) {
            u64 np = At<u64>(actor + NamePtr);
            if (!mem::Accessible(np, 64, Perm_R)) return false;
            char n[64];
            memcpy(n, reinterpret_cast<const void*>(np), sizeof(n));
            n[63] = 0;
            if (Starts(n, "Enemy_")) return !strstr(n, "_Bullet");
            if (Starts(n, "Obj_") || Starts(n, "Land_") || Starts(n, "Item_") || Starts(n, "Weapon_") || Starts(n, "Player")) return false;
            return !strstr(n, "Bullet") && !strstr(n, "Shootable") && !strstr(n, "Arrow");
        }

        void Refresh() {
            const u64 M = mem::MainBase();
            u64 table = 0;
            if (!mem::Read(M + ActorTable, table) || !mem::Accessible(table, 0x58, Perm_R)) { s_Count = 0; return; }
            s32 cap = At<s32>(table + 0x4C);
            u64 data = At<u64>(table + 0x50);
            if (cap <= 0 || cap > MaxSlots || !mem::Accessible(data, u64(cap) * 8, Perm_R)) { s_Count = 0; return; }
            auto li = game::ReadLink();
            if (!li.valid) { s_Count = 0; return; }
            const float r2 = s_Range * s_Range;
            static Entry found[Max];
            static float dist[Max];
            int n = 0;
            for (s32 i = 0; i < cap; i++) {
                u64 a = At<u64>(data + u64(i) * 8);
                if (!a || !mem::Accessible(a, Pos + 12, Perm_R) || At<u64>(a) != M + ActorVt) continue;
                const float* p = reinterpret_cast<const float*>(a + Pos);
                float dx = p[0] - li.pos[0], dy = p[1] - li.pos[1], dz = p[2] - li.pos[2];
                float d = dx * dx + dy * dy + dz * dz;
                if (d > r2 || !IsEnemy(a)) continue;
                u64 table2 = At<u64>(a + 8), comp = 0, hp = 0, mx = 0;
                if (!mem::Read(table2 + LifeSlot, comp) || !mem::Accessible(comp + HpPtr, 16, Perm_R)) continue;
                hp = At<u64>(comp + HpPtr);
                mx = At<u64>(comp + MaxPtr);
                u64 vt = 0;
                if (!mem::Read(hp, vt) || vt != M + HpVt || !mem::Accessible(hp + 8, 4, Perm_R)) continue;
                if (!mem::Accessible(mx, 12, Perm_R)) mx = 0;
                /* Max 100 = the default of a life component whose actor defines no HP (Zelda, spider webs): only
                   Enemy_* actors keep it. */
                if (mx && At<s32>(mx + 8) == 100 && memcmp(reinterpret_cast<const void*>(At<u64>(a + NamePtr)), "Enemy_", 6)) continue;
                /* Keep the nearest Max: replace the farthest when full. */
                int slot = n;
                if (n == Max) {
                    slot = 0;
                    for (int k = 1; k < Max; k++) if (dist[k] > dist[slot]) slot = k;
                    if (dist[slot] <= d) continue;
                } else n++;
                found[slot] = {a, hp, mx};
                dist[slot] = d;
            }
            s_Count = 0;
            memcpy(s_List, found, sizeof(Entry) * n);
            s_Count = n;
        }
    }

    void SetEnabled(bool on) { s_Enabled = on; if (!on) s_Count = 0; else s_Frame = 0; }
    bool Enabled() { return s_Enabled; }
    void SetRange(float r) { s_Range = r < 5 ? 5 : r > 200 ? 200 : r; }
    float Range() { return s_Range; }
    int Count() { return s_Count; }

    void Tick() {
        if (!s_Enabled) return;
        if ((s_Frame++ % 30) == 0) Refresh();
    }

    int Current(Shown* out, int max) {
        int n = 0, count = s_Count;
        for (int i = 0; i < count && n < max; i++) {
            const Entry e = s_List[i];
            if (!mem::Accessible(e.actor, Pos + 12, Perm_R) || !mem::Accessible(e.hp, 12, Perm_R)) continue;
            s32 hp = At<s32>(e.hp + 8);
            if (hp <= 0) continue;
            Shown& s = out[n++];
            memcpy(s.pos, reinterpret_cast<const void*>(e.actor + Pos), sizeof(s.pos));
            s.hp = hp;
            s.max = e.max ? At<s32>(e.max + 8) : 0;
        }
        return n;
    }

}
