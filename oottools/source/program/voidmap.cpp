#include "voidmap.hpp"
#include "log.hpp"
#include "mem.hpp"
#include <atomic>
#include <cmath>
#include <cstring>

namespace oot::voidmap {

    namespace {
        /* The ray the void probe casts (main+0x38b6c4..0x38b83c): query object, its cast, two result copies. */
        constexpr u64 QueryCtor = 0x32093b0;
        constexpr u64 QueryCast = 0x542060;
        constexpr u64 ResultCopy1 = 0x541a20;
        constexpr u64 ResultCopy2 = 0x5472b0;
        constexpr float RayLength = 5000.0f;  /* WorldInfoParam/Player +0x44 is -1: the probe's default */
        constexpr float GoldenAngle = 3.8832221f;
        constexpr int Rays = 64;

        alignas(16) u8 s_Query[0x800];
        alignas(16) u8 s_Result1[0x800];
        alignas(16) u8 s_Result2[0x800];

        Sample s_Samples[MaxSamples];
        float s_Dir[Rays][3];
        bool s_DirReady;

        struct Request { float center[3]; float half, step; u32 rays; };
        Request s_Pending;
        std::atomic<u32> s_Req{0};  /* 1 start, 2 stop */

        Status s_Status = Status::Idle;
        Request s_Grid;
        u32 s_Side, s_Total;
        std::atomic<u32> s_Done{0};
        u32 s_Sample, s_Ray;
        float s_Best3, s_BestSide, s_BestHit[3];
        bool s_Any;

        void MakeDirs() {
            for (int i = 0; i < Rays; i++) {
                float y = 1.0f - float(2 * i + 1) / 64.0f;
                float r = sinf(acosf(y));
                float a = float(i) * GoldenAngle;
                float d[3] = {cosf(a) * r, y, sinf(a) * r};
                float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                for (int k = 0; k < 3; k++) s_Dir[i][k] = d[k] / n;
            }
            s_DirReady = true;
        }

        bool Cast(const float o[3], const float d[3], float hit[3]) {
            const u64 m = mem::MainBase();
            reinterpret_cast<void (*)(void*)>(m + QueryCtor)(s_Query);
            memcpy(s_Query + 0x2C, o, 12);
            memcpy(s_Query + 0x458, d, 12);
            float len = RayLength;
            memcpy(s_Query + 0x464, &len, 4);
            s_Query[0x48] = 1;
            reinterpret_cast<bool (*)(void*)>(m + QueryCast)(s_Query);
            reinterpret_cast<void (*)(void*, void*)>(m + ResultCopy1)(s_Result1, s_Query + 0x50);
            reinterpret_cast<void (*)(void*, void*)>(m + ResultCopy2)(s_Result2, s_Result1);
            bool ok = s_Result2[0x274] & 1;
            if (ok) memcpy(hit, s_Result2 + 0x258, 12);
            /* The query's member at +8 is released through its vtable (+0x18), like the probe does. */
            u64 member = reinterpret_cast<u64>(s_Query) + 8;
            u64 vt = *reinterpret_cast<const u64*>(member);
            reinterpret_cast<void (*)(u64)>(*reinterpret_cast<const u64*>(vt + 0x18))(member);
            return ok;
        }

        void BeginSample() {
            s_Ray = 0;
            s_Best3 = 3.4e38f;
            s_BestSide = -1;
            s_Any = false;
        }
    }

    void Start(const float center[3], float half, float step, u32 raysPerFrame) {
        Request r{};
        for (int i = 0; i < 3; i++) r.center[i] = center[i];
        r.half = half < 0 ? 0 : half;
        r.step = step < 0.25f ? 0.25f : step;
        r.rays = raysPerFrame ? raysPerFrame : 128;
        s_Pending = r;
        s_Req.store(1);
    }

    void Stop() { s_Req.store(2); }

    void Tick() {
        if (u32 req = s_Req.exchange(0)) {
            if (req == 2) { if (s_Status == Status::Running) s_Status = Status::Done; }
            else {
                if (!s_DirReady) MakeDirs();
                s_Grid = s_Pending;
                u32 side = u32(s_Grid.half * 2 / s_Grid.step) + 1;
                s_Side = side > MaxSide ? MaxSide : side;
                s_Total = s_Side * s_Side;
                s_Done.store(0);
                s_Sample = 0;
                BeginSample();
                s_Status = Status::Running;
                Line l; l << "[oottools] void map started, points "; l.Dec(s_Total);
            }
        }
        if (s_Status != Status::Running) return;
        const float x0 = s_Grid.center[0] - s_Grid.step * float(s_Side - 1) / 2;
        const float z0 = s_Grid.center[2] - s_Grid.step * float(s_Side - 1) / 2;
        for (u32 budget = s_Grid.rays; budget && s_Sample < s_Total; budget--) {
            float p[3] = {x0 + float(s_Sample % s_Side) * s_Grid.step, s_Grid.center[1], z0 + float(s_Sample / s_Side) * s_Grid.step};
            float h[3];
            if (Cast(p, s_Dir[s_Ray], h)) {
                float dx = h[0] - p[0], dy = h[1] - p[1], dz = h[2] - p[2];
                float d3 = dx * dx + dy * dy + dz * dz;
                if (d3 < s_Best3) {
                    s_Best3 = d3;
                    s_BestSide = sqrtf(dx * dx + dz * dz);
                    for (int k = 0; k < 3; k++) s_BestHit[k] = h[k];
                    s_Any = true;
                }
            }
            if (++s_Ray < Rays) continue;
            Sample& s = s_Samples[s_Sample];
            for (int k = 0; k < 3; k++) { s.pos[k] = p[k]; s.hit[k] = s_Any ? s_BestHit[k] : 0; }
            s.sideways = s_Any ? s_BestSide : -1;
            s.distance = s_Any ? sqrtf(s_Best3) : -1;
            s_Sample++;
            s_Done.store(s_Sample);
            BeginSample();
        }
        if (s_Sample >= s_Total) {
            s_Status = Status::Done;
            Line l; l << "[oottools] void map done";
        }
    }

    Status GetStatus() { return s_Status; }
    u32 Done() { return s_Done.load(); }
    u32 Total() { return s_Total; }
    const Sample* Samples() { return s_Samples; }

    void Grid(float center[3], float* half, float* step, u32* side) {
        for (int i = 0; i < 3; i++) center[i] = s_Grid.center[i];
        *half = s_Grid.half; *step = s_Grid.step; *side = s_Side;
    }

}
