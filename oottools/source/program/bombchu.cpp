#include "bombchu.hpp"
#include "game.hpp"
#include "gamedata.hpp"
#include "terrain.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::bombchu {

    namespace {
        constexpr const char* ActorName = "Item_Bombchu";
        /* Actor table: +0x4C capacity, +0x50 slot array of actor pointers (0 = free). */
        constexpr u64 ActorTable = 0x4E94870, ActorVt = 0x4B25E18, Pos = 0x31C, NamePtr = 0x20;
        /* Candidate rotation of an actor: the 3x3 right before the position. */
        constexpr u64 Rot = 0x2F8;
        constexpr int MaxSlots = 8192;
        constexpr u64 TicksPerSecond = 19200000;
        /* In Link's hand the chu stays this close to him (horizontally). */
        constexpr float HeldDist = 0.75f;
        constexpr float MinStep = 0.05f;

        /* Item_Bombchu_Remake: BombchuParam CctRadius, CharacterControllerParam GravityScale and MaxGroundAngle. */
        constexpr float Radius = 0.23f, Gravity = 9.8f * 2.0f, CosAdsorb = 0.342f;
        constexpr float SimDt = 1.0f / 30.0f;
        constexpr int SimFramesPerTick = 70;

        struct Tracked {
            u64 actor;
            s32 slot;
            bool started;
            float last[3];
            u64 t0;        /* tick when it left Link */
            float len;     /* path length since t0 */
            float lenMark; /* length and tick at 0.3 s, for the speed */
            u64 tMark;
            float lenLast;
            u64 tLast;
            float heading[2];
        };

        Trail s_Trails[MaxTrails];
        Tracked s_Tracked[MaxTrails];
        int s_Count, s_Next;
        bool s_Track = true;
        int s_Aim = AimHolding;
        float s_Speed = 5.0f, s_Fuse = 7.0f;
        bool s_Calibrated;
        u32 s_Frame;
        char s_Map[64];
        char s_Status[96];

        /* aim simulation */
        struct Sim {
            float p[3], f[3], n[3], v[3];
            bool air;
            float airTime;
            int frame;
            int end;
        } s_Sim;
        float s_AimPts[MaxPoints][3];
        volatile int s_AimN;
        int s_AimEnd;
        float s_AimKeyPos[3], s_AimKeyDir[2];
        bool s_AimOn;

        template<typename T> T At(u64 a) { return *reinterpret_cast<const T*>(a); }

        void SetStatus(const char* a, const char* b = "") {
            int k = 0;
            for (const char* p = a; *p && k < 95; p++) s_Status[k++] = *p;
            for (const char* p = b; *p && k < 95; p++) s_Status[k++] = *p;
            s_Status[k] = 0;
        }

        float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        float Dist2(const float a[3], const float b[3]) {
            float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return dx * dx + dy * dy + dz * dz;
        }
        float Flat2(const float a[3], const float b[3]) {
            float dx = a[0] - b[0], dz = a[2] - b[2];
            return dx * dx + dz * dz;
        }
        bool Normalize(float v[3]) {
            float l = __builtin_sqrtf(Dot(v, v));
            if (l < 1e-4f) return false;
            v[0] /= l; v[1] /= l; v[2] /= l;
            return true;
        }
        /* v minus its part along n, normalized. */
        bool Tangent(const float v[3], const float n[3], float out[3]) {
            float d = Dot(v, n);
            out[0] = v[0] - d * n[0]; out[1] = v[1] - d * n[1]; out[2] = v[2] - d * n[2];
            return Normalize(out);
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

        /* Pooled chus wait at the origin. */
        bool InPool(const float p[3]) { return p[0] > -0.01f && p[0] < 0.01f && p[1] > -0.01f && p[1] < 0.01f && p[2] > -0.01f && p[2] < 0.01f; }

        /* Link's facing on the ground plane: third column of the rotation before his position when that is a rotation,
           else the camera's forward. */
        bool LinkForward(u64 obj, float out[2], bool* fromLink) {
            *fromLink = false;
            if (obj && mem::Accessible(obj + Rot, 36, Perm_R)) {
                const float* m = reinterpret_cast<const float*>(obj + Rot);
                float c0 = m[0] * m[0] + m[3] * m[3] + m[6] * m[6], c2 = m[2] * m[2] + m[5] * m[5] + m[8] * m[8];
                float x = m[2], z = m[8];
                float l = __builtin_sqrtf(x * x + z * z);
                if (c0 > 0.98f && c0 < 1.02f && c2 > 0.98f && c2 < 1.02f && l > 0.7f) {
                    out[0] = x / l; out[1] = z / l;
                    *fromLink = true;
                    return true;
                }
            }
            float right[2];
            return game::CameraAxes(right, out);
        }

        void Push(Trail& tr, const float p[3]) {
            if (tr.n && Dist2(tr.pts[tr.n - 1], p) < MinStep * MinStep) return;
            if (tr.n == MaxPoints) {
                for (int i = 1; i < MaxPoints / 2; i++) memcpy(tr.pts[i], tr.pts[i * 2], sizeof(tr.pts[0]));
                tr.n = MaxPoints / 2;
            }
            memcpy(tr.pts[tr.n++], p, sizeof(tr.pts[0]));
        }

        void Ended(int i) {
            Trail& tr = s_Trails[i];
            Tracked& t = s_Tracked[i];
            tr.live = false;
            if (!t.started) return;
            Line l; l << "[oottools] bombchu ended after "; l.F(tr.seconds) << " s, "; l.F(t.len) << " m";
            if (t.tMark && t.tLast > t.tMark + TicksPerSecond / 2) {
                float sp = (t.lenLast - t.lenMark) * float(TicksPerSecond) / float(t.tLast - t.tMark);
                l << ", speed "; l.F(sp) << " m/s";
                if (sp > 1 && sp < 30) { s_Speed = sp; s_Calibrated = true; }
            }
            /* chus that hit something end early; the longest run is the fuse */
            if (tr.seconds > s_Fuse && tr.seconds < 20) s_Fuse = tr.seconds;
            l << ", aim fuse now "; l.F(s_Fuse);
            if (tr.n) { l << ", end "; l.F(tr.pts[tr.n - 1][0]) << " "; l.F(tr.pts[tr.n - 1][1]) << " "; l.F(tr.pts[tr.n - 1][2]); }
            SetStatus("chu measured: aim line speed and fuse updated");
        }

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

        /* Out of the pool and near Link = the chu he holds or just put down. Also says whether one is in his hand. */
        bool Find(u64 data, s32 cap, const game::LinkInfo& li, bool record) {
            bool holding = false;
            for (s32 s = 0; s < cap; s++) {
                u64 a = At<u64>(data + u64(s) * 8);
                if (!IsChu(a)) continue;
                const float* p = reinterpret_cast<const float*>(a + Pos);
                if (InPool(p) || !li.valid || Dist2(p, li.pos) > 3.0f * 3.0f) continue;
                if (Flat2(p, li.pos) < HeldDist * HeldDist) holding = true;
                if (!record || Known(a)) continue;
                int i = NewSlot();
                Trail& tr = s_Trails[i];
                tr.n = 0;
                tr.live = true;
                tr.seconds = 0;
                s_Tracked[i] = Tracked{};
                s_Tracked[i].actor = a;
                s_Tracked[i].slot = s;
                memcpy(s_Tracked[i].last, p, 12);
                Line l; l << "[oottools] bombchu out of the pool at "; l.F(p[0]) << " "; l.F(p[1]) << " "; l.F(p[2]);
            }
            return holding;
        }

        void Follow(u64 data, s32 cap, const game::LinkInfo& li) {
            const u64 now = svcGetSystemTick();
            for (int i = 0; i < s_Count; i++) {
                Trail& tr = s_Trails[i];
                Tracked& t = s_Tracked[i];
                if (!tr.live) continue;
                if (t.slot >= cap || At<u64>(data + u64(t.slot) * 8) != t.actor || !IsChu(t.actor)) { Ended(i); continue; }
                const float* p = reinterpret_cast<const float*>(t.actor + Pos);
                if (InPool(p) || Dist2(p, t.last) > 3.0f * 3.0f) { Ended(i); continue; }
                if (!t.started) {
                    if (li.valid && Flat2(p, li.pos) < HeldDist * HeldDist) { memcpy(t.last, p, 12); continue; }
                    t.started = true;
                    t.t0 = now;
                    Push(tr, t.last);
                    if (li.valid) {
                        float f[2];
                        bool fromLink;
                        if (LinkForward(li.obj, f, &fromLink)) { t.heading[0] = f[0]; t.heading[1] = f[1]; }
                        Line l; l << "[oottools] bombchu left Link, facing from " << (fromLink ? "Link rot" : "camera");
                        l << ", released "; l.F(__builtin_sqrtf(Flat2(p, li.pos))) << " m from him, dy "; l.F(p[1] - li.pos[1]);
                    }
                }
                t.len += __builtin_sqrtf(Dist2(p, t.last));
                memcpy(t.last, p, 12);
                Push(tr, p);
                tr.seconds = float(now - t.t0) / float(TicksPerSecond);
                if (!t.tMark && tr.seconds >= 0.3f) {
                    t.tMark = now;
                    t.lenMark = t.len;
                    float dx = p[0] - tr.pts[0][0], dz = p[2] - tr.pts[0][2], l = __builtin_sqrtf(dx * dx + dz * dz);
                    if (l > 0.2f) {
                        Line g; g << "[oottools] bombchu heading dot with aim "; g.F((dx * t.heading[0] + dz * t.heading[1]) / l);
                    }
                }
                t.lenLast = t.len;
                t.tLast = now;
            }
        }

        /* aim simulation */

        void SimStart(const float link[3], const float dir[2]) {
            Sim& s = s_Sim;
            s = Sim{};
            s.f[0] = dir[0]; s.f[2] = dir[1];
            s.n[1] = 1;
            float start[3] = {link[0] + dir[0] * 0.5f, link[1] + 0.6f, link[2] + dir[1] * 0.5f};
            const float down[3] = {0, -1, 0};
            terrain::Hit h;
            if (terrain::Ray(s_Map, start, down, 2.0f, &h)) {
                float c[3] = {start[0], start[1] - h.t, start[2]};
                if (h.n[1] >= CosAdsorb) memcpy(s.n, h.n, 12);
                Tangent(s.f, s.n, s.f);
                for (int k = 0; k < 3; k++) s.p[k] = c[k] + s.n[k] * Radius;
            } else {
                memcpy(s.p, start, 12);
                s.air = true;
            }
            s_AimN = 0;
            s_AimEnd = EndNone;
        }

        void Record() {
            if (s_AimN >= MaxPoints) return;
            const Sim& s = s_Sim;
            float c[3] = {s.p[0] - s.n[0] * Radius, s.p[1] - s.n[1] * Radius, s.p[2] - s.n[2] * Radius};
            memcpy(s_AimPts[s_AimN], c, 12);
            s_AimN = s_AimN + 1;
        }

        bool Liquid(const terrain::Hit& h) {
            if (h.cat == terrain::Water) { s_Sim.end = EndWater; return true; }
            if (h.cat == terrain::Lava) { s_Sim.end = EndLava; return true; }
            return false;
        }

        void SimSub(float dt) {
            Sim& s = s_Sim;
            terrain::Hit h;
            if (s.air) {
                s.v[1] -= Gravity * dt;
                float d[3] = {s.v[0] * dt, s.v[1] * dt, s.v[2] * dt};
                float len = __builtin_sqrtf(Dot(d, d)), dir[3] = {d[0], d[1], d[2]};
                if (!Normalize(dir)) return;
                if (terrain::Ray(s_Map, s.p, dir, len + Radius, &h)) {
                    if (Liquid(h)) return;
                    float c[3] = {s.p[0] + dir[0] * h.t, s.p[1] + dir[1] * h.t, s.p[2] + dir[2] * h.t};
                    memcpy(s.n, h.n, 12);
                    if (!Tangent(s.v, s.n, s.f) && !Tangent(s.f, s.n, s.f)) { const float x[3] = {1, 0, 0}; Tangent(x, s.n, s.f); }
                    for (int k = 0; k < 3; k++) s.p[k] = c[k] + s.n[k] * Radius;
                    s.air = false;
                    s.airTime = 0;
                } else {
                    for (int k = 0; k < 3; k++) s.p[k] += d[k];
                    s.airTime += dt;
                    if (s.airTime > 3) s.end = EndFell;
                }
                return;
            }
            const float step = s_Speed * dt;
            /* wall or slope ahead: turn onto it, the old up becomes the way forward (up a wall, along a ceiling) */
            if (terrain::Ray(s_Map, s.p, s.f, step + Radius, &h) && Dot(h.n, s.n) < 0.995f) {
                if (Liquid(h)) return;
                float c[3] = {s.p[0] + s.f[0] * h.t, s.p[1] + s.f[1] * h.t, s.p[2] + s.f[2] * h.t};
                float old[3] = {s.n[0], s.n[1], s.n[2]};
                memcpy(s.n, h.n, 12);
                if (!Tangent(old, s.n, s.f)) Tangent(s.f, s.n, s.f);
                for (int k = 0; k < 3; k++) s.p[k] = c[k] + s.n[k] * Radius;
                return;
            }
            for (int k = 0; k < 3; k++) s.p[k] += s.f[k] * step;
            float down[3] = {-s.n[0], -s.n[1], -s.n[2]};
            if (terrain::Ray(s_Map, s.p, down, Radius + 0.3f, &h) && Dot(h.n, s.n) >= CosAdsorb) {
                if (Liquid(h)) return;
                float c[3] = {s.p[0] + down[0] * h.t, s.p[1] + down[1] * h.t, s.p[2] + down[2] * h.t};
                memcpy(s.n, h.n, 12);
                Tangent(s.f, s.n, s.f);
                for (int k = 0; k < 3; k++) s.p[k] = c[k] + s.n[k] * Radius;
                return;
            }
            /* past an edge: look back under it for the face going down and wrap onto it */
            float q[3] = {s.p[0] + down[0] * (Radius + 0.15f), s.p[1] + down[1] * (Radius + 0.15f), s.p[2] + down[2] * (Radius + 0.15f)};
            float back[3] = {-s.f[0], -s.f[1], -s.f[2]};
            if (terrain::Ray(s_Map, q, back, step + Radius + 0.3f, &h) && Dot(h.n, s.n) < 0.9f) {
                if (Liquid(h)) return;
                float c[3] = {q[0] + back[0] * h.t, q[1] + back[1] * h.t, q[2] + back[2] * h.t};
                memcpy(s.n, h.n, 12);
                if (!Tangent(down, s.n, s.f)) Tangent(s.f, s.n, s.f);
                for (int k = 0; k < 3; k++) s.p[k] = c[k] + s.n[k] * Radius;
                return;
            }
            s.air = true;
            for (int k = 0; k < 3; k++) s.v[k] = s.f[k] * s_Speed;
        }

        void SimRun(int frames) {
            Sim& s = s_Sim;
            const int fuseFrames = int(s_Fuse / SimDt + 0.5f);
            int subs = int(s_Speed * SimDt / 0.08f) + 1;
            for (int i = 0; i < frames && s.end == EndNone; i++) {
                for (int k = 0; k < subs && s.end == EndNone; k++) SimSub(SimDt / subs);
                s.frame++;
                Record();
                if (s.end == EndNone && s.frame >= fuseFrames) s.end = EndFuse;
            }
            if (s.end != EndNone) s_AimEnd = s.end;
        }

        void UpdateAim(const game::LinkInfo& li, bool holding) {
            bool on = s_Aim == AimAlways || (s_Aim == AimHolding && holding);
            if (!on || !li.valid) { s_AimOn = false; s_AimN = 0; return; }
            float dir[2];
            bool fromLink;
            if (!LinkForward(li.obj, dir, &fromLink)) { s_AimOn = false; s_AimN = 0; return; }
            bool moved = !s_AimOn || Dist2(li.pos, s_AimKeyPos) > 0.1f * 0.1f || dir[0] * s_AimKeyDir[0] + dir[1] * s_AimKeyDir[1] < 0.9995f;
            if (moved) {
                memcpy(s_AimKeyPos, li.pos, 12);
                memcpy(s_AimKeyDir, dir, 8);
                SimStart(li.pos, dir);
                s_AimOn = true;
            }
            if (s_Sim.end == EndNone) SimRun(SimFramesPerTick);
        }
    }

    void SetAim(int m) { s_Aim = m < 0 || m >= AimModeCount ? AimOff : m; }
    int Aim() { return s_Aim; }
    void SetTrack(bool on) { s_Track = on; }
    bool Track() { return s_Track; }
    void SetSpeed(float v) { s_Speed = v < 0.5f ? 0.5f : v > 30 ? 30 : v; s_AimOn = false; }
    float Speed() { return s_Speed; }
    void SetFuse(float v) { s_Fuse = v < 1 ? 1 : v > 20 ? 20 : v; s_AimOn = false; }
    float Fuse() { return s_Fuse; }
    bool Calibrated() { return s_Calibrated; }
    int Count() { return s_Count; }
    const Trail* Get(int i) { return i >= 0 && i < s_Count ? &s_Trails[i] : nullptr; }
    const char* Status() { return s_Status; }

    const char* EndName(int e) {
        switch (e) {
            case EndFuse: return "fuse runs out (explodes)";
            case EndWater: return "reaches water";
            case EndLava: return "reaches lava";
            case EndFell: return "falls (nothing below)";
            case EndNoMap: return "no terrain file for this map";
            default: return "computing";
        }
    }

    int AimPath(const float (**pts)[3], int* end) {
        *pts = s_AimPts;
        *end = s_AimEnd;
        return s_AimOn ? s_AimN : 0;
    }

    void Clear() {
        s_Count = 0;
        s_Next = 0;
        SetStatus("trails cleared");
    }

    void Tick() {
        s_Frame++;
        if ((s_Frame % 30) == 1) {
            char m[64];
            if (gamedata::GetString(gamedata::StrMap, m, sizeof(m)) && strncmp(m, s_Map, sizeof(s_Map)) != 0) {
                if (s_Map[0] && s_Count) { s_Count = 0; s_Next = 0; SetStatus("map changed: trails cleared"); }
                memcpy(s_Map, m, sizeof(s_Map));
                s_AimOn = false;
            }
        }
        bool anyLive = false;
        for (int i = 0; i < s_Count; i++) anyLive |= s_Trails[i].live;
        if (!s_Track && s_Aim == AimOff && !anyLive) { s_AimOn = false; return; }
        u64 data;
        s32 cap;
        if (!Table(&data, &cap)) return;
        auto li = game::ReadLink();
        static bool s_Holding;
        if ((s_Frame % 3) == 0) s_Holding = Find(data, cap, li, s_Track);
        Follow(data, cap, li);
        if (s_Map[0] && terrain::Loaded() < 0) { s_AimOn = s_Aim != AimOff; s_AimN = 0; s_AimEnd = EndNoMap; return; }
        UpdateAim(li, s_Holding);
    }

}
