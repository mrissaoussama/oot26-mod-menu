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

        struct MapEntry { char name[48]; u32 offset; u32 count; };
        struct Edge { float a[3]; float b[3]; u8 kind; u8 pad[3]; };
        static_assert(sizeof(MapEntry) == 56 && sizeof(Edge) == 28);

        MapEntry s_Index[MaxMaps];
        int s_MapCount = -2; /* -2 not read, -1 missing */
        Edge s_Edges[MaxEdges];
        int s_EdgeCount = -1;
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

        bool ReadIndex() {
            if (s_MapCount != -2) return s_MapCount > 0;
            struct { char magic[4]; u32 version, maps; } h{};
            if (sdfs::ReadAt(Path, 0, &h, sizeof(h)) != sizeof(h) || memcmp(h.magic, "OTGM", 4) != 0 || h.version != 1) {
                s_MapCount = -1;
                Line l; l << "[oottools] collview: " << Path << " missing or invalid";
                return false;
            }
            int n = h.maps < u32(MaxMaps) ? int(h.maps) : MaxMaps;
            if (sdfs::ReadAt(Path, sizeof(h), s_Index, u64(n) * sizeof(MapEntry)) != s64(n * sizeof(MapEntry))) { s_MapCount = -1; return false; }
            s_MapCount = n;
            return true;
        }

        void LoadMap() {
            Copy(s_LoadedMap, s_Map, sizeof(s_LoadedMap));
            s_EdgeCount = 0;
            if (!ReadIndex()) { s_EdgeCount = -1; return; }
            for (int i = 0; i < s_MapCount; i++) {
                if (strncmp(s_Index[i].name, s_Map, sizeof(s_Index[i].name)) != 0) continue;
                u32 n = s_Index[i].count < u32(MaxEdges) ? s_Index[i].count : u32(MaxEdges);
                s64 got = sdfs::ReadAt(Path, s_Index[i].offset, s_Edges, u64(n) * sizeof(Edge));
                s_EdgeCount = got > 0 ? int(got / sizeof(Edge)) : 0;
                break;
            }
            Line l; l << "[oottools] collview: map " << s_Map << " edges "; l.Dec(s_EdgeCount);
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
        const bool live = voidmap::LiveOn(), hp = enemyhp::Enabled();
        if (!s_Enabled && !live && !hp) {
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
        if (live) DrawLiveGrid(P);
        if (hp) DrawEnemyHp(P);
        if (!s_Enabled) return;
        float center[3];
        auto li = game::ReadLink();
        if (!freecam::Eye(center)) {
            if (!li.valid) return;
            memcpy(center, li.pos, sizeof(center));
        }
        s_Proj = &P;
        terrain::Update(s_Map, center);
        float fillRange = s_FillRange > 0 ? s_FillRange : terrain::ProbeView() ? 20.0f : 0.0f;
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
        if (s_EdgeCount <= 0) return;
        float r2 = s_Range * s_Range, half2 = r2 * 0.25f;
        for (int i = 0; i < s_EdgeCount; i++) {
            const Edge& e = s_Edges[i];
            if (!(s_Mask & (1u << e.kind))) continue;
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
            DrawEdge(P, e.a, e.b, e.kind * 2 + (d2 > half2 ? 1 : 0));
        }
    }

}
