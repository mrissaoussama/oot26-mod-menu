#include "terrain.hpp"
#include "overlay.hpp"
#include "sdfs.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::terrain {

    namespace {
        struct Header { char magic[4]; u32 version; float cell, originX, originZ; u32 nx, nz, flagCount; };
        struct CellIndex { u32 offset, count; };
        struct Tri { s16 v[9]; u8 material, sub; u16 flag; u8 edges, pad; };
        static_assert(sizeof(Header) == 32 && sizeof(Tri) == 24);

        constexpr int MaxIndex = 65536;
        constexpr int MaxFlags = 8192;
        constexpr int MaxTris = 100000;
        constexpr int MaxCells = 64;
        constexpr float Q = 1.0f / 32.0f;

        Header s_Header;
        CellIndex s_Index[MaxIndex];
        u64 s_Flags[MaxFlags];
        char s_Path[96];
        char s_Map[64];
        int s_State; /* 0 none, 1 ok, -1 missing */

        struct Cell { int ix, iz; u32 start, count; float x0, y0, z0; u32 edgeStart, edgeCount; };
        /* Edges to draw, decoded once when a cell loads. */
        struct WEdge { float a[3], b[3]; u8 color, cat; bool crease; u8 pad; };
        constexpr int MaxWEdges = 80000;
        WEdge s_WEdges[MaxWEdges];
        u32 s_WEdgeCount;
        Cell s_Cells[MaxCells];
        int s_CellCount;
        Tri s_Tris[MaxTris];
        u32 s_TriCount;
        int s_CenterX = 1 << 30, s_CenterZ = 1 << 30, s_LoadedRadius;

        /* Probe status per loaded triangle; kept for cells that stay loaded across a reload. */
        u8 s_Probe[MaxTris];
        u8 s_ProbeOld[MaxTris];
        Cell s_CellsOld[MaxCells];
        int s_CellCountOld;
        bool s_ProbeView;
        bool s_GripView;
        u32 s_ProbeCursor, s_ProbeTested, s_ProbeSeen, s_PassTested, s_PassSeen;

        u32 s_Mask = (1u << Floors) | (1u << Void) | (1u << NoRespawn) | (1u << Lava) | (1u << Water) | (1u << Slip) | (1u << Climb);
        float s_Range = 12.0f;

        constexpr u64 FlagSlip = 1ull << 2, FlagAbyss = 1ull << 4, FlagEdge = 1ull << 15, FlagNoRespawn = 1ull << 16;
        constexpr u64 FlagLadder = 0xB, FlagClimb = 1ull << 40, FlagHookshot = (1ull << 44) | (1ull << 50);
        constexpr u64 FlagSlipWithoutIronBoots = 1ull << 48;

        /* Link's CharacterControllerParam: on ground steeper than 50 degrees he slides down (SlopeLimitType
           Acceleration), from 74.9 degrees it is a wall. cos(50) and cos(74.9). */
        constexpr float CosSlide = 0.6428f, CosWall = 0.2605f;

        /* Cosine of the slope (1 flat, 0 vertical) of a triangle. */
        float SlopeCos(const float v[9]) {
            float u[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, w[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
            float n[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
            float l = __builtin_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (l <= 0) return 0;
            float c = n[1] / l;
            return c < 0 ? -c : c;
        }

        float Degrees(float c) {
            float s = __builtin_sqrtf(1 - c * c);
            bool swap = s > c;
            float x = swap ? c / s : s / c;
            float a = x * (0.785398f + 0.273f * (1 - x));
            if (swap) a = 1.570796f - a;
            return a * 57.29578f;
        }
    }

    Grip GripOf(u8 material, u64 flags, float slopeCos) {
        if (slopeCos < CosWall) return GripWall;
        if (material == 9 || material == 12 || material == 45) return GripHolds;
        if (flags & FlagSlipWithoutIronBoots) return GripIronBoots;
        if ((flags & FlagSlip) || material == 8 || material == 11 || material == 39 || material == 44) return GripSlides;
        if (slopeCos < CosSlide) return GripSlides;
        if (material == 15) return GripIce;
        return GripHolds;
    }

    namespace {

        /* Palette offsets (from PaletteBase). */
        enum Col { CVoid, CEdge, CNoRespawn, CLava, CWater, CBog, CSlip, CClimb, CHook, CGrass, CSand, CSnow, CStone, CMetal, CWood, CIce, COther, CShape, CFloor };
        constexpr u32 Colors[PaletteSize] = {
            0xFFC8008C, 0xFF3C00C8, 0xFFC8DC28, 0xFF006EFF, 0xFFE6783C, 0xFF28AA82, 0xFFFFEBBE, 0xFF3CFF3C, 0xFF50E6FF,
            0xFF3CA06E, 0xFF82CDE1, 0xFFFFFAFA, 0xFF969696, 0xFF91735F, 0xFF3273AF, 0xFFFFF0C8, 0xFFAAAAAA, 0xFF5A5A5A, 0xFFFF00FF,
        };

        const char* const CatNames[CatCount] = {
            "floors and walls (by material)", "void / edge of the world", "no respawn", "lava", "water and bog",
            "slippery", "climbable / ladders", "hookshot targets", "terrain shape lines",
        };

        const char* const MatNames[] = {
            "Undefined", "Soil", "Grass", "Sand", "HeavySand", "Snow", "HeavySnow", "Stone", "StoneSlip", "StoneNoSlip",
            "Metal", "MetalSlip", "MetalNoSlip", "WireNet", "Wood", "Ice", "Cloth", "Glass", "Bone", "Rope", "Character",
            "Ragdoll", "Meat", "Vegetable", "Bomb", "MagicBall", "Barrier", "AirWall", "Water", "HotWater", "IceWater",
            "Lava", "Bog", "ContaminatedWater", "Gas", "InvalidateRestartPos", "HorseSpeedLimit", "ForbidDynamicCutting",
            "ForbidHorseReturn", "WaterSlip", "HorseDelete", "DropItem", "Skulltula", "PoisonBog", "WoodSlip", "IceNoSlip",
        };
        const char* const SubNames[] = {
            "", "Soft", "Hard", "Light", "Heavy", "Marble", "DgnLight", "DgnHeavy", "Shallow", "Deep", "Moss", "Long",
            "WithMud", "Leaf", "Straw", "Thatch", "Thin", "Thick", "Ice", "Hot", "Poison", "StoneBottom", "Sherbet",
            "Carpet", "Leather", "Pile", "Spike", "SpikeWeak", "Black", "Yellow", "HorseReturnToSafePos", "Spore",
            "Terrain", "TerrainShallow", "WithStone", "WitheredLeaf", "SpiderWeb", "FloatingCarpet", "GanonCastleBridge",
            "SmallAmount", "MediumAmount", "LargeAmount", "FakeWall", "Vine", "WithSoil", "ZeldaBarrier", "MagicBeanLeaf",
            "SoilBottom", "StoneLightBottom", "SandBottom", "HorseForbidToSlide", "HammerNoThrough", "GanonSword", "KeepAwayDrop",
        };
        const char* const FlagNames[64] = {
            "LadderUp", "Ladder", "Slip", "LadderSide", "Abyss", "NarrowPlace", "FlowFall", "InvalidateRestartPosForHorse",
            "NoPreventFall", "NoStick", "IndoorCamera", "IndoorWithWall", "IndoorWithRoof", "IndoorStatIgnore", "Wet",
            "EdgeOfTheWorld", "DisableRespawn", "DisableSurfaceVelocity", "DisableImpulse", "DontIgnoreInertiaForce",
            "DontGenerateNavMesh", "Unridable", "DisableContactExceptAlready", "ForbiddenGeneratingEnemy",
            "ForbiddenGeneratingEnemyLeeverBig", "ForbiddenGeneratingAnimal", "ForbiddenGeneratingInsect",
            "ForbiddenGeneratingFish", "ForbiddenGeneratingBird", "ForbiddenGeneratingMaterial", "NonEnemySearch",
            "IgnoredByNavMesh", "Spike_Y_Minus", "Invalid_00", "BakeInstanceID", "Fruit", "ForbiddenPlayerWaitNarrow",
            "Invalid_02", "CameraAtBlock", "IgnoreAttach", "Climb", "NoClamber", "JumpField", "DelayClamber", "StickHookshot",
            "CameraChange", "ForbiddenExclusionGuay", "GlassTruthPassThrough", "SlipWithoutHeavyBoot", "ThroughPlayerAttack",
            "HookshotEffective", "NoHandClamber", "Invalid_03", "CameraPassThroughWhenOccluded", "DisableCGOForNavMesh",
            "CameraPassThroughUnder", "Fountain", "Low2dVolume", "FallLiftedCucco", "WallWater",
            "ForbiddenAllIfPlayerContacting", "ForbiddenCreateDrop", "Filter_Air", "GlassTruthPassThroughFloor",
        };
        /* Flags worth showing in the floor line (the rest are camera, nav mesh and spawn hints). */
        constexpr u64 ShownFlags = FlagLadder | (1ull << 3) | FlagSlip | FlagAbyss | (1ull << 5) | (1ull << 6) | (1ull << 8) | (1ull << 9) |
                                   (1ull << 14) | FlagEdge | FlagNoRespawn | (1ull << 21) | FlagClimb | (1ull << 41) | (1ull << 42) |
                                   (1ull << 43) | FlagHookshot | (1ull << 48) | (1ull << 51) | (1ull << 59);

        void Copy(char* dst, const char* src, int size) {
            int i = 0;
            for (; i < size - 1 && src[i]; i++) dst[i] = src[i];
            dst[i] = 0;
        }

        /* Category and palette color of a triangle. */
        int Classify(const Tri& t, int* color) {
            u64 f = t.flag < s_Header.flagCount ? s_Flags[t.flag] : 0;
            u8 m = t.material;
            if (f & FlagAbyss) { *color = CVoid; return Void; }
            if (f & FlagEdge) { *color = CEdge; return Void; }
            if ((f & FlagNoRespawn) || m == 35) { *color = CNoRespawn; return NoRespawn; }
            if (m == 31) { *color = CLava; return Lava; }
            if (m == 28 || m == 29 || m == 30 || m == 33 || m == 39) { *color = CWater; return Water; }
            if (m == 32 || m == 43) { *color = CBog; return Water; }
            if ((f & FlagSlip) || m == 8 || m == 11 || m == 44) { *color = CSlip; return Slip; }
            if (f & (FlagClimb | FlagLadder)) { *color = CClimb; return Climb; }
            if (f & FlagHookshot) { *color = CHook; return Hookshot; }
            switch (m) {
                case 1: case 2: *color = CGrass; break;
                case 3: case 4: *color = CSand; break;
                case 5: case 6: *color = CSnow; break;
                case 7: case 9: *color = CStone; break;
                case 10: case 12: case 13: *color = CMetal; break;
                case 14: *color = CWood; break;
                case 15: case 45: *color = CIce; break;
                default: *color = COther; break;
            }
            return Floors;
        }

        void Vertex(const Cell& c, const Tri& t, int i, float out[3]) {
            out[0] = c.x0 + t.v[i * 3] * Q;
            out[1] = c.y0 + t.v[i * 3 + 1] * Q;
            out[2] = c.z0 + t.v[i * 3 + 2] * Q;
        }

        bool OpenMap(const char* map) {
            Copy(s_Map, map, sizeof(s_Map));
            s_CellCount = 0;
            s_TriCount = 0;
            s_CenterX = s_CenterZ = 1 << 30;
            s_State = -1;
            int n = 0;
            for (const char* p = "sd:/oottools/terrain/"; *p; p++) s_Path[n++] = *p;
            for (const char* p = map; *p && n < 86; p++) s_Path[n++] = *p;
            for (const char* p = ".bin"; *p; p++) s_Path[n++] = *p;
            s_Path[n] = 0;
            if (sdfs::ReadAt(s_Path, 0, &s_Header, sizeof(s_Header)) != sizeof(s_Header) || memcmp(s_Header.magic, "OTTR", 4) != 0 ||
                s_Header.version != 1 || s_Header.nx * s_Header.nz > u32(MaxIndex) || s_Header.flagCount > u32(MaxFlags) || !(s_Header.cell > 0)) {
                Line l; l << "[oottools] terrain: no data for " << map;
                return false;
            }
            u64 indexBytes = u64(s_Header.nx) * s_Header.nz * sizeof(CellIndex);
            if (sdfs::ReadAt(s_Path, sizeof(Header), s_Index, indexBytes) != s64(indexBytes)) return false;
            u64 flagBytes = u64(s_Header.flagCount) * 8;
            if (flagBytes && sdfs::ReadAt(s_Path, sizeof(Header) + indexBytes, s_Flags, flagBytes) != s64(flagBytes)) return false;
            s_State = 1;
            Line l; l << "[oottools] terrain: " << map << " "; l.Dec(s_Header.nx) << "x"; l.Dec(s_Header.nz) << " cells";
            return true;
        }

        void LoadCells(int cx, int cz, int radius) {
            memcpy(s_ProbeOld, s_Probe, s_TriCount);
            memcpy(s_CellsOld, s_Cells, sizeof(Cell) * s_CellCount);
            s_CellCountOld = s_CellCount;
            s_ProbeCursor = 0;
            s_CellCount = 0;
            s_TriCount = 0;
            s_WEdgeCount = 0;
            /* Rings outward so the nearest cells win if the buffer fills up. */
            for (int ring = 0; ring <= radius; ring++) {
                for (int dz = -ring; dz <= ring; dz++) {
                    for (int dx = -ring; dx <= ring; dx++) {
                        if ((dx > -ring && dx < ring) && (dz > -ring && dz < ring)) continue;
                        int ix = cx + dx, iz = cz + dz;
                        if (ix < 0 || iz < 0 || ix >= int(s_Header.nx) || iz >= int(s_Header.nz) || s_CellCount >= MaxCells) continue;
                        const CellIndex& e = s_Index[ix + iz * s_Header.nx];
                        if (!e.count || s_TriCount + e.count > u32(MaxTris)) continue;
                        float baseY = 0;
                        if (sdfs::ReadAt(s_Path, e.offset, &baseY, 4) != 4) continue;
                        s64 want = s64(e.count) * s64(sizeof(Tri));
                        if (sdfs::ReadAt(s_Path, e.offset + 4, s_Tris + s_TriCount, u64(want)) != want) continue;
                        Cell& cell = s_Cells[s_CellCount++];
                        cell = Cell{ix, iz, s_TriCount, e.count, s_Header.originX + ix * s_Header.cell, baseY,
                                    s_Header.originZ + iz * s_Header.cell, s_WEdgeCount, 0};
                        s_TriCount += e.count;
                        memset(s_Probe + cell.start, 0, cell.count);
                        for (int o = 0; o < s_CellCountOld; o++)
                            if (s_CellsOld[o].ix == ix && s_CellsOld[o].iz == iz && s_CellsOld[o].count == cell.count)
                                memcpy(s_Probe + cell.start, s_ProbeOld + s_CellsOld[o].start, cell.count);
                        for (u32 i = cell.start; i < cell.start + cell.count; i++) {
                            const Tri& t = s_Tris[i];
                            if (!t.edges) continue;
                            int color;
                            int cat = Classify(t, &color);
                            float v[3][3];
                            for (int k = 0; k < 3; k++) Vertex(cell, t, k, v[k]);
                            for (int k = 0; k < 3 && s_WEdgeCount < u32(MaxWEdges); k++) {
                                bool border = t.edges & (1 << k), crease = t.edges & (8 << k);
                                if (!border && !crease) continue;
                                WEdge& w = s_WEdges[s_WEdgeCount++];
                                memcpy(w.a, v[k], 12);
                                memcpy(w.b, v[(k + 1) % 3], 12);
                                w.color = u8(color);
                                w.cat = u8(cat);
                                w.crease = crease;
                            }
                        }
                        cell.edgeCount = s_WEdgeCount - cell.edgeStart;
                    }
                }
            }
        }
    }

    namespace {
        /* Ray cache: cells read on demand, each with an 8x8 grid of triangle lists. */
        constexpr int RCells = 32, RTrisMax = 60000, RSub = 8, RListMax = 240000;
        struct RCell { int ix, iz; u32 start, count; float x0, y0, z0; u32 listStart[RSub * RSub + 1]; };
        RCell s_RCells[RCells];
        int s_RCellCount;
        Tri s_RTris[RTrisMax];
        u32 s_RTriCount;
        u32 s_RList[RListMax];
        u32 s_RListCount;
        char s_RMap[64];

        void RReset() { s_RCellCount = 0; s_RTriCount = 0; s_RListCount = 0; }

        void RVertex(const RCell& c, const Tri& t, int i, float out[3]) {
            out[0] = c.x0 + t.v[i * 3] * Q;
            out[1] = c.y0 + t.v[i * 3 + 1] * Q;
            out[2] = c.z0 + t.v[i * 3 + 2] * Q;
        }

        /* Two passes over the cell's triangles: count per sub-cell, then fill. */
        bool RBuildLists(RCell& c) {
            const float sub = s_Header.cell / RSub;
            static u32 counts[RSub * RSub];
            memset(counts, 0, sizeof(counts));
            for (int pass = 0; pass < 2; pass++) {
                if (pass == 1) {
                    u32 total = 0;
                    for (int k = 0; k < RSub * RSub; k++) { c.listStart[k] = s_RListCount + total; total += counts[k]; }
                    if (s_RListCount + total > u32(RListMax)) return false;
                    c.listStart[RSub * RSub] = s_RListCount + total;
                    s_RListCount += total;
                    memset(counts, 0, sizeof(counts));
                }
                for (u32 i = c.start; i < c.start + c.count; i++) {
                    const Tri& t = s_RTris[i];
                    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
                    for (int k = 0; k < 3; k++) {
                        float x = t.v[k * 3] * Q, z = t.v[k * 3 + 2] * Q;
                        if (x < lo[0]) lo[0] = x;
                        if (x > hi[0]) hi[0] = x;
                        if (z < lo[1]) lo[1] = z;
                        if (z > hi[1]) hi[1] = z;
                    }
                    int x0 = int(lo[0] / sub), x1 = int(hi[0] / sub), z0 = int(lo[1] / sub), z1 = int(hi[1] / sub);
                    if (x0 < 0) x0 = 0;
                    if (z0 < 0) z0 = 0;
                    if (x1 > RSub - 1) x1 = RSub - 1;
                    if (z1 > RSub - 1) z1 = RSub - 1;
                    for (int zz = z0; zz <= z1; zz++)
                        for (int xx = x0; xx <= x1; xx++) {
                            int k = xx + zz * RSub;
                            if (pass == 1) s_RList[c.listStart[k] + counts[k]] = i;
                            counts[k]++;
                        }
                }
            }
            return true;
        }

        RCell* RGet(int ix, int iz) {
            if (ix < 0 || iz < 0 || ix >= int(s_Header.nx) || iz >= int(s_Header.nz)) return nullptr;
            for (int k = 0; k < s_RCellCount; k++)
                if (s_RCells[k].ix == ix && s_RCells[k].iz == iz) return &s_RCells[k];
            const CellIndex& e = s_Index[ix + iz * s_Header.nx];
            if (e.count > u32(RTrisMax) / 2) return nullptr;
            if (s_RCellCount >= RCells || s_RTriCount + e.count > u32(RTrisMax) || s_RListCount + e.count * 6 > u32(RListMax)) RReset();
            RCell& c = s_RCells[s_RCellCount];
            c = RCell{};
            c.ix = ix;
            c.iz = iz;
            c.start = s_RTriCount;
            c.count = e.count;
            c.x0 = s_Header.originX + ix * s_Header.cell;
            c.z0 = s_Header.originZ + iz * s_Header.cell;
            if (e.count) {
                float baseY = 0;
                if (sdfs::ReadAt(s_Path, e.offset, &baseY, 4) != 4) return nullptr;
                s64 want = s64(e.count) * s64(sizeof(Tri));
                if (sdfs::ReadAt(s_Path, e.offset + 4, s_RTris + s_RTriCount, u64(want)) != want) return nullptr;
                c.y0 = baseY;
            }
            s_RTriCount += e.count;
            if (!RBuildLists(c)) { RReset(); return nullptr; }
            s_RCellCount++;
            return &c;
        }

        /* Moller-Trumbore, both sides. */
        bool RayTri(const float o[3], const float d[3], const float v[9], float maxT, float* t) {
            float e1[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, e2[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
            float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
            float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (det > -1e-9f && det < 1e-9f) return false;
            float inv = 1.0f / det;
            float s[3] = {o[0] - v[0], o[1] - v[1], o[2] - v[2]};
            float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
            if (u < 0 || u > 1) return false;
            float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
            float w = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
            if (w < 0 || u + w > 1) return false;
            float tt = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
            if (tt < 0 || tt > maxT) return false;
            *t = tt;
            return true;
        }
    }

    bool Ray(const char* map, const float o[3], const float dir[3], float maxT, Hit* hit) {
        if (!map || !map[0]) return false;
        if (strncmp(map, s_Map, sizeof(s_Map)) != 0) OpenMap(map);
        if (s_State != 1) return false;
        if (strncmp(s_RMap, s_Map, sizeof(s_RMap)) != 0) { RReset(); Copy(s_RMap, s_Map, sizeof(s_RMap)); }
        const float sub = s_Header.cell / RSub;
        float e[3] = {o[0] + dir[0] * maxT, o[1] + dir[1] * maxT, o[2] + dir[2] * maxT};
        float lx = (o[0] < e[0] ? o[0] : e[0]) - s_Header.originX, hx = (o[0] < e[0] ? e[0] : o[0]) - s_Header.originX;
        float lz = (o[2] < e[2] ? o[2] : e[2]) - s_Header.originZ, hz = (o[2] < e[2] ? e[2] : o[2]) - s_Header.originZ;
        int sx0 = int(__builtin_floorf(lx / sub)), sx1 = int(__builtin_floorf(hx / sub));
        int sz0 = int(__builtin_floorf(lz / sub)), sz1 = int(__builtin_floorf(hz / sub));
        if ((sx1 - sx0 + 1) * (sz1 - sz0 + 1) > 64) return false;
        bool found = false;
        float best = maxT;
        float bv[9] = {};
        u8 bcat = 0;
        constexpr int SeenMax = 1024;
        static u32 seen[SeenMax];
        int seenCount = 0;
        const bool multi = sx0 != sx1 || sz0 != sz1;
        for (int sz = sz0; sz <= sz1; sz++)
            for (int sx = sx0; sx <= sx1; sx++) {
                int ix = sx >= 0 ? sx / RSub : (sx - RSub + 1) / RSub, iz = sz >= 0 ? sz / RSub : (sz - RSub + 1) / RSub;
                RCell* c = RGet(ix, iz);
                if (!c || !c->count) continue;
                int k = (sx - ix * RSub) + (sz - iz * RSub) * RSub;
                for (u32 li = c->listStart[k]; li < c->listStart[k + 1]; li++) {
                    u32 i = s_RList[li];
                    if (multi) {
                        bool dup = false;
                        for (int q = 0; q < seenCount; q++)
                            if (seen[q] == i) { dup = true; break; }
                        if (dup) continue;
                        if (seenCount < SeenMax) seen[seenCount++] = i;
                    }
                    const Tri& t = s_RTris[i];
                    float v[9];
                    for (int m = 0; m < 3; m++) RVertex(*c, t, m, v + m * 3);
                    float tt;
                    if (!RayTri(o, dir, v, best, &tt)) continue;
                    best = tt;
                    found = true;
                    memcpy(bv, v, sizeof(bv));
                    int color;
                    bcat = u8(Classify(t, &color));
                }
            }
        if (!found) return false;
        float u[3] = {bv[3] - bv[0], bv[4] - bv[1], bv[5] - bv[2]}, w[3] = {bv[6] - bv[0], bv[7] - bv[1], bv[8] - bv[2]};
        float n[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
        float l = __builtin_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l <= 0) return false;
        if (n[0] * dir[0] + n[1] * dir[1] + n[2] * dir[2] > 0) l = -l;
        hit->t = best;
        for (int k = 0; k < 3; k++) hit->n[k] = n[k] / l;
        hit->cat = bcat;
        return true;
    }

    const char* CatName(int c) { return c >= 0 && c < CatCount ? CatNames[c] : "?"; }

    void SetPalette() {
        for (int i = 0; i < PaletteSize; i++) overlay::SetWireColor(PaletteBase + i, Colors[i]);
    }

    void SetMask(u32 mask) { s_Mask = mask; }
    u32 Mask() { return s_Mask; }
    void SetRange(float r) { s_Range = r < 2 ? 2 : r > 40 ? 40 : r; }
    float Range() { return s_Range; }
    int Loaded() { return s_State < 0 ? -1 : int(s_TriCount); }

    void Update(const char* map, const float center[3]) {
        if (!map[0]) return;
        if (strncmp(map, s_Map, sizeof(s_Map)) != 0) OpenMap(map);
        if (s_State != 1) return;
        float cell = s_Header.cell;
        int cx = int((center[0] - s_Header.originX) / cell), cz = int((center[2] - s_Header.originZ) / cell);
        int radius = int(s_Range / cell) + 1;
        if (cx == s_CenterX && cz == s_CenterZ && radius == s_LoadedRadius) return;
        s_CenterX = cx;
        s_CenterZ = cz;
        s_LoadedRadius = radius;
        LoadCells(cx, cz, radius);
    }

    int Draw(const float center[3], EdgeFn fn) {
        if (s_State != 1 || !s_Mask) return 0;
        float r2 = s_Range * s_Range;
        int drawn = 0;
        bool shape = s_Mask & (1u << Shape);
        for (int c = 0; c < s_CellCount; c++) {
            const Cell& cell = s_Cells[c];
            float nx = center[0] < cell.x0 ? cell.x0 : center[0] > cell.x0 + s_Header.cell ? cell.x0 + s_Header.cell : center[0];
            float nz = center[2] < cell.z0 ? cell.z0 : center[2] > cell.z0 + s_Header.cell ? cell.z0 + s_Header.cell : center[2];
            if ((nx - center[0]) * (nx - center[0]) + (nz - center[2]) * (nz - center[2]) > r2) continue;
            for (u32 i = cell.edgeStart; i < cell.edgeStart + cell.edgeCount; i++) {
                const WEdge& w = s_WEdges[i];
                if (w.crease ? !shape : !(s_Mask & (1u << w.cat))) continue;
                float mx = (w.a[0] + w.b[0]) * 0.5f - center[0], my = (w.a[1] + w.b[1]) * 0.5f - center[1], mz = (w.a[2] + w.b[2]) * 0.5f - center[2];
                if (mx * mx + my * my + mz * mz > r2) continue;
                fn(w.a, w.b, PaletteBase + (w.crease ? CShape : w.color));
                drawn++;
            }
        }
        return drawn;
    }

    int Fill(const float center[3], float fillRange, FillFn fn) {
        if (s_State != 1 || !s_Mask) return 0;
        float r2 = fillRange * fillRange;
        int n = 0;
        for (int c = 0; c < s_CellCount; c++) {
            const Cell& cell = s_Cells[c];
            float nx = center[0] < cell.x0 ? cell.x0 : center[0] > cell.x0 + s_Header.cell ? cell.x0 + s_Header.cell : center[0];
            float nz = center[2] < cell.z0 ? cell.z0 : center[2] > cell.z0 + s_Header.cell ? cell.z0 + s_Header.cell : center[2];
            if ((nx - center[0]) * (nx - center[0]) + (nz - center[2]) * (nz - center[2]) > r2) continue;
            for (u32 i = cell.start; i < cell.start + cell.count; i++) {
                const Tri& t = s_Tris[i];
                int color;
                int cat = Classify(t, &color);
                if (s_GripView ? (cat == Void || cat == Water || cat == Lava) : !s_ProbeView && !(s_Mask & (1u << cat))) continue;
                float v[9];
                for (int k = 0; k < 3; k++) Vertex(cell, t, k, v + k * 3);
                Grip g = GripHolds;
                if (s_GripView) {
                    g = GripOf(t.material, t.flag < s_Header.flagCount ? s_Flags[t.flag] : 0, SlopeCos(v));
                    if (g == GripWall) continue;
                }
                float mx = (v[0] + v[3] + v[6]) / 3 - center[0], my = (v[1] + v[4] + v[7]) / 3 - center[1], mz = (v[2] + v[5] + v[8]) / 3 - center[2];
                if (mx * mx + my * my + mz * mz > r2) continue;
                if (s_GripView) fn(v, g == GripHolds ? ProbeGreen : g == GripSlides ? ProbeRed : ProbeYellow);
                else if (s_ProbeView) {
                    u8 st = s_Probe[i];
                    fn(v, st == ProbeSeen ? ProbeGreen : st == ProbeNear ? ProbeYellow : st == ProbeUnseen ? ProbeRed : ProbeGrey);
                } else fn(v, PaletteBase + color);
                n++;
            }
        }
        return n;
    }

    void SetProbeView(bool on) { s_ProbeView = on; if (on) s_GripView = false; }
    void SetGripView(bool on) { s_GripView = on; if (on) s_ProbeView = false; }
    bool GripView() { return s_GripView; }
    bool ProbeView() { return s_ProbeView; }

    bool NextUntested(const float center[3], float range, int steps, u32* index, float v[9]) {
        if (s_State != 1 || !s_TriCount) return false;
        float r2 = range * range;
        for (int n = 0; n < steps; n++) {
            if (s_ProbeCursor >= s_TriCount) {
                s_ProbeCursor = 0;
                s_PassTested = s_ProbeTested; s_PassSeen = s_ProbeSeen;
                s_ProbeTested = s_ProbeSeen = 0;
            }
            u32 i = s_ProbeCursor++;
            const Cell* cell = nullptr;
            for (int c = 0; c < s_CellCount; c++)
                if (i >= s_Cells[c].start && i < s_Cells[c].start + s_Cells[c].count) { cell = &s_Cells[c]; break; }
            if (!cell) continue;
            float w[9];
            for (int k = 0; k < 3; k++) Vertex(*cell, s_Tris[i], k, w + k * 3);
            float mx = (w[0] + w[3] + w[6]) / 3 - center[0], my = (w[1] + w[4] + w[7]) / 3 - center[1], mz = (w[2] + w[5] + w[8]) / 3 - center[2];
            if (mx * mx + my * my + mz * mz > r2) continue;
            if (s_Probe[i] != ProbeUntested) {
                s_ProbeTested++;
                if (s_Probe[i] == ProbeSeen) s_ProbeSeen++;
                continue;
            }
            *index = i;
            memcpy(v, w, sizeof(w));
            return true;
        }
        return false;
    }

    void SetProbe(u32 index, ProbeStatus st) { if (index < s_TriCount) s_Probe[index] = st; }

    void ProbeCounts(u32* tested, u32* seen) { *tested = s_PassTested; *seen = s_PassSeen; }

    namespace {
        /* Closest point of triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5). */
        void ClosestOnTri(const float p[3], const float a[3], const float b[3], const float c[3], float out[3]) {
            float ab[3], ac[3], ap[3];
            for (int k = 0; k < 3; k++) { ab[k] = b[k] - a[k]; ac[k] = c[k] - a[k]; ap[k] = p[k] - a[k]; }
            auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
            auto set = [&](const float* base, const float* d, float t) { for (int k = 0; k < 3; k++) out[k] = base[k] + d[k] * t; };
            float d1 = dot(ab, ap), d2 = dot(ac, ap);
            if (d1 <= 0 && d2 <= 0) { memcpy(out, a, 12); return; }
            float bp[3];
            for (int k = 0; k < 3; k++) bp[k] = p[k] - b[k];
            float d3 = dot(ab, bp), d4 = dot(ac, bp);
            if (d3 >= 0 && d4 <= d3) { memcpy(out, b, 12); return; }
            float vc = d1 * d4 - d3 * d2;
            if (vc <= 0 && d1 >= 0 && d3 <= 0) { set(a, ab, d1 / (d1 - d3)); return; }
            float cp[3];
            for (int k = 0; k < 3; k++) cp[k] = p[k] - c[k];
            float d5 = dot(ab, cp), d6 = dot(ac, cp);
            if (d6 >= 0 && d5 <= d6) { memcpy(out, c, 12); return; }
            float vb = d5 * d2 - d1 * d6;
            if (vb <= 0 && d2 >= 0 && d6 <= 0) { set(a, ac, d2 / (d2 - d6)); return; }
            float va = d3 * d6 - d5 * d4;
            if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
                float bc[3];
                for (int k = 0; k < 3; k++) bc[k] = c[k] - b[k];
                set(b, bc, (d4 - d3) / ((d4 - d3) + (d5 - d6)));
                return;
            }
            float den = 1 / (va + vb + vc), v = vb * den, w = vc * den;
            for (int k = 0; k < 3; k++) out[k] = a[k] + ab[k] * v + ac[k] * w;
        }
    }

    const char* MaterialName(u8 m) { return m < sizeof(MatNames) / sizeof(MatNames[0]) ? MatNames[m] : "?"; }

    int Standable(const float pos[3], float range, Spot* out, int max) {
        if (s_State != 1 || max <= 0) return 0;
        constexpr int Cand = 48;
        Spot c[Cand];
        int n = 0;
        float r2 = range * range;
        for (int ci = 0; ci < s_CellCount; ci++) {
            const Cell& cell = s_Cells[ci];
            float nx = pos[0] < cell.x0 ? cell.x0 : pos[0] > cell.x0 + s_Header.cell ? cell.x0 + s_Header.cell : pos[0];
            float nz = pos[2] < cell.z0 ? cell.z0 : pos[2] > cell.z0 + s_Header.cell ? cell.z0 + s_Header.cell : pos[2];
            if ((nx - pos[0]) * (nx - pos[0]) + (nz - pos[2]) * (nz - pos[2]) > r2) continue;
            for (u32 i = cell.start; i < cell.start + cell.count; i++) {
                const Tri& t = s_Tris[i];
                int color;
                int cat = Classify(t, &color);
                if (cat == Void || cat == Water || cat == Lava) continue;
                float v[9];
                for (int k = 0; k < 3; k++) Vertex(cell, t, k, v + k * 3);
                float sc = SlopeCos(v);
                if (GripOf(t.material, t.flag < s_Header.flagCount ? s_Flags[t.flag] : 0, sc) != GripHolds) continue;
                float q[3];
                ClosestOnTri(pos, v, v + 3, v + 6, q);
                float dx = q[0] - pos[0], dy = q[1] - pos[1], dz = q[2] - pos[2];
                float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > r2) continue;
                float d = __builtin_sqrtf(d2);
                /* one spot per 1.5 m (and 1 m of height): keep the closer */
                int same = -1;
                for (int k = 0; k < n; k++) {
                    float ex = c[k].pos[0] - q[0], ez = c[k].pos[2] - q[2], ey = c[k].pos[1] - q[1];
                    if (ex * ex + ez * ez < 2.25f && ey > -1 && ey < 1) { same = k; break; }
                }
                Spot s{{q[0], q[1], q[2]}, d, Degrees(sc), t.material};
                if (same >= 0) { if (d < c[same].dist) c[same] = s; continue; }
                if (n < Cand) { c[n++] = s; continue; }
                int far = 0;
                for (int k = 1; k < n; k++) if (c[k].dist > c[far].dist) far = k;
                if (d < c[far].dist) c[far] = s;
            }
        }
        int m = 0;
        for (; m < max && m < n; m++) {
            int best = m;
            for (int k = m + 1; k < n; k++) if (c[k].dist < c[best].dist) best = k;
            Spot x = c[m]; c[m] = c[best]; c[best] = x;
            out[m] = c[m];
        }
        return m;
    }

    Floor Under(const float pos[3]) {
        Floor best{};
        if (s_State != 1) return best;
        for (int c = 0; c < s_CellCount; c++) {
            const Cell& cell = s_Cells[c];
            if (pos[0] < cell.x0 - 4 || pos[0] > cell.x0 + s_Header.cell + 4 || pos[2] < cell.z0 - 4 || pos[2] > cell.z0 + s_Header.cell + 4) continue;
            for (u32 i = cell.start; i < cell.start + cell.count; i++) {
                const Tri& t = s_Tris[i];
                float v[3][3];
                for (int k = 0; k < 3; k++) Vertex(cell, t, k, v[k]);
                /* Barycentric test in x/z. */
                float d = (v[1][2] - v[2][2]) * (v[0][0] - v[2][0]) + (v[2][0] - v[1][0]) * (v[0][2] - v[2][2]);
                if (d > -1e-6f && d < 1e-6f) continue;
                float a = ((v[1][2] - v[2][2]) * (pos[0] - v[2][0]) + (v[2][0] - v[1][0]) * (pos[2] - v[2][2])) / d;
                float b = ((v[2][2] - v[0][2]) * (pos[0] - v[2][0]) + (v[0][0] - v[2][0]) * (pos[2] - v[2][2])) / d;
                float g = 1 - a - b;
                if (a < 0 || b < 0 || g < 0) continue;
                float y = a * v[0][1] + b * v[1][1] + g * v[2][1];
                if (y > pos[1] + 0.5f || (best.valid && y <= best.y)) continue;
                best.valid = true;
                best.y = y;
                best.material = t.material;
                best.sub = t.sub;
                best.flags = t.flag < s_Header.flagCount ? s_Flags[t.flag] : 0;
                for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) best.tri[k * 3 + j] = v[k][j];
            }
        }
        return best;
    }

    void Describe(const Floor& f, char* out, int size) {
        int n = 0;
        auto put = [&](const char* s) { while (*s && n < size - 1) out[n++] = *s++; };
        if (!f.valid) { put("no floor data"); out[n] = 0; return; }
        put(f.material < sizeof(MatNames) / sizeof(MatNames[0]) ? MatNames[f.material] : "?");
        if (f.sub && f.sub < sizeof(SubNames) / sizeof(SubNames[0])) { put(" ("); put(SubNames[f.sub]); put(")"); }
        u64 shown = f.flags & ShownFlags;
        bool first = true;
        for (int i = 0; i < 64; i++) {
            if (!(shown & (1ull << i))) continue;
            put(first ? " [" : ", ");
            put(FlagNames[i]);
            first = false;
        }
        if (!first) put("]");
        float c = SlopeCos(f.tri);
        char deg[8];
        int d = int(Degrees(c) + 0.5f), k = 0;
        if (d >= 10) deg[k++] = char('0' + d / 10);
        deg[k++] = char('0' + d % 10);
        deg[k] = 0;
        put("  ");
        put(deg);
        put(" deg  ");
        static const char* const GripNames[] = {"grip", "SLIDES", "slides unless iron boots", "ice (keeps momentum)", "wall"};
        put(GripNames[GripOf(f.material, f.flags, c)]);
        out[n] = 0;
    }

}
