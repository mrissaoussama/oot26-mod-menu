#include "collview.hpp"
#include "overlay.hpp"
#include "freecam.hpp"
#include "gamedata.hpp"
#include "game.hpp"
#include "sdfs.hpp"
#include "terrain.hpp"
#include "abyss.hpp"
#include "voidmap.hpp"
#include "enemyhp.hpp"
#include "platform.hpp"
#include "bombchu.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::collview {

    namespace {
        void Copy(char* dst, const char* src, int size) {
            int i = 0;
            for (; i < size - 1 && src[i]; i++) dst[i] = src[i];
            dst[i] = 0;
        }

        constexpr const char* Path = "sd:/oottools/geom.bin";
        constexpr int MaxMaps = 128;
        constexpr int MaxEdges = 24576;

        constexpr int MaxFaces = 2048;
        constexpr int MaxConds = 512;
        constexpr int MaxEnums = 8, MaxEnumValues = 32;
        constexpr int InactiveColor = 46, PlatformColor = 47, ChuColor = 48, AimColor = 49;

        struct MapEntryV1 { char name[48]; u32 offset; u32 count; };
        struct MapEntry { char name[48]; u32 offset; u32 count; u32 faceOffset; u32 faceCount; };
        /* cond: index into the condition table, 0 = always (version 1 files have 0 there). */
        struct Edge { float a[3]; float b[3]; u8 kind; u8 pad; u16 cond; };
        /* Top side of a void zone, drawn as a grid. */
        struct Face { float v[9]; u8 kind; u8 pad; u16 cond; };
        static_assert(sizeof(MapEntryV1) == 56 && sizeof(MapEntry) == 64 && sizeof(Edge) == 28 && sizeof(Face) == 40);
        struct EnumInfo { u32 hash; u32 count; u32 values[MaxEnumValues]; char names[MaxEnumValues][12]; };

        MapEntry s_Index[MaxMaps];
        int s_MapCount = -2; /* -2 not read, -1 missing */
        Edge s_Edges[MaxEdges];
        int s_EdgeCount = -1;
        Face s_Faces[MaxFaces];
        int s_FaceCount;

        /* Conditions (geom.bin version 2): GameData checks that switch zones on and off, e.g. the castle escape steps. */
        u8 s_CondBlob[16384];
        const u8* s_Code;
        u32 s_CodeSize;
        u32 s_CondOff[MaxConds];
        int s_CondCount;
        EnumInfo s_Enums[MaxEnums];
        int s_EnumCount;
        u8 s_CondState[MaxConds]; /* 0 off, 1 on, 2 unknown */
        bool s_CondUsed[MaxConds];
        int s_MapEnum = -1;
        int s_EvalEnum;
        bool s_ShowInactive = true;
        constexpr int MaxMarkers = 16;
        float s_Markers[MaxMarkers][3];
        int s_MarkerCount;
        u32 s_MarkerFrame, s_DrawFrame;
        char s_Map[64];
        char s_LoadedMap[64];
        u32 s_Frame;
        int s_Drawn;
        bool s_Enabled;
        bool s_WasDrawing;
        u32 s_Mask = (1u << Player) | (1u << Object) | (1u << Void) | (1u << NoRespawn) | (1u << Loading) | (1u << Climb) | (1u << Push);
        float s_Range = 40.0f;
        int s_Thick = 2;
        bool s_FloorHighlight = true;
        float s_FillRange = 0;
        int s_FillStride = 6;
        u32 s_CostUs;
        char s_FloorText[96];
        u32 s_FloorFrame;

        constexpr u32 Bright[KindCount] = {
            0xFFFFE000, 0xFFFF40A0, 0xFFC0C0C0, 0xFF2020FF, 0xFF0080FF, 0xFF00FFFF,
            0xFF40FF40, 0xFFFF6020, 0xFFA0FFA0, 0xFFC080FF, 0xFFC0C000,
        };
        constexpr const char* Names[KindCount] = {
            "walls (Link)", "walls (enemies)", "objects", "void", "no respawn", "loading zones",
            "climb", "push walls", "safe path", "events", "whirlpools",
        };

        u32 Dim(u32 c) { return 0xFF000000 | ((c >> 1) & 0x007F7F7F); }

        u32 U32(const u8* p) { u32 v; memcpy(&v, p, 4); return v; }

        /* Condition block: u32 enums, enums x {hash, count, count x {value hash, name[12]}}, u32 conds, offsets, code. */
        void LoadConds(u32 offset, u32 size) {
            s_CondCount = s_EnumCount = 0;
            if (!size || size > sizeof(s_CondBlob) || sdfs::ReadAt(Path, offset, s_CondBlob, size) != s64(size)) return;
            const u8 *p = s_CondBlob, *end = s_CondBlob + size;
            u32 ne = U32(p); p += 4;
            for (u32 i = 0; i < ne && p + 8 <= end; i++) {
                u32 h = U32(p), c = U32(p + 4);
                p += 8;
                if (p + c * 16 > end) return;
                if (s_EnumCount < MaxEnums && c <= u32(MaxEnumValues)) {
                    EnumInfo& e = s_Enums[s_EnumCount++];
                    e.hash = h;
                    e.count = c;
                    for (u32 k = 0; k < c; k++) { e.values[k] = U32(p + k * 16); memcpy(e.names[k], p + k * 16 + 4, 12); e.names[k][11] = 0; }
                }
                p += c * 16;
            }
            if (p + 4 > end) return;
            u32 nc = U32(p); p += 4;
            if (p + nc * 4 > end) return;
            int n = nc < u32(MaxConds) ? int(nc) : MaxConds;
            for (int i = 0; i < n; i++) s_CondOff[i] = U32(p + i * 4);
            s_Code = p + nc * 4;
            s_CodeSize = u32(end - s_Code);
            s_CondCount = n;
            Line l; l << "[oottools] collview: conditions "; l.Dec(s_CondCount) << ", enums "; l.Dec(s_EnumCount);
        }

        /* 0 false, 1 true, 2 unknown (GameData not readable, or a check the file can't express). */
        int Eval(const u8*& p, const u8* end, int depth) {
            if (p >= end || depth > 32) return 2;
            u8 op = *p++;
            switch (op) {
                case 0x01: return 1;
                case 0x02: return 0;
                case 0x10: {
                    if (p + 9 > end) { p = end; return 2; }
                    u8 ei = p[0];
                    u32 tm = U32(p + 1), fm = U32(p + 5);
                    p += 9;
                    u32 v = 0;
                    if (ei >= s_EnumCount || !gamedata::Get(gamedata::Enum, s_Enums[ei].hash, &v)) return 2;
                    s_EvalEnum = ei;
                    for (u32 k = 0; k < s_Enums[ei].count; k++)
                        if (s_Enums[ei].values[k] == v) return (tm >> k) & 1 ? 1 : (fm >> k) & 1 ? 0 : 2;
                    return 2;
                }
                case 0x11: {
                    if (p + 4 > end) { p = end; return 2; }
                    u32 h = U32(p), v = 0;
                    p += 4;
                    return gamedata::Get(gamedata::Bool, h, &v) ? (v ? 1 : 0) : 2;
                }
                case 0x20:
                case 0x21: {
                    if (p >= end) return 2;
                    int n = *p++, r = op == 0x20 ? 1 : 0;
                    for (int i = 0; i < n; i++) {
                        int x = Eval(p, end, depth + 1);
                        if (op == 0x20) r = (r == 0 || x == 0) ? 0 : (r == 2 || x == 2) ? 2 : 1;
                        else r = (r == 1 || x == 1) ? 1 : (r == 2 || x == 2) ? 2 : 0;
                    }
                    return r;
                }
                case 0x22: {
                    int x = Eval(p, end, depth + 1);
                    return x == 2 ? 2 : 1 - x;
                }
                default: return 2;
            }
        }

        void UpdateConds() {
            for (int i = 1; i < s_CondCount; i++) {
                if (!s_CondUsed[i] || s_CondOff[i] >= s_CodeSize) continue;
                const u8* p = s_Code + s_CondOff[i];
                s_EvalEnum = -1;
                s_CondState[i] = u8(Eval(p, s_Code + s_CodeSize, 0));
                if (s_EvalEnum >= 0) s_MapEnum = s_EvalEnum;
            }
        }

        int CondState(u16 c) { return c == 0 ? 1 : c < s_CondCount ? s_CondState[c] : 2; }

        bool ReadIndex() {
            if (s_MapCount != -2) return s_MapCount > 0;
            struct { char magic[4]; u32 version, maps; } h{};
            if (sdfs::ReadAt(Path, 0, &h, sizeof(h)) != sizeof(h) || memcmp(h.magic, "OTGM", 4) != 0 || (h.version != 1 && h.version != 2)) {
                s_MapCount = -1;
                Line l; l << "[oottools] collview: " << Path << " missing or invalid";
                return false;
            }
            int n = h.maps < u32(MaxMaps) ? int(h.maps) : MaxMaps;
            if (h.version == 1) {
                static MapEntryV1 v1[MaxMaps];
                if (sdfs::ReadAt(Path, sizeof(h), v1, u64(n) * sizeof(MapEntryV1)) != s64(n * sizeof(MapEntryV1))) { s_MapCount = -1; return false; }
                for (int i = 0; i < n; i++) { memcpy(s_Index[i].name, v1[i].name, 48); s_Index[i].offset = v1[i].offset; s_Index[i].count = v1[i].count; s_Index[i].faceOffset = s_Index[i].faceCount = 0; }
            } else {
                u32 cond[2] = {};
                if (sdfs::ReadAt(Path, sizeof(h), cond, sizeof(cond)) != sizeof(cond) ||
                    sdfs::ReadAt(Path, sizeof(h) + sizeof(cond), s_Index, u64(n) * sizeof(MapEntry)) != s64(n * sizeof(MapEntry))) { s_MapCount = -1; return false; }
                LoadConds(cond[0], cond[1]);
            }
            s_MapCount = n;
            return true;
        }

        void LoadMap() {
            Copy(s_LoadedMap, s_Map, sizeof(s_LoadedMap));
            s_EdgeCount = 0;
            s_FaceCount = 0;
            s_MapEnum = -1;
            memset(s_CondUsed, 0, sizeof(s_CondUsed));
            if (!ReadIndex()) { s_EdgeCount = -1; return; }
            for (int i = 0; i < s_MapCount; i++) {
                if (strncmp(s_Index[i].name, s_Map, sizeof(s_Index[i].name)) != 0) continue;
                u32 n = s_Index[i].count < u32(MaxEdges) ? s_Index[i].count : u32(MaxEdges);
                s64 got = sdfs::ReadAt(Path, s_Index[i].offset, s_Edges, u64(n) * sizeof(Edge));
                s_EdgeCount = got > 0 ? int(got / sizeof(Edge)) : 0;
                u32 nf = s_Index[i].faceCount < u32(MaxFaces) ? s_Index[i].faceCount : u32(MaxFaces);
                if (nf) {
                    got = sdfs::ReadAt(Path, s_Index[i].faceOffset, s_Faces, u64(nf) * sizeof(Face));
                    s_FaceCount = got > 0 ? int(got / sizeof(Face)) : 0;
                }
                break;
            }
            for (int i = 0; i < s_EdgeCount; i++) if (s_Edges[i].cond < MaxConds) s_CondUsed[s_Edges[i].cond] = true;
            for (int i = 0; i < s_FaceCount; i++) if (s_Faces[i].cond < MaxConds) s_CondUsed[s_Faces[i].cond] = true;
            UpdateConds();
            Line l; l << "[oottools] collview: map " << s_Map << " edges "; l.Dec(s_EdgeCount) << " void tops "; l.Dec(s_FaceCount);
        }

        void SetPalette() {
            for (int k = 0; k < KindCount; k++) {
                overlay::SetWireColor(k * 2, Bright[k]);
                overlay::SetWireColor(k * 2 + 1, Dim(Bright[k]));
            }
        }

        struct Proj {
            float m[12];
            float sx, sy;  /* 1/(tan*aspect), 1/tan */
            float W, H;
            void View(const float p[3], float v[3]) const {
                for (int r = 0; r < 3; r++) v[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
            }
            void Screen(const float v[3], float& x, float& y) const {
                float iz = 1.0f / -v[2];
                x = W * 0.5f * (1 + v[0] * iz * sx);
                y = H * 0.5f * (1 - v[1] * iz * sy);
            }
        };

        const Proj* s_Proj;
        terrain::Floor s_Floor;

        void DrawEdge(const Proj& P, const float a[3], const float b[3], int color) {
            constexpr float Near = 0.1f;
            float va[3], vb[3];
            P.View(a, va);
            P.View(b, vb);
            bool ina = -va[2] > Near, inb = -vb[2] > Near;
            if (!ina && !inb) return;
            if (!ina || !inb) {
                float t = (-Near - va[2]) / (vb[2] - va[2]);
                float c[3] = {va[0] + (vb[0] - va[0]) * t, va[1] + (vb[1] - va[1]) * t, -Near};
                if (!ina) memcpy(va, c, sizeof(c)); else memcpy(vb, c, sizeof(c));
            }
            float x0, y0, x1, y1;
            P.Screen(va, x0, y0);
            P.Screen(vb, x1, y1);
            const float lim = 1e5f;
            if (x0 < -lim || x0 > lim || y0 < -lim || y0 > lim || x1 < -lim || x1 > lim || y1 < -lim || y1 > lim) return;
            overlay::WireLine(x0, y0, x1, y1, color);
            s_Drawn++;
        }

        /* Grid lines `step` apart in x and z across a (near horizontal) triangle, only within r of the center:
           reads as a surface in perspective, which screen stripes on huge zones don't. */
        int GridTri(const Proj& P, const float* t, float step, const float c[3], float r, int color, int budget) {
            int drawn = 0;
            for (int axis = 0; axis <= 2 && drawn < budget; axis += 2) {
                int other = 2 - axis;
                float lo = t[axis], hi = t[axis];
                for (int k = 1; k < 3; k++) { if (t[k * 3 + axis] < lo) lo = t[k * 3 + axis]; if (t[k * 3 + axis] > hi) hi = t[k * 3 + axis]; }
                if (lo < c[axis] - r) lo = c[axis] - r;
                if (hi > c[axis] + r) hi = c[axis] + r;
                if (lo > hi) continue;
                for (float v = float(s64(lo / step + (lo > 0 ? 1 : 0))) * step; v <= hi && drawn < budget; v += step) {
                    float pts[2][3];
                    int n = 0;
                    for (int k = 0; k < 3 && n < 2; k++) {
                        const float *a = t + k * 3, *b = t + ((k + 1) % 3) * 3;
                        float da = a[axis] - v, db = b[axis] - v;
                        if ((da > 0) == (db > 0) || da == db) continue;
                        float s = da / (da - db);
                        for (int j = 0; j < 3; j++) pts[n][j] = a[j] + (b[j] - a[j]) * s;
                        n++;
                    }
                    if (n < 2) continue;
                    /* clamp along the other axis to the range square */
                    float o0 = pts[0][other], o1 = pts[1][other], d = o1 - o0;
                    float s0 = 0, s1 = 1;
                    if (d != 0) {
                        float a0 = (c[other] - r - o0) / d, a1 = (c[other] + r - o0) / d;
                        if (a0 > a1) { float x = a0; a0 = a1; a1 = x; }
                        if (a0 > s0) s0 = a0;
                        if (a1 < s1) s1 = a1;
                    } else if (o0 < c[other] - r || o0 > c[other] + r) continue;
                    if (s0 >= s1) continue;
                    float p0[3], p1[3];
                    for (int j = 0; j < 3; j++) { p0[j] = pts[0][j] + (pts[1][j] - pts[0][j]) * s0; p1[j] = pts[0][j] + (pts[1][j] - pts[0][j]) * s1; }
                    DrawEdge(P, p0, p1, color);
                    drawn++;
                }
            }
            return drawn;
        }

        void DrawBox(const Proj& P, const float lo[3], const float hi[3], int color) {
            float c[8][3];
            for (int i = 0; i < 8; i++) { c[i][0] = i & 1 ? hi[0] : lo[0]; c[i][1] = i & 2 ? hi[1] : lo[1]; c[i][2] = i & 4 ? hi[2] : lo[2]; }
            for (int i = 0; i < 8; i++)
                for (int b = 1; b < 8; b <<= 1)
                    if (!(i & b)) DrawEdge(P, c[i], c[i | b], color);
        }
    }

    namespace {
        /* Stripes every s_FillStride pixels across the projected triangle. */
        void FillTri(const float v[9], int color) {
            const Proj& P = *s_Proj;
            float sx[3], sy[3];
            for (int k = 0; k < 3; k++) {
                float vv[3];
                P.View(v + k * 3, vv);
                if (-vv[2] < 0.1f) return;
                P.Screen(vv, sx[k], sy[k]);
                if (sx[k] < -1e4f || sx[k] > 1e4f || sy[k] < -1e4f || sy[k] > 1e4f) return;
            }
            float ymin = sy[0], ymax = sy[0];
            for (int k = 1; k < 3; k++) { if (sy[k] < ymin) ymin = sy[k]; if (sy[k] > ymax) ymax = sy[k]; }
            if (ymin < 0) ymin = 0;
            if (ymax > P.H - 1) ymax = P.H - 1;
            int st = s_FillStride;
            int y0 = (int(ymin) + st - 1) / st * st;
            for (int y = y0; y <= int(ymax); y += st) {
                float fy = float(y) + 0.5f, xl = 1e9f, xr = -1e9f;
                for (int k = 0; k < 3; k++) {
                    int j = (k + 1) % 3;
                    float a = sy[k], b = sy[j];
                    if ((fy < a) == (fy < b)) continue;
                    float x = sx[k] + (fy - a) / (b - a) * (sx[j] - sx[k]);
                    if (x < xl) xl = x;
                    if (x > xr) xr = x;
                }
                if (xr < xl) continue;
                overlay::WireBox(int(xl), y, int(xr) - int(xl) + 1, 2, color);
            }
        }
    }

    void SetFillRange(float r) { s_FillRange = r < 0 ? 0 : r > 20 ? 20 : r; }
    float FillRange() { return s_FillRange; }
    void SetFillStride(int px) { s_FillStride = px < 3 ? 3 : px > 16 ? 16 : px; }
    int FillStride() { return s_FillStride; }

    const char* KindName(int k) { return k >= 0 && k < KindCount ? Names[k] : "?"; }
    void SetEnabled(bool on) { s_Enabled = on; }
    bool Enabled() { return s_Enabled; }
    void SetKindMask(u32 mask) { s_Mask = mask; }
    u32 KindMask() { return s_Mask; }
    void SetRange(float r) { s_Range = r < 5 ? 5 : r > 200 ? 200 : r; }
    float Range() { return s_Range; }
    void SetThickness(int px) { s_Thick = px < 1 ? 1 : px > 4 ? 4 : px; }
    int Thickness() { return s_Thick; }
    const char* Map() { return s_Map; }
    void SetFloorHighlight(bool on) { s_FloorHighlight = on; }
    bool FloorHighlight() { return s_FloorHighlight; }
    const char* FloorText() { return s_FloorText[0] ? s_FloorText : "?"; }
    int Loaded() { return s_MapCount == -1 ? -1 : s_EdgeCount; }
    int Drawn() { return s_Drawn; }
    void SetMarkers(const float (*pts)[3], int n) {
        s_MarkerCount = n < MaxMarkers ? n : MaxMarkers;
        memcpy(s_Markers, pts, s_MarkerCount * sizeof(s_Markers[0]));
        s_MarkerFrame = s_DrawFrame;
    }

    void SetShowInactive(bool on) { s_ShowInactive = on; }
    bool ShowInactive() { return s_ShowInactive; }

    const char* StepText() {
        if (s_MapEnum < 0 || s_MapEnum >= s_EnumCount) return nullptr;
        const EnumInfo& e = s_Enums[s_MapEnum];
        u32 v = 0;
        if (!gamedata::Get(gamedata::Enum, e.hash, &v)) return "?";
        for (u32 k = 0; k < e.count; k++) if (e.values[k] == v) return e.names[k];
        return "?";
    }

    void ZoneCounts(int* on, int* off, int* unknown) {
        *on = *off = *unknown = 0;
        /* a box zone has two top triangles */
        for (int i = 0; i < s_FaceCount; i += 2) {
            int st = CondState(s_Faces[i].cond);
            (st == 1 ? *on : st == 0 ? *off : *unknown) += 1;
        }
    }

    void OnFrame() {
        u64 t0 = svcGetSystemTick();
        OnFrameInner();
        u64 dt = svcGetSystemTick() - t0;
        s_CostUs = u32(dt * 1000000 / 19200000);
    }

    u32 CostUs() { return s_CostUs; }

    namespace {
        /* Live void grid (voidmap::Live): a square per point at the height it was probed, green when the probe finds
           a cube within 6 sideways, yellow within 8, red with a cross when it finds nothing within 8. */
        void DrawLiveGrid(const Proj& P) {
            const auto& L = voidmap::Live();
            if (!L.ready) return;
            overlay::SetWireColor(41, 0xFF40FF40);
            overlay::SetWireColor(42, 0xFF00E0FF);
            overlay::SetWireColor(43, 0xFF2020FF);
            const float r = voidmap::LiveStep * 0.4f, y = L.origin[1];
            for (int i = 0; i < voidmap::LiveSide * voidmap::LiveSide; i++) {
                float s = L.sideways[i];
                int col = s < 0 || s >= abyss::VoidRadius ? 43 : s >= 6.0f ? 42 : 41;
                float cx = L.origin[0] + float(i % voidmap::LiveSide) * voidmap::LiveStep;
                float cz = L.origin[2] + float(i / voidmap::LiveSide) * voidmap::LiveStep;
                float c[4][3] = {{cx - r, y, cz - r}, {cx + r, y, cz - r}, {cx + r, y, cz + r}, {cx - r, y, cz + r}};
                for (int k = 0; k < 4; k++) DrawEdge(P, c[k], c[(k + 1) & 3], col);
                if (col == 43) { DrawEdge(P, c[0], c[2], col); DrawEdge(P, c[1], c[3], col); }
            }
        }

        /* Seven-segment text in screen pixels: digits and '/'. Segments a b c d e f g = bits 0..6. */
        constexpr u8 Segments[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

        void DrawChar(char ch, float x, float y, float w, float h, int color) {
            if (ch == '/') { overlay::WireLine(x + w, y, x, y + h, color); return; }
            if (ch < '0' || ch > '9') return;
            u8 s = Segments[ch - '0'];
            float m = y + h * 0.5f, b = y + h;
            if (s & 0x01) overlay::WireLine(x, y, x + w, y, color);
            if (s & 0x02) overlay::WireLine(x + w, y, x + w, m, color);
            if (s & 0x04) overlay::WireLine(x + w, m, x + w, b, color);
            if (s & 0x08) overlay::WireLine(x, b, x + w, b, color);
            if (s & 0x10) overlay::WireLine(x, m, x, b, color);
            if (s & 0x20) overlay::WireLine(x, y, x, m, color);
            if (s & 0x40) overlay::WireLine(x, m, x + w, m, color);
        }

        int Digits(char* out, s32 v) {
            char tmp[12];
            int n = 0;
            if (v < 0) v = 0;
            do { tmp[n++] = char('0' + v % 10); v /= 10; } while (v && n < 10);
            for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
            return n;
        }

        /* "hp/max" above each enemy in range, green above half, yellow above a quarter, red below. */
        void DrawEnemyHp(const Proj& P) {
            static enemyhp::Shown e[enemyhp::Max];
            int n = enemyhp::Current(e, enemyhp::Max);
            overlay::SetWireColor(41, 0xFF40FF40);
            overlay::SetWireColor(42, 0xFF00E0FF);
            overlay::SetWireColor(43, 0xFF2020FF);
            const float h = P.H * 0.022f, w = h * 0.5f, gap = h * 0.3f;
            for (int i = 0; i < n; i++) {
                float p[3] = {e[i].pos[0], e[i].pos[1] + 2.2f, e[i].pos[2]}, v[3];
                P.View(p, v);
                if (-v[2] < 0.5f) continue;
                float x, y;
                P.Screen(v, x, y);
                if (x < -100 || y < -100 || x > P.W + 100 || y > P.H + 100) continue;
                char text[24];
                int len = Digits(text, e[i].hp);
                if (e[i].max > 0) { text[len++] = '/'; len += Digits(text + len, e[i].max); }
                int col = e[i].max <= 0 || e[i].hp * 2 > e[i].max ? 41 : e[i].hp * 4 > e[i].max ? 42 : 43;
                float x0 = x - (len * (w + gap) - gap) * 0.5f, y0 = y - h;
                for (int k = 0; k < len; k++) DrawChar(text[k], x0 + k * (w + gap), y0, w, h, col);
            }
        }
    }

    void OnFrameInner() {
        s_DrawFrame++;
        const bool marks = s_MarkerCount > 0 && s_DrawFrame - s_MarkerFrame <= 2;
        const bool live = voidmap::LiveOn(), hp = enemyhp::Enabled(), plat = platform::Count() > 0, chu = bombchu::Count() > 0 || bombchu::Aim() != bombchu::AimOff;
        if (!s_Enabled && !live && !hp && !plat && !marks && !chu) {
            if (s_WasDrawing) { overlay::WireClear(); s_WasDrawing = false; }
            s_Drawn = 0;
            return;
        }
        s_WasDrawing = true;
        overlay::WireClear();
        s_Drawn = 0;
        if ((s_Frame++ % 30) == 0) {
            char m[64];
            if (gamedata::GetString(gamedata::StrMap, m, sizeof(m))) Copy(s_Map, m, sizeof(s_Map));
        }
        if (s_Map[0] && strncmp(s_Map, s_LoadedMap, sizeof(s_Map)) != 0) LoadMap();
        else if ((s_Frame % 15) == 0) UpdateConds();
        freecam::View v;
        if (!freecam::ReadView(&v)) return;
        Proj P;
        memcpy(P.m, v.m, sizeof(P.m));
        float h = v.fovy * 0.5f, h2 = h * h;
        float tanHalf = h * (1 + h2 / 3 + h2 * h2 * 2 / 15 + h2 * h2 * h2 * 17 / 315);
        P.sy = 1.0f / tanHalf;
        P.sx = P.sy / v.aspect;
        P.W = overlay::ScreenWidth() ? float(overlay::ScreenWidth()) : 2560.0f;
        P.H = overlay::ScreenHeight() ? float(overlay::ScreenHeight()) : 1440.0f;
        overlay::SetWireThickness(s_Thick);
        SetPalette();
        terrain::SetPalette();
        overlay::SetWireColor(terrain::ProbeGreen, 0xFF40FF40);
        overlay::SetWireColor(terrain::ProbeYellow, 0xFF00E0FF);
        overlay::SetWireColor(terrain::ProbeRed, 0xFF2020FF);
        overlay::SetWireColor(terrain::ProbeGrey, 0xFF808080);
        overlay::SetWireColor(InactiveColor, 0xFF707070);
        overlay::SetWireColor(PlatformColor, 0xFFFFFF00);
        overlay::SetWireColor(ChuColor, 0xFF0090FF);
        overlay::SetWireColor(AimColor, 0xFFFF40FF);
        if (live) DrawLiveGrid(P);
        if (hp) DrawEnemyHp(P);
        if (marks) {
            /* numbered like the list: k+1 short bars above spot k */
            for (int i = 0; i < s_MarkerCount; i++) {
                const float* m = s_Markers[i];
                float a[3] = {m[0] - 0.4f, m[1], m[2]}, b[3] = {m[0] + 0.4f, m[1], m[2]};
                float c[3] = {m[0], m[1], m[2] - 0.4f}, d[3] = {m[0], m[1], m[2] + 0.4f};
                float top[3] = {m[0], m[1] + 1.5f, m[2]};
                DrawEdge(P, a, b, terrain::ProbeGreen);
                DrawEdge(P, c, d, terrain::ProbeGreen);
                DrawEdge(P, m, top, terrain::ProbeGreen);
                for (int k = 0; k <= i && k < 9; k++) {
                    float y = m[1] + 1.6f + k * 0.15f;
                    float l[3] = {m[0] - 0.15f, y, m[2]}, r[3] = {m[0] + 0.15f, y, m[2]};
                    DrawEdge(P, l, r, terrain::ProbeGreen);
                }
            }
        }
        if (chu) {
            /* aim line in magenta, a short post every second, a red cross where the fuse runs out */
            const float (*ap)[3];
            int end;
            int an = bombchu::AimPath(&ap, &end);
            for (int k = 1; k < an; k++) DrawEdge(P, ap[k - 1], ap[k], AimColor);
            for (int k = 30; k < an; k += 30) {
                float top[3] = {ap[k][0], ap[k][1] + 0.35f, ap[k][2]};
                DrawEdge(P, ap[k], top, AimColor);
            }
            if (an > 0 && end != bombchu::EndNone) {
                const float* e = ap[an - 1];
                const int ec = end == bombchu::EndFuse ? terrain::ProbeRed : terrain::ProbeYellow;
                constexpr float r = 0.6f;
                float a[3] = {e[0] - r, e[1] - r, e[2]}, b[3] = {e[0] + r, e[1] + r, e[2]};
                float c[3] = {e[0], e[1] - r, e[2] - r}, d[3] = {e[0], e[1] + r, e[2] + r};
                float f[3] = {e[0] - r, e[1], e[2] + r}, g[3] = {e[0] + r, e[1], e[2] - r};
                DrawEdge(P, a, b, ec);
                DrawEdge(P, c, d, ec);
                DrawEdge(P, f, g, ec);
            }
            /* recorded real chus in orange, a post at the start, a cross where it ended (red) or is now */
            for (int i = 0; i < bombchu::Count(); i++) {
                const bombchu::Trail* t = bombchu::Get(i);
                if (!t || t->n < 1) continue;
                const int col = ChuColor;
                for (int k = 1; k < t->n; k++) DrawEdge(P, t->pts[k - 1], t->pts[k], col);
                const float* s = t->pts[0];
                float top[3] = {s[0], s[1] + 1.0f, s[2]};
                DrawEdge(P, s, top, col);
                const float* e = t->pts[t->n - 1];
                const int ec = t->live ? col : terrain::ProbeRed;
                const float r = t->live ? 0.25f : 0.6f;
                float a[3] = {e[0] - r, e[1] - r, e[2]}, b[3] = {e[0] + r, e[1] + r, e[2]};
                float c[3] = {e[0], e[1] - r, e[2] - r}, d[3] = {e[0], e[1] + r, e[2] + r};
                float f[3] = {e[0] - r, e[1], e[2] + r}, g[3] = {e[0] + r, e[1], e[2] - r};
                DrawEdge(P, a, b, ec);
                DrawEdge(P, c, d, ec);
                DrawEdge(P, f, g, ec);
            }
        }
        if (plat) {
            platform::Box b[platform::Max];
            int n = platform::Boxes(b, platform::Max);
            for (int i = 0; i < n; i++) {
                float h = b[i].size * 0.5f;
                float lo[3] = {b[i].pos[0] - h, b[i].pos[1], b[i].pos[2] - h}, hi[3] = {b[i].pos[0] + h, b[i].pos[1] + b[i].thick, b[i].pos[2] + h};
                DrawBox(P, lo, hi, PlatformColor);
            }
        }
        if (!s_Enabled) return;
        float center[3];
        auto li = game::ReadLink();
        if (!freecam::Eye(center)) {
            if (!li.valid) return;
            memcpy(center, li.pos, sizeof(center));
        }
        s_Proj = &P;
        terrain::Update(s_Map, center);
        float fillRange = s_FillRange > 0 ? s_FillRange : terrain::ProbeView() || terrain::GripView() ? 20.0f : 0.0f;
        if (fillRange > 0) terrain::Fill(center, fillRange, FillTri);
        s_Drawn += terrain::Draw(center, [](const float a[3], const float b[3], int color) { DrawEdge(*s_Proj, a, b, color); });
        if (li.valid && (s_FloorFrame++ % 6) == 0) {
            s_Floor = terrain::Under(li.pos);
            terrain::Describe(s_Floor, s_FloorText, sizeof(s_FloorText));
        }
        if (s_FloorHighlight && s_Floor.valid) {
            const float* t = s_Floor.tri;
            for (int k = 0; k < 3; k++) DrawEdge(P, t + k * 3, t + ((k + 1) % 3) * 3, terrain::PaletteBase + terrain::PaletteSize - 1);
        }
        /* Void-out ring: radius 8 around the remembered ground point. */
        {
            abyss::Anchor an;
            if (abyss::GetAnchor(&an) && an.valid) {
                int col = an.sideways >= abyss::VoidRadius ? 43 : an.sideways >= abyss::VoidRadius * 0.75f ? 42 : 41;
                overlay::SetWireColor(41, 0xFF40FF40);
                overlay::SetWireColor(42, 0xFF00E0FF);
                overlay::SetWireColor(43, 0xFF2020FF);
                constexpr int N = 32;
                /* 3D wall: rings every 2 units from the point up past Link, posts every 4th segment. */
                float top = an.point[1] + 4;
                if (li.valid && li.pos[1] + 4 > top) top = li.pos[1] + 4;
                int levels = int((top - an.point[1]) / 2.0f) + 1;
                if (levels > 30) levels = 30;
                float cs[N + 1], sn[N + 1];
                for (int i = 0; i <= N; i++) {
                    float x = 6.2831853f * i / N;
                    if (x > 3.14159265f) x -= 6.2831853f;
                    float x2 = x * x;
                    sn[i] = x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
                    cs[i] = 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30 * (1 - x2 / 56 * (1 - x2 / 90))));
                }
                const float R = abyss::VoidRadius;
                for (int lv = 0; lv < levels; lv++) {
                    float hy = an.point[1] + lv * 2.0f;
                    for (int i = 0; i < N; i++) {
                        float p0[3] = {an.point[0] + cs[i] * R, hy, an.point[2] + sn[i] * R};
                        float p1[3] = {an.point[0] + cs[i + 1] * R, hy, an.point[2] + sn[i + 1] * R};
                        DrawEdge(P, p0, p1, col);
                    }
                }
                for (int i = 0; i < N; i += 4) {
                    float p0[3] = {an.point[0] + cs[i] * R, an.point[1], an.point[2] + sn[i] * R};
                    float p1[3] = {an.point[0] + cs[i] * R, an.point[1] + (levels - 1) * 2.0f, an.point[2] + sn[i] * R};
                    DrawEdge(P, p0, p1, col);
                }
                /* Trail of remembered ground points: where the game found mapped ground. */
                float trail[abyss::TrailMax][3];
                int nt = abyss::Trail(trail, abyss::TrailMax);
                overlay::SetWireColor(44, 0xFFFFC040);
                for (int k = 1; k < nt; k++) {
                    const float* t = trail[k];
                    float a1[3] = {t[0] - 0.25f, t[1], t[2]}, b1[3] = {t[0] + 0.25f, t[1], t[2]};
                    float a2[3] = {t[0], t[1], t[2] - 0.25f}, b2[3] = {t[0], t[1], t[2] + 0.25f};
                    DrawEdge(P, a1, b1, 44);
                    DrawEdge(P, a2, b2, 44);
                }
                if (abyss::FramesFrozen() <= 1) col = 41;
                float up[3] = {an.point[0], an.point[1] + 2.0f, an.point[2]};
                DrawEdge(P, an.point, up, col);
                float xa[3] = {an.point[0] - 0.5f, an.point[1], an.point[2]}, xb[3] = {an.point[0] + 0.5f, an.point[1], an.point[2]};
                float za[3] = {an.point[0], an.point[1], an.point[2] - 0.5f}, zb[3] = {an.point[0], an.point[1], an.point[2] + 0.5f};
                DrawEdge(P, xa, xb, col);
                DrawEdge(P, za, zb, col);
            }
        }
        /* Tops of void zones that are on now: a red grid (yellow when it depends on something the file can't tell,
           e.g. Link and Zelda standing in a trigger). */
        if (s_Mask & (1u << Void)) {
            int budget = 600;
            for (int i = 0; i < s_FaceCount && budget > 0; i++) {
                const Face& f = s_Faces[i];
                int st = CondState(f.cond);
                if (st == 0) continue;
                budget -= GridTri(P, f.v, 2.0f, center, s_Range < 40 ? s_Range : 40, st == 1 ? f.kind * 2 : terrain::ProbeYellow, budget);
            }
        }
        if (s_EdgeCount <= 0) return;
        float r2 = s_Range * s_Range, half2 = r2 * 0.25f;
        for (int i = 0; i < s_EdgeCount; i++) {
            const Edge& e = s_Edges[i];
            if (!(s_Mask & (1u << e.kind))) continue;
            int st = CondState(e.cond);
            if (st == 0 && !s_ShowInactive) continue;
            float d2 = 1e30f;
            for (int k = 0; k < 3; k++) {
                const float* p = k == 0 ? e.a : k == 1 ? e.b : nullptr;
                float q[3];
                if (!p) { for (int j = 0; j < 3; j++) q[j] = (e.a[j] + e.b[j]) * 0.5f; p = q; }
                float dx = p[0] - center[0], dy = p[1] - center[1], dz = p[2] - center[2];
                float d = dx * dx + dy * dy + dz * dz;
                if (d < d2) d2 = d;
            }
            if (d2 > r2) continue;
            DrawEdge(P, e.a, e.b, st == 0 ? InactiveColor : st == 2 ? terrain::ProbeYellow : e.kind * 2 + (d2 > half2 ? 1 : 0));
        }
    }

}
