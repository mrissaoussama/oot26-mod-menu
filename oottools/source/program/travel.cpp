#include "travel.hpp"
#include "gamedata.hpp"
#include "game.hpp"
#include "settings.hpp"
#include "log.hpp"
#include <atomic>
#include <cstring>

namespace oot::travel {

    namespace {
        struct Exit { char map[48]; float pos[3]; };
        constexpr int MaxExits = 512;
        Exit s_Exits[MaxExits];
        int s_ExitCount;

        std::atomic<bool> s_Armed{false};
        char s_Map[64], s_Spawn[64], s_Event[64];
        char s_Skip[64];   /* original target of an exit we let through (dungeon) */
        u64 s_ArmTick;
        char s_Status[96];

        void Copy(char* dst, const char* src, int size) {
            int i = 0;
            for (; i < size - 1 && src[i]; i++) dst[i] = src[i];
            dst[i] = 0;
        }

        void SetStatus(const char* a, const char* b = "") {
            int k = 0;
            for (const char* p = a; *p && k < 95; p++) s_Status[k++] = *p;
            for (const char* p = b; *p && k < 95; p++) s_Status[k++] = *p;
            s_Status[k] = 0;
        }

        bool Contains(const char* s, const char* n) {
            for (; *s; s++) {
                int k = 0;
                while (n[k] && s[k] == n[k]) k++;
                if (!n[k]) return true;
            }
            return false;
        }

        bool IsDungeon(const char* m) {
            const char* keys[] = {"Temple", "Cavern", "InsideTheDekuTree", "InsideJabuJabu", "Jabu", "BottomOfTheWell", "IceCavern",
                                  "GanonCastle", "GanonTower", "TrainingGround", "Stage"};
            for (auto k : keys) if (Contains(m, k)) return true;
            return false;
        }
    }

    void LoadExits(const char* text) {
        s_ExitCount = 0;
        const char* p = text;
        while (*p && s_ExitCount < MaxExits) {
            const char* line = p;
            while (*p && *p != '\n') p++;
            if (*p) p++;
            if (line[0] != 'E' || line[1] != '|') continue;
            Exit& e = s_Exits[s_ExitCount];
            const char* q = line + 2;
            int n = 0;
            while (*q && *q != '|' && n < 47) e.map[n++] = *q++;
            e.map[n] = 0;
            int k = 0;
            for (; k < 3 && *q == '|'; k++) { q++; if (!settings::ParseFloat(q, e.pos[k])) break; }
            if (k == 3) s_ExitCount++;
        }
        Line l; l << "[oottools] travel: "; l.Dec(s_ExitCount) << " exits";
    }

    bool Arm(const char* map, const char* spawn, const char* event) {
        char cur[64];
        if (!gamedata::GetString(gamedata::StrMap, cur, sizeof(cur)) || !cur[0]) { SetStatus("game data not found yet, try again"); return false; }
        Copy(s_Map, map, sizeof(s_Map));
        Copy(s_Spawn, spawn, sizeof(s_Spawn));
        Copy(s_Event, event, sizeof(s_Event));
        s_Skip[0] = 0;
        gamedata::SetString(gamedata::StrNextMap, "");
        s_ArmTick = svcGetSystemTick();
        s_Armed.store(true);
        /* Nearest exit of the current map. */
        auto li = game::ReadLink();
        int best = -1;
        float bd = 1e30f;
        for (int i = 0; i < s_ExitCount; i++) {
            if (strncmp(s_Exits[i].map, cur, sizeof(s_Exits[i].map)) != 0 || !li.valid) continue;
            float dx = s_Exits[i].pos[0] - li.pos[0], dz = s_Exits[i].pos[2] - li.pos[2];
            if (dx * dx + dz * dz < bd) { bd = dx * dx + dz * dz; best = i; }
        }
        if (best >= 0 && game::Teleport(s_Exits[best].pos)) SetStatus("travel armed, entering the nearest exit: ", map);
        else SetStatus("travel armed: walk into any exit to go to ", map);
        Line l; l << "[oottools] travel armed " << map << " " << spawn;
        return true;
    }

    void Cancel() {
        if (s_Armed.exchange(false)) SetStatus("travel cancelled");
    }

    bool Armed() { return s_Armed.load(); }

    void Poll() {
        if (!s_Armed.load()) return;
        if (svcGetSystemTick() - s_ArmTick > 19200000ull * 300) { s_Armed.store(false); SetStatus("travel timed out"); return; }
        char next[64];
        if (!gamedata::GetString(gamedata::StrNextMap, next, sizeof(next))) return;
        if (!next[0]) { s_Skip[0] = 0; return; }
        if (s_Skip[0] && !strncmp(next, s_Skip, sizeof(s_Skip))) return;
        if (IsDungeon(next) && strncmp(next, s_Map, sizeof(s_Map)) != 0) {
            Copy(s_Skip, next, sizeof(s_Skip));
            SetStatus("that exit leads into a dungeon, left alone; take another exit: ", next);
            return;
        }
        gamedata::SetString(gamedata::StrNextMap, s_Map);
        gamedata::SetString(gamedata::StrSpawn, s_Spawn);
        gamedata::SetString(0x21, s_Spawn);
        gamedata::SetString(0x20, s_Event);
        s_Armed.store(false);
        SetStatus("travelling to ", s_Map);
        Line l; l << "[oottools] travel: swapped " << next << " for " << s_Map << " / " << s_Spawn;
    }

    const char* Status() { return s_Status; }

}
