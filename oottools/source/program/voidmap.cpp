#include "voidmap.hpp"
#include "log.hpp"
#include "mem.hpp"
#include "game.hpp"
#include "terrain.hpp"
#include "collview.hpp"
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

        /* Points origin + i * u + j * v (i < nu, j < nv); center/half/step describe a horizontal grid when there is one. */
        struct Request { float center[3]; float half, step; u32 rays; float origin[3], u[3], v[3]; u32 nu, nv; };
        Request s_Pending;
        std::atomic<u32> s_Req{0};  /* 1 start, 2 stop */

        Status s_Status = Status::Idle;
        Request s_Grid;
        u32 s_Side, s_Total;
        std::atomic<u32> s_Done{0};
        u32 s_Sample, s_Ray;
        float s_Best3, s_BestSide, s_BestHit[3];
        bool s_Any;

        /* Open addressing set of hit cubes, keyed by the packed cell; s_Voxels keeps them in hit order. */
        constexpr u32 TableSize = MaxVoxels * 2;
        u64 s_Table[TableSize];
        Voxel s_Voxels[MaxVoxels];
        std::atomic<u32> s_VoxelCount{0};

        void AddVoxel(const float h[3], const float d[3]) {
            u32 n = s_VoxelCount.load();
            if (n >= MaxVoxels) return;
            s32 c[3];
            for (int k = 0; k < 3; k++) c[k] = s32(floorf(h[k] + d[k] * 0.05f));
            for (int k = 0; k < 3; k++) if (c[k] < -32000 || c[k] > 32000) return;
            u64 key = (u64(u16(c[0])) | u64(u16(c[1])) << 16 | u64(u16(c[2])) << 32) + 1;
            u32 i = u32((key * 0x9E3779B97F4A7C15ull) >> 47) & (TableSize - 1);
            while (s_Table[i]) {
                if (s_Table[i] == key) return;
                i = (i + 1) & (TableSize - 1);
            }
            s_Table[i] = key;
            s_Voxels[n] = Voxel{s16(c[0]), s16(c[1]), s16(c[2]), 0};
            s_VoxelCount.store(n + 1);
        }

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

        bool Cast(const float o[3], const float d[3], float hit[3], float rayLength = RayLength) {
            const u64 m = mem::MainBase();
            reinterpret_cast<void (*)(void*)>(m + QueryCtor)(s_Query);
            memcpy(s_Query + 0x2C, o, 12);
            memcpy(s_Query + 0x458, d, 12);
            float len = rayLength;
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

        float s_DownPts[MaxDown][3];
        float s_DownHit[MaxDown];
        std::atomic<u32> s_DownTotal{0}, s_DownDone{0}, s_DownRays{256};
        std::atomic<bool> s_DownBusy{false};

        constexpr int LiveCount = LiveSide * LiveSide;
        constexpr u32 LiveRays = 256;
        bool s_LiveOn;
        LiveView s_LiveShown;
        float s_LiveOrigin[3], s_LiveWork[LiveCount];
        int s_LiveSample = -1, s_LiveRay;
        float s_LiveBest3, s_LiveBestSide;

        void LiveTick() {
            if (s_LiveSample < 0) {
                auto li = game::ReadLink();
                if (!li.valid) return;
                for (int k = 0; k < 3; k += 2)
                    s_LiveOrigin[k] = floorf(li.pos[k] / LiveStep + 0.5f) * LiveStep - LiveStep * (LiveSide - 1) / 2;
                s_LiveOrigin[1] = li.pos[1];
                s_LiveSample = 0; s_LiveRay = 0; s_LiveBest3 = 3.4e38f; s_LiveBestSide = -1;
            }
            for (u32 budget = LiveRays; budget && s_LiveSample < LiveCount; budget--) {
                float p[3] = {s_LiveOrigin[0] + float(s_LiveSample % LiveSide) * LiveStep, s_LiveOrigin[1],
                              s_LiveOrigin[2] + float(s_LiveSample / LiveSide) * LiveStep};
                float h[3];
                if (Cast(p, s_Dir[s_LiveRay], h)) {
                    float dx = h[0] - p[0], dy = h[1] - p[1], dz = h[2] - p[2];
                    float d3 = dx * dx + dy * dy + dz * dz;
                    if (d3 < s_LiveBest3) { s_LiveBest3 = d3; s_LiveBestSide = sqrtf(dx * dx + dz * dz); }
                }
                if (++s_LiveRay < Rays) continue;
                s_LiveWork[s_LiveSample++] = s_LiveBestSide;
                s_LiveRay = 0; s_LiveBest3 = 3.4e38f; s_LiveBestSide = -1;
            }
            if (s_LiveSample < LiveCount) return;
            memcpy(s_LiveShown.origin, s_LiveOrigin, sizeof(s_LiveOrigin));
            memcpy(s_LiveShown.sideways, s_LiveWork, sizeof(s_LiveWork));
            s_LiveShown.ready = true;
            s_LiveSample = -1;
        }

        /* Surface test for the probe view: the probe's ray cast in along the triangle's normal from 1.5 out on the
           front side only (where Link is), at the centroid and 2/3 of the way to each corner. A sample counts when
           the hit is within 1.1 of the surface. */
        constexpr int SurfacePerFrame = 48;

        bool SurfaceHit(const float c[3], const float n[3]) {
            float o[3] = {c[0] + n[0] * 1.5f, c[1] + n[1] * 1.5f, c[2] + n[2] * 1.5f};
            float d[3] = {-n[0], -n[1], -n[2]}, h[3];
            if (!Cast(o, d, h, 4.0f)) return false;
            float dx = h[0] - o[0], dy = h[1] - o[1], dz = h[2] - o[2];
            return fabsf(sqrtf(dx * dx + dy * dy + dz * dz) - 1.5f) <= 1.1f;
        }

        void SurfaceTick() {
            auto li = game::ReadLink();
            if (!li.valid) return;
            float range = collview::FillRange() > 0 ? collview::FillRange() : 20.0f;
            for (int k = 0; k < SurfacePerFrame; k++) {
                u32 idx;
                float v[9];
                if (!terrain::NextUntested(li.pos, range, 4000, &idx, v)) return;
                float a[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, b[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
                float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
                float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len < 1e-6f) { terrain::SetProbe(idx, terrain::ProbeUnseen); continue; }
                for (int i = 0; i < 3; i++) n[i] /= len;
                float c[3] = {(v[0] + v[3] + v[6]) / 3, (v[1] + v[4] + v[7]) / 3, (v[2] + v[5] + v[8]) / 3};
                int hits = SurfaceHit(c, n);
                for (int corner = 0; corner < 3; corner++) {
                    float p[3];
                    for (int i = 0; i < 3; i++) p[i] = c[i] + (v[corner * 3 + i] - c[i]) * (2.0f / 3.0f);
                    hits += SurfaceHit(p, n);
                }
                terrain::SetProbe(idx, hits == 4 ? terrain::ProbeSeen : hits ? terrain::ProbeNear : terrain::ProbeUnseen);
            }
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
        u32 side = u32(r.half * 2 / r.step) + 1;
        if (side > MaxSide) side = MaxSide;
        r.nu = r.nv = side;
        r.origin[0] = r.center[0] - r.step * float(side - 1) / 2;
        r.origin[1] = r.center[1];
        r.origin[2] = r.center[2] - r.step * float(side - 1) / 2;
        r.u[0] = r.step; r.v[2] = r.step;
        s_Pending = r;
        s_Req.store(1);
    }

    void StartPlane(const float origin[3], const float u[3], const float v[3], u32 nu, u32 nv, u32 raysPerFrame) {
        Request r{};
        for (int i = 0; i < 3; i++) { r.origin[i] = origin[i]; r.u[i] = u[i]; r.v[i] = v[i]; r.center[i] = origin[i]; }
        r.nu = nu ? nu : 1;
        r.nv = nv ? nv : 1;
        if (r.nu > MaxSamples) r.nu = MaxSamples;
        if (r.nu * r.nv > MaxSamples) r.nv = MaxSamples / r.nu;
        r.rays = raysPerFrame ? raysPerFrame : 128;
        s_Pending = r;
        s_Req.store(1);
    }

    void Stop() { s_Req.store(2); }

    void SetLive(bool on) {
        s_LiveOn = on;
        if (!on) { s_LiveShown.ready = false; s_LiveSample = -1; }
    }
    bool LiveOn() { return s_LiveOn; }
    const LiveView& Live() { return s_LiveShown; }

    bool AddDown(u32 first, const float* xyz, u32 count, u32 raysPerFrame) {
        if (first + count > MaxDown) return false;
        if (first == 0) { s_DownTotal.store(0); s_DownDone.store(0); }
        s_DownBusy.store(true);
        memcpy(s_DownPts[first], xyz, count * 12);
        s_DownRays.store(raysPerFrame ? raysPerFrame : 256);
        s_DownTotal.store(first + count);
        s_DownBusy.store(false);
        return true;
    }
    u32 DownTotal() { return s_DownTotal.load(); }
    u32 DownDone() { return s_DownDone.load(); }
    const float* DownHits() { return s_DownHit; }

    void Tick() {
        if (u32 req = s_Req.exchange(0)) {
            if (req == 2) { if (s_Status == Status::Running) s_Status = Status::Done; }
            else {
                if (!s_DirReady) MakeDirs();
                s_Grid = s_Pending;
                s_Side = s_Grid.nu;
                s_Total = s_Grid.nu * s_Grid.nv;
                s_Done.store(0);
                s_VoxelCount.store(0);
                memset(s_Table, 0, sizeof(s_Table));
                s_Sample = 0;
                BeginSample();
                s_Status = Status::Running;
                Line l; l << "[oottools] void map started, points "; l.Dec(s_Total);
            }
        }
        if (!s_DownBusy.load()) {
            u32 total = s_DownTotal.load(), done = s_DownDone.load();
            static const float Down[3] = {0, -1, 0};
            for (u32 budget = s_DownRays.load(); budget && done < total; budget--, done++) {
                float o[3] = {s_DownPts[done][0], s_DownPts[done][1] + 2.0f, s_DownPts[done][2]};
                float h[3];
                s_DownHit[done] = Cast(o, Down, h, 50.0f) ? h[1] : NAN;
            }
            s_DownDone.store(done);
        }
        if (s_Status != Status::Running) {
            if (terrain::ProbeView()) SurfaceTick();
            if (s_LiveOn) { if (!s_DirReady) MakeDirs(); LiveTick(); }
            return;
        }
        for (u32 budget = s_Grid.rays; budget && s_Sample < s_Total; budget--) {
            float fi = float(s_Sample % s_Side), fj = float(s_Sample / s_Side), p[3];
            for (int k = 0; k < 3; k++) p[k] = s_Grid.origin[k] + fi * s_Grid.u[k] + fj * s_Grid.v[k];
            float h[3];
            if (Cast(p, s_Dir[s_Ray], h)) {
                AddVoxel(h, s_Dir[s_Ray]);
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

    u32 VoxelCount() { return s_VoxelCount.load(); }
    const Voxel* Voxels() { return s_Voxels; }

    Status GetStatus() { return s_Status; }
    u32 Done() { return s_Done.load(); }
    u32 Total() { return s_Total; }
    const Sample* Samples() { return s_Samples; }

    void Grid(float center[3], float* half, float* step, u32* side) {
        for (int i = 0; i < 3; i++) center[i] = s_Grid.center[i];
        *half = s_Grid.half; *step = s_Grid.step; *side = s_Side;
    }

}
