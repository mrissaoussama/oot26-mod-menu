#include "platform.hpp"
#include "spawn.hpp"
#include "actors.hpp"
#include "game.hpp"
#include "gamedata.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::platform {

    namespace {
        constexpr const char* ActorName = "FldObj_AirWall_Player";
        constexpr float Unit = 4.0f, Thick = 0.5f;

        Box s_Boxes[Max];
        int s_Count;
        float s_Size = 4.0f;
        bool s_Removing;
        char s_Map[64];
        u32 s_Frame;
        char s_Status[96];

        void SetStatus(const char* a, const char* b = "") {
            int k = 0;
            for (const char* p = a; *p && k < 95; p++) s_Status[k++] = *p;
            for (const char* p = b; *p && k < 95; p++) s_Status[k++] = *p;
            s_Status[k] = 0;
        }

        bool Ours(const float p[3]) {
            for (int i = 0; i < s_Count; i++) {
                float dx = p[0] - s_Boxes[i].pos[0], dy = p[1] - s_Boxes[i].pos[1], dz = p[2] - s_Boxes[i].pos[2];
                if (dx * dx + dy * dy + dz * dz < 0.5f) return true;
            }
            return false;
        }
    }

    void SetSize(float m) { s_Size = m < 1 ? 1 : m > 32 ? 32 : m; }
    float Size() { return s_Size; }
    int Count() { return s_Count; }
    const char* Status() { return s_Status; }

    int Boxes(Box* out, int max) {
        int n = s_Count < max ? s_Count : max;
        memcpy(out, s_Boxes, n * sizeof(Box));
        return n;
    }

    bool Place() {
        auto li = game::ReadLink();
        if (!li.valid) { SetStatus("Link not found"); return false; }
        if (s_Count >= Max) { SetStatus("8 platforms placed: remove them first"); return false; }
        Box b{{li.pos[0], li.pos[1] - Thick - 0.02f, li.pos[2]}, s_Size, Thick};
        float scale[3] = {s_Size / Unit, Thick / Unit, s_Size / Unit};
        if (!spawn::Request(ActorName, b.pos, scale)) { SetStatus("spawn queue full, try again"); return false; }
        s_Boxes[s_Count++] = b;
        SetStatus("platform placed under Link");
        return true;
    }

    void RemoveAll() {
        if (!s_Count) { SetStatus("no platforms"); return; }
        actors::StartScan();
        s_Removing = true;
        SetStatus("finding the platforms (actor scan)");
    }

    void Tick() {
        if ((s_Frame++ % 30) == 0) {
            char m[64];
            if (gamedata::GetString(gamedata::StrMap, m, sizeof(m)) && strncmp(m, s_Map, sizeof(s_Map)) != 0) {
                if (s_Map[0] && s_Count) { s_Count = 0; s_Removing = false; SetStatus("map changed: platforms gone"); }
                memcpy(s_Map, m, sizeof(s_Map));
            }
        }
        if (!s_Removing || actors::ScanPercent() >= 0) return;
        s_Removing = false;
        static actors::Actor list[actors::MaxActors];
        int n = actors::Nearest(list, actors::MaxActors), removed = 0;
        for (int i = 0; i < n; i++) {
            float p[3];
            if (strcmp(list[i].name, ActorName) != 0 || !actors::Position(list[i].addr, p) || !Ours(p)) continue;
            if (actors::Delete(list[i].addr)) removed++;
        }
        Line l; l << "[oottools] platforms removed "; l.Dec(removed);
        SetStatus(removed ? "platforms removed" : "platform actors not found (map changed?)");
        s_Count = 0;
    }

}
