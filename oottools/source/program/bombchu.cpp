#include "bombchu.hpp"
#include "spawn.hpp"
#include "actors.hpp"
#include "game.hpp"
#include "gamedata.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::bombchu {

    namespace {
        constexpr const char* ActorName = "Item_Bombchu";
        /* Actor table: +0x4C capacity, +0x50 slot array of actor pointers (0 = free). */
        constexpr u64 ActorTable = 0x4E94870, ActorVt = 0x4B25E18, Pos = 0x31C, NamePtr = 0x20;
        constexpr int MaxSlots = 8192;
        /* A held chu stays this close to Link; the trail starts when it gets farther. */
        constexpr float LeaveDist = 0.9f;
        constexpr float MinStep = 0.05f;
        constexpr u32 FramesPerSecond = 30;
        constexpr u32 TestWaitFrames = 90;

        struct Tracked {
            u64 actor;
            s32 slot;
            bool started;
            float held[3];
        };

        Trail s_Trails[MaxTrails];
        Tracked s_Tracked[MaxTrails];
        int s_Count;
        int s_Next;
        bool s_Track;
        int s_RemoveAfter;
        u32 s_Frame;
        u32 s_TestWait;
        float s_TestPos[3], s_TestDir[2];
        char s_Map[64];
        char s_Status[96];

        template<typename T> T At(u64 a) { return *reinterpret_cast<const T*>(a); }

        void SetStatus(const char* a, const char* b = "") {
            int k = 0;
            for (const char* p = a; *p && k < 95; p++) s_Status[k++] = *p;
            for (const char* p = b; *p && k < 95; p++) s_Status[k++] = *p;
            s_Status[k] = 0;
        }

        bool Table(u64* data, s32* cap) {
            u64 table = 0;
            if (!mem::Read(mem::MainBase() + ActorTable, table) || !mem::Accessible(table, 0x58, Perm_R)) return false;
            *cap = At<s32>(table + 0x4C);
            *data = At<u64>(table + 0x50);
            return *cap > 0 && *cap <= MaxSlots && mem::Accessible(*data, u64(*cap) * 8, Perm_R);
        }

        bool IsChu(u64 a) {
            if (!a || !mem::Accessible(a, Pos + 12, Perm_R) || At<u64>(a) != mem::MainBase() + ActorVt) return false;
            u64 np = At<u64>(a + NamePtr);
            if (!mem::Accessible(np, 16, Perm_R)) return false;
            return !strcmp(reinterpret_cast<const char*>(np), ActorName);
        }

        bool Alive(const Tracked& t, u64 data, s32 cap) {
            return t.slot < cap && At<u64>(data + u64(t.slot) * 8) == t.actor && IsChu(t.actor);
        }

        float Dist2(const float a[3], const float b[3]) {
            float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return dx * dx + dy * dy + dz * dz;
        }

        void Push(Trail& tr, const float p[3]) {
            if (tr.n && Dist2(tr.pts[tr.n - 1], p) < MinStep * MinStep) return;
            if (tr.n == MaxPoints) {
                /* full: keep every other point (the start, and the newest is appended below) */
                for (int i = 1; i < MaxPoints / 2; i++) memcpy(tr.pts[i], tr.pts[i * 2], sizeof(tr.pts[0]));
                tr.n = MaxPoints / 2;
            }
            memcpy(tr.pts[tr.n++], p, sizeof(tr.pts[0]));
        }

        void Ended(int i) {
            Trail& tr = s_Trails[i];
            tr.live = false;
            Line l; l << "[oottools] bombchu " << (tr.test ? "test" : "real") << " gone after "; l.Dec(tr.frames) << " frames, ";
            l.Dec(tr.n) << " points";
            if (tr.n) { l << ", end "; l.F(tr.pts[tr.n - 1][0]) << " "; l.F(tr.pts[tr.n - 1][1]) << " "; l.F(tr.pts[tr.n - 1][2]); }
        }

        /* Slot for a new trail: a free one, else the oldest ended one, else the oldest. */
        int NewSlot() {
            if (s_Count < MaxTrails) return s_Count++;
            for (int k = 0; k < MaxTrails; k++) {
                int i = (s_Next + k) % MaxTrails;
                if (!s_Trails[i].live) { s_Next = (i + 1) % MaxTrails; return i; }
            }
            int i = s_Next;
            s_Next = (s_Next + 1) % MaxTrails;
            return i;
        }

        bool Known(u64 a) {
            for (int i = 0; i < s_Count; i++)
                if (s_Trails[i].live && s_Tracked[i].actor == a) return true;
            return false;
        }

        void Find(u64 data, s32 cap) {
            for (s32 s = 0; s < cap; s++) {
                u64 a = At<u64>(data + u64(s) * 8);
                if (!IsChu(a) || Known(a)) continue;
                int i = NewSlot();
                Trail& tr = s_Trails[i];
                tr.n = 0;
                tr.live = true;
                tr.frames = 0;
                const float* p = reinterpret_cast<const float*>(a + Pos);
                tr.test = s_TestWait && Dist2(p, s_TestPos) < 2.0f * 2.0f;
                if (tr.test) s_TestWait = 0;
                s_Tracked[i] = {a, s, false, {p[0], p[1], p[2]}};
                Line l; l << "[oottools] bombchu " << (tr.test ? "test" : "real") << " found at "; l.F(p[0]) << " "; l.F(p[1]) << " "; l.F(p[2]);
                SetStatus(tr.test ? "test chu running" : "bombchu found, recording");
            }
        }

        void LogDirection(const Trail& tr) {
            float dx = tr.pts[tr.n - 1][0] - tr.pts[0][0], dz = tr.pts[tr.n - 1][2] - tr.pts[0][2];
            float l = __builtin_sqrtf(dx * dx + dz * dz);
            if (l < 0.3f) return;
            Line g; g << "[oottools] bombchu test heading dot "; g.F((dx * s_TestDir[0] + dz * s_TestDir[1]) / l) << " (1 = camera dir)";
        }
    }

    void SetTrack(bool on) { s_Track = on; }
    bool Track() { return s_Track; }
    void SetRemoveAfter(int s) { s_RemoveAfter = s < 0 ? 0 : s; }
    int RemoveAfter() { return s_RemoveAfter; }
    int Count() { return s_Count; }
    const Trail* Get(int i) { return i >= 0 && i < s_Count ? &s_Trails[i] : nullptr; }
    const char* Status() { return s_Status; }

    void Clear() {
        s_Count = 0;
        s_Next = 0;
        SetStatus("trails cleared");
    }

    bool SendTest() {
        auto li = game::ReadLink();
        if (!li.valid) { SetStatus("Link not found"); return false; }
        float right[2], fwd[2];
        if (!game::CameraAxes(right, fwd)) { fwd[0] = 0; fwd[1] = 1; }
        float pos[3] = {li.pos[0] + fwd[0] * 0.6f, li.pos[1] + 0.1f, li.pos[2] + fwd[1] * 0.6f};
        if (!spawn::RequestFacing(ActorName, pos, fwd)) { SetStatus("spawn queue full, try again"); return false; }
        memcpy(s_TestPos, pos, sizeof(pos));
        memcpy(s_TestDir, fwd, sizeof(fwd));
        s_TestWait = TestWaitFrames;
        SetStatus("test chu queued");
        return true;
    }

    void Tick() {
        s_Frame++;
        if ((s_Frame % 30) == 0) {
            char m[64];
            if (gamedata::GetString(gamedata::StrMap, m, sizeof(m)) && strncmp(m, s_Map, sizeof(s_Map)) != 0) {
                if (s_Map[0] && s_Count) { s_Count = 0; s_Next = 0; SetStatus("map changed: trails cleared"); }
                memcpy(s_Map, m, sizeof(s_Map));
            }
        }
        bool anyLive = false;
        for (int i = 0; i < s_Count; i++) anyLive |= s_Trails[i].live;
        if (!s_Track && !s_TestWait && !anyLive) return;
        u64 data;
        s32 cap;
        if (!Table(&data, &cap)) return;
        if (s_TestWait) {
            if (--s_TestWait == 0) SetStatus("test chu not found: did it spawn? (see log)");
        }
        if ((s_Track || s_TestWait) && (s_Frame % 3) == 0) Find(data, cap);
        auto li = game::ReadLink();
        for (int i = 0; i < s_Count; i++) {
            Trail& tr = s_Trails[i];
            Tracked& t = s_Tracked[i];
            if (!tr.live) continue;
            if (!Alive(t, data, cap)) { Ended(i); continue; }
            const float* p = reinterpret_cast<const float*>(t.actor + Pos);
            if (!t.started) {
                /* in Link's hand: keep the last place, start once it is away from him */
                if (!tr.test && li.valid && Dist2(p, li.pos) < LeaveDist * LeaveDist) { memcpy(t.held, p, sizeof(t.held)); continue; }
                t.started = true;
                if (!tr.test) Push(tr, t.held);
            }
            Push(tr, p);
            tr.frames++;
            if (tr.test && tr.frames == 20) LogDirection(tr);
            if (tr.test && s_RemoveAfter && tr.frames >= u32(s_RemoveAfter) * FramesPerSecond) {
                if (actors::Delete(t.actor)) { Ended(i); SetStatus("test chu removed before it exploded"); }
            }
        }
    }

}
