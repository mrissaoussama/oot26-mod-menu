#include "overlay.hpp"
#include "font.hpp"
#include "log.hpp"
#include <atomic>
#include <cstring>

namespace oot::overlay {

    namespace {

        /* NVN types are opaque here; sizes are generous so NVN2 structures fit. */
        struct alignas(16) Opaque { u8 data[2048]; };
        struct CopyRegion { s32 x, y, z, w, h, d; };
        using BufferAddress = u64;
        using CommandHandle = u64;

        void* (*s_GetProc)(void*, const char*);
        void* s_Device;

        /* NVN procs we call. */
        void (*PoolBuilderSetDefaults)(void*);
        void (*PoolBuilderSetDevice)(void*, void*);
        void (*PoolBuilderSetStorage)(void*, void*, u64);
        void (*PoolBuilderSetFlags)(void*, s32);
        u8 (*PoolInitialize)(void*, const void*);
        BufferAddress (*PoolGetBufferAddress)(const void*);
        u8 (*CmdInitialize)(void*, void*);
        void (*CmdAddCommandMemory)(void*, const void*, s64, u64);
        void (*CmdAddControlMemory)(void*, void*, u64);
        void (*CmdBeginRecording)(void*);
        CommandHandle (*CmdEndRecording)(void*);
        void (*CmdCopyBufferToTexture)(void*, BufferAddress, const void*, const void*, const CopyRegion*, s32);
        void (*QueueSubmitCommands)(void*, s32, const CommandHandle*);
        s32 (*TextureGetFormat)(const void*);
        s32 (*TextureGetWidth)(const void*);
        s32 (*TextureGetHeight)(const void*);
        u64 (*CmdGetCommandMemoryFree)(const void*);
        u64 (*CmdGetControlMemoryFree)(const void*);
        using SetTexturesFn = void (*)(void*, s32, void* const*);
        SetTexturesFn s_RealSetTextures;

        constexpr s32 PoolCpuUncached = 0x2, PoolGpuCached = 0x20;
        constexpr int MaxTextures = 8;
        constexpr int MaxScale = 2;
        constexpr int MaxBpp = 4; /* RGBA8 window textures only */
        constexpr int PixW = Cols * font::Width;
        constexpr int PixH = Rows * font::Height;
        constexpr u64 PixelBytes = ((u64(PixW) * MaxScale * PixH * MaxScale * MaxBpp) + 0xFFF) & ~0xFFFull;
        constexpr u64 CmdBytes = 0x40000;
        constexpr u64 CtrlBytes = 0x10000;

        alignas(0x1000) u8 s_PixelMem[PixelBytes];
        alignas(0x1000) u8 s_CmdMem[CmdBytes];
        alignas(0x1000) u8 s_CtrlMem[CtrlBytes];
        Opaque s_PixelPoolBuilder, s_PixelPool, s_CmdPoolBuilder, s_CmdPool, s_Cmd;

        /* Wire lines: one solid block per palette color, copied in runs by a command buffer recorded
           every present into one of three command memory slices. */
        constexpr int MaxThick = 4;
        constexpr int SolidPx = 2560 * MaxThick;
        constexpr u64 SolidBytes = u64(SolidPx) * MaxBpp;
        constexpr u64 SolidPoolBytes = (SolidBytes * WireColors + 0xFFF) & ~0xFFFull;
        constexpr int DynSlices = 3;
        constexpr u64 DynCmdBytes = 0x140000;
        constexpr u64 DynCtrlBytes = 0x10000;
        constexpr int MaxWire = 6000;
        alignas(0x1000) u8 s_SolidMem[SolidPoolBytes];
        alignas(0x1000) u8 s_DynCmdMem[DynCmdBytes * DynSlices];
        alignas(0x1000) u8 s_DynCtrlMem[DynCtrlBytes * DynSlices];
        Opaque s_SolidPoolBuilder, s_SolidPool, s_DynPoolBuilder, s_DynPool, s_DynCmd;
        struct WireRect { s16 x, y, w, h; u8 color; };
        WireRect s_Wire[MaxWire];
        int s_WireCount;
        int s_WireDrawn;
        int s_Thick = 2;
        u32 s_Palette[WireColors];
        bool s_PaletteDirty = true;
        u32 s_DynFrame;
        bool s_DynLogged;

        void* s_Textures[MaxTextures];
        std::atomic<int> s_TextureCount{0};
        std::atomic<u32> s_TexturesGeneration{0};
        u32 s_RecordedGeneration = ~0u;
        CommandHandle s_Handles[MaxTextures];
        CommandHandle s_HudHandles[MaxTextures][Rows + 1];
        u32 s_HudValid;      /* bit n: copies for n rows are recorded */
        int s_HudCorner;     /* corner the recorded copies use */
        std::atomic<int> s_HudRowsWanted{2};
        std::atomic<int> s_HudCornerWanted{0};
        int s_Recordings;
        constexpr int MaxRecordings = 1200; /* command memory guard */

        struct Prim { u8 kind; s16 x, y, w, h; u32 color; };
        constexpr int MaxPrims = 256;
        Prim s_Prims[MaxPrims];
        int s_PrimCount;

        std::atomic<u32> s_State{0};
        u32 s_FailStep;
        u32 s_Format, s_Width, s_Height, s_Scale = 1, s_Bpp = 4;
        bool s_Bgr;
        u32 s_Presents;

        /* Canvas. */
        char s_Chars[Rows][Cols];
        u32 s_Colors[Rows][Cols];
        u32 s_RowBg[Rows];
        std::atomic<bool> s_Visible{false};
        std::atomic<bool> s_Hud{false};
        std::atomic<bool> s_Dirty{true};
        bool s_LastFull;

        constexpr u32 Background = 0xE0181410;

        template<typename T>
        bool Load(T& fn, const char* name) {
            fn = reinterpret_cast<T>(s_GetProc(s_Device, name));
            return fn != nullptr;
        }

        bool Fail(u32 step) {
            s_FailStep = step;
            s_State.store(2);
            Line l; l << "[oottools] overlay init failed at step "; l.Dec(step);
            return false;
        }

        bool LoadProcs() {
            return Load(PoolBuilderSetDefaults, "nvnMemoryPoolBuilderSetDefaults") &&
                   Load(PoolBuilderSetDevice, "nvnMemoryPoolBuilderSetDevice") &&
                   Load(PoolBuilderSetStorage, "nvnMemoryPoolBuilderSetStorage") &&
                   Load(PoolBuilderSetFlags, "nvnMemoryPoolBuilderSetFlags") &&
                   Load(PoolInitialize, "nvnMemoryPoolInitialize") &&
                   Load(PoolGetBufferAddress, "nvnMemoryPoolGetBufferAddress") &&
                   Load(CmdInitialize, "nvnCommandBufferInitialize") &&
                   Load(CmdAddCommandMemory, "nvnCommandBufferAddCommandMemory") &&
                   Load(CmdAddControlMemory, "nvnCommandBufferAddControlMemory") &&
                   Load(CmdBeginRecording, "nvnCommandBufferBeginRecording") &&
                   Load(CmdEndRecording, "nvnCommandBufferEndRecording") &&
                   Load(CmdCopyBufferToTexture, "nvnCommandBufferCopyBufferToTexture") &&
                   Load(QueueSubmitCommands, "nvnQueueSubmitCommands") &&
                   Load(TextureGetFormat, "nvnTextureGetFormat") &&
                   Load(TextureGetWidth, "nvnTextureGetWidth") &&
                   Load(TextureGetHeight, "nvnTextureGetHeight");
        }

        void LoadOptionalProcs() {
            Load(CmdGetCommandMemoryFree, "nvnCommandBufferGetCommandMemoryFree");
            Load(CmdGetControlMemoryFree, "nvnCommandBufferGetControlMemoryFree");
        }

        bool InitPool(Opaque& builder, Opaque& pool, void* storage, u64 size) {
            PoolBuilderSetDefaults(&builder);
            PoolBuilderSetDevice(&builder, s_Device);
            PoolBuilderSetStorage(&builder, storage, size);
            PoolBuilderSetFlags(&builder, PoolCpuUncached | PoolGpuCached);
            return PoolInitialize(&pool, &builder);
        }

        /* Bytes per pixel and channel order for the window texture format. Values are logged on init. */
        void DescribeFormat(u32 format) {
            s_Bpp = 4;
            s_Bgr = false;
            switch (format) {
                case 0x2E: case 0x2F: case 0x30: case 0x31: s_Bpp = 8; break; /* RGBA16 variants */
                default: break;
            }
        }

        bool Init() {
            if (!s_GetProc || !s_Device) return Fail(1);
            if (!LoadProcs()) return Fail(2);
            if (s_TextureCount.load() == 0) return Fail(3);
            void* tex = s_Textures[0];
            s_Format = TextureGetFormat(tex);
            s_Width = TextureGetWidth(tex);
            s_Height = TextureGetHeight(tex);
            s_Scale = s_Width >= 2560 ? 2 : 1;
            DescribeFormat(s_Format);
            if (s_Bpp > u32(MaxBpp)) return Fail(10);
            {
                Line l; l << "[oottools] overlay window textures="; l.Dec(s_TextureCount.load()) << " format="; l.Hex(s_Format);
                l << " size="; l.Dec(s_Width) << "x"; l.Dec(s_Height) << " scale="; l.Dec(s_Scale);
            }
            if (!InitPool(s_PixelPoolBuilder, s_PixelPool, s_PixelMem, PixelBytes)) return Fail(4);
            if (!InitPool(s_CmdPoolBuilder, s_CmdPool, s_CmdMem, CmdBytes)) return Fail(5);
            if (!CmdInitialize(&s_Cmd, s_Device)) return Fail(6);
            CmdAddCommandMemory(&s_Cmd, &s_CmdPool, 0, CmdBytes);
            CmdAddControlMemory(&s_Cmd, s_CtrlMem, CtrlBytes);
            LoadOptionalProcs();
            if (!InitPool(s_SolidPoolBuilder, s_SolidPool, s_SolidMem, SolidPoolBytes)) return Fail(7);
            if (!InitPool(s_DynPoolBuilder, s_DynPool, s_DynCmdMem, DynCmdBytes * DynSlices)) return Fail(8);
            if (!CmdInitialize(&s_DynCmd, s_Device)) return Fail(9);
            s_State.store(1);
            Line l; l << "[oottools] overlay ready";
            return true;
        }

        void CopyRect(int rows, int cols, int corner, int& x, int& y, int& w, int& h) {
            w = cols * font::Width * s_Scale;
            h = rows * font::Height * s_Scale;
            int m = 24 * s_Scale;
            x = (corner & 1) ? int(s_Width) - w - m : m;
            y = (corner & 2) ? int(s_Height) - h - m : m;
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            if (x + w > int(s_Width)) w = s_Width - x;
            if (y + h > int(s_Height)) h = s_Height - y;
        }

        CommandHandle RecordCopy(void* texture, int x, int y, int w, int h) {
            CopyRegion r{x, y, 0, w, h, 1};
            CmdBeginRecording(&s_Cmd);
            CmdCopyBufferToTexture(&s_Cmd, PoolGetBufferAddress(&s_PixelPool), texture, nullptr, &r, 0);
            s_Recordings++;
            return CmdEndRecording(&s_Cmd);
        }

        void Record() {
            int n = s_TextureCount.load();
            int x, y, w, h;
            CopyRect(Rows, Cols, 0, x, y, w, h);
            for (int i = 0; i < n; i++) s_Handles[i] = RecordCopy(s_Textures[i], x, y, w, h);
            s_HudValid = 0;
            s_RecordedGeneration = s_TexturesGeneration.load();
            Line l; l << "[oottools] overlay recorded copies for "; l.Dec(n) << " textures";
        }

        bool EnsureHud(int rows, int corner) {
            if (corner != s_HudCorner) { s_HudValid = 0; s_HudCorner = corner; }
            if (s_HudValid & (1u << rows)) return true;
            if (s_Recordings + MaxTextures > MaxRecordings) return false;
            int x, y, w, h;
            CopyRect(rows, HudCols, corner, x, y, w, h);
            for (int i = 0; i < s_TextureCount.load(); i++) s_HudHandles[i][rows] = RecordCopy(s_Textures[i], x, y, w, h);
            s_HudValid |= 1u << rows;
            return true;
        }

        u32 Swizzle(u32 c) {
            if (!s_Bgr) return c;
            return (c & 0xFF00FF00) | ((c >> 16) & 0xFF) | ((c & 0xFF) << 16);
        }

        void PutPixel(u8* row, int x, u32 rgba) {
            if (s_Bpp == 4) {
                reinterpret_cast<u32*>(row)[x] = Swizzle(rgba);
            } else {
                /* RGBA16 unorm: expand each 8-bit channel. */
                u16* p = reinterpret_cast<u16*>(row) + x * 4;
                for (int c = 0; c < 4; c++) { u16 v = (rgba >> (c * 8)) & 0xFF; p[c] = static_cast<u16>(v * 257); }
            }
        }

        void Render(int rows, int cols) {
            int s = s_Scale;
            int width = cols * font::Width * s;
            u64 pitch = u64(width) * s_Bpp;
            u8* base = s_PixelMem;
            for (int r = 0; r < rows; r++) {
                for (int gy = 0; gy < font::Height; gy++) {
                    for (int sy = 0; sy < s; sy++) {
                        u8* row = base + (u64(r * font::Height + gy) * s + sy) * pitch;
                        for (int c = 0; c < cols; c++) {
                            char ch = s_Chars[r][c];
                            u8 bits = (ch >= font::First && ch <= font::Last) ? font::Glyphs[ch - font::First][gy] : 0;
                            u32 fg = s_Colors[r][c];
                            u32 bg = s_RowBg[r];
                            for (int gx = 0; gx < font::Width; gx++) {
                                u32 col = (bits >> (7 - gx)) & 1 ? fg : bg;
                                for (int sx = 0; sx < s; sx++) PutPixel(row, (c * font::Width + gx) * s + sx, col);
                            }
                        }
                    }
                }
            }
        }

        void Plot(int x, int y, u32 color, int maxRows, int cols) {
            int s = s_Scale;
            int pw = cols * font::Width;
            if (x < 0 || y < 0 || x >= pw || y >= maxRows * font::Height) return;
            u64 pitch = u64(pw * s) * s_Bpp;
            for (int sy = 0; sy < s; sy++) {
                u8* row = s_PixelMem + (u64(y) * s + sy) * pitch;
                for (int sx = 0; sx < s; sx++) PutPixel(row, x * s + sx, color);
            }
        }

        void RenderPrims(int rows, int cols) {
            for (int i = 0; i < s_PrimCount; i++) {
                const Prim& p = s_Prims[i];
                switch (p.kind) {
                    case 0:
                        for (int y = p.y; y < p.y + p.h; y++) for (int x = p.x; x < p.x + p.w; x++) Plot(x, y, p.color, rows, cols);
                        break;
                    case 1:
                        for (int x = p.x; x < p.x + p.w; x++) { Plot(x, p.y, p.color, rows, cols); Plot(x, p.y + p.h - 1, p.color, rows, cols); }
                        for (int y = p.y; y < p.y + p.h; y++) { Plot(p.x, y, p.color, rows, cols); Plot(p.x + p.w - 1, y, p.color, rows, cols); }
                        break;
                    default: {
                        int r = p.w;
                        for (int y = -r; y <= r; y++)
                            for (int x = -r; x <= r; x++) {
                                int d = x * x + y * y;
                                bool in = p.kind == 3 ? d <= r * r : (d <= r * r && d >= (r - 1) * (r - 1));
                                if (in) Plot(p.x + x, p.y + y, p.color, rows, cols);
                            }
                    }
                }
            }
        }

        void FillSolids() {
            for (int c = 0; c < WireColors; c++) {
                u8* base = s_SolidMem + u64(c) * SolidBytes;
                for (int i = 0; i < SolidPx; i++) PutPixel(base, i, s_Palette[c]);
            }
            s_PaletteDirty = false;
        }

        void SubmitWire(void* queue, void* texture) {
            if (s_PaletteDirty) FillSolids();
            u32 slice = s_DynFrame++ % DynSlices;
            CmdAddCommandMemory(&s_DynCmd, &s_DynPool, slice * DynCmdBytes, DynCmdBytes);
            CmdAddControlMemory(&s_DynCmd, s_DynCtrlMem + slice * DynCtrlBytes, DynCtrlBytes);
            CmdBeginRecording(&s_DynCmd);
            BufferAddress solid = PoolGetBufferAddress(&s_SolidPool);
            int n = 0;
            for (; n < s_WireCount; n++) {
                if ((n & 31) == 0 && CmdGetCommandMemoryFree && CmdGetControlMemoryFree &&
                    (CmdGetCommandMemoryFree(&s_DynCmd) < 0x2000 || CmdGetControlMemoryFree(&s_DynCmd) < 0x400)) break;
                const WireRect& r = s_Wire[n];
                CopyRegion region{r.x, r.y, 0, r.w, r.h, 1};
                CmdCopyBufferToTexture(&s_DynCmd, solid + u64(r.color) * SolidBytes, texture, nullptr, &region, 0);
            }
            if (!s_DynLogged && n > 16 && CmdGetCommandMemoryFree && CmdGetControlMemoryFree) {
                s_DynLogged = true;
                Line l; l << "[oottools] wire: "; l.Dec(n) << " rects, command memory left "; l.Hex(CmdGetCommandMemoryFree(&s_DynCmd));
                l << " control left "; l.Hex(CmdGetControlMemoryFree(&s_DynCmd));
            }
            s_WireDrawn = n;
            CommandHandle h = CmdEndRecording(&s_DynCmd);
            QueueSubmitCommands(queue, 1, &h);
        }

        void SetTexturesHook(void* builder, s32 count, void* const* textures) {
            int n = count < MaxTextures ? count : MaxTextures;
            for (int i = 0; i < n; i++) s_Textures[i] = textures[i];
            s_TextureCount.store(n);
            s_TexturesGeneration.fetch_add(1);
            { Line l; l << "[oottools] window textures set: "; l.Dec(count); }
            s_RealSetTextures(builder, count, textures);
        }

        bool StrEq(const char* a, const char* b) {
            while (*a && *a == *b) { a++; b++; }
            return *a == *b;
        }

    }

    void SetGetProcAddress(void* (*fn)(void*, const char*)) { s_GetProc = fn; }

    void NoteDevice(void* device) { if (device && !s_Device) s_Device = device; }

    void* InterceptProc(const char* name, void* real) {
        if (StrEq(name, "nvnWindowBuilderSetTextures")) {
            s_RealSetTextures = reinterpret_cast<SetTexturesFn>(real);
            return reinterpret_cast<void*>(SetTexturesHook);
        }
        return real;
    }

    void BeforePresent(void* queue, void* window, int index) {
        s_Presents++;
        bool full = s_Visible.load();
        bool wire = s_WireCount > 0;
        if (!full && !s_Hud.load() && !wire) { s_WireDrawn = 0; return; }
        u32 st = s_State.load();
        if (st == 2) return;
        if (st == 0 && !Init()) return;
        if (s_RecordedGeneration != s_TexturesGeneration.load()) Record();
        if (index < 0 || index >= s_TextureCount.load()) return;
        if (wire) SubmitWire(queue, s_Textures[index]);
        else s_WireDrawn = 0;
        if (!full && !s_Hud.load()) return;
        int rows = full ? Rows : s_HudRowsWanted.load();
        if (!full && !EnsureHud(rows, s_HudCornerWanted.load())) return;
        if (s_Dirty.exchange(false) || full != s_LastFull) { int cols = full ? Cols : HudCols; Render(rows, cols); RenderPrims(rows, cols); s_LastFull = full; }
        QueueSubmitCommands(queue, 1, full ? &s_Handles[index] : &s_HudHandles[index][rows]);
    }

    void Show(bool visible) {
        s_Visible.store(visible);
        s_Dirty.store(true);
    }

    bool Visible() { return s_Visible.load(); }

    void ShowHud(bool visible) {
        s_Hud.store(visible);
        s_Dirty.store(true);
    }

    bool HudVisible() { return s_Hud.load(); }

    void SetHudRows(int rows) {
        if (rows < 1) rows = 1;
        if (rows > Rows) rows = Rows;
        s_HudRowsWanted.store(rows);
    }

    void SetHudCorner(int corner) { s_HudCornerWanted.store(corner & 3); }

    namespace {
        void AddPrim(u8 kind, int x, int y, int w, int h, u32 color) {
            if (s_PrimCount >= MaxPrims) return;
            s_Prims[s_PrimCount++] = Prim{kind, s16(x), s16(y), s16(w), s16(h), color};
            s_Dirty.store(true);
        }
    }

    void FillRect(int x, int y, int w, int h, u32 color) { AddPrim(0, x, y, w, h, color); }
    void Frame(int x, int y, int w, int h, u32 color) { AddPrim(1, x, y, w, h, color); }
    void Circle(int cx, int cy, int r, u32 color, bool fill) { AddPrim(fill ? 3 : 2, cx, cy, r, 0, color); }

    void Clear() {
        s_PrimCount = 0;
        memset(s_Chars, ' ', sizeof(s_Chars));
        for (int r = 0; r < Rows; r++) {
            s_RowBg[r] = Background;
            for (int c = 0; c < Cols; c++) s_Colors[r][c] = 0xFFFFFFFF;
        }
        s_Dirty.store(true);
    }

    void Put(int col, int row, const char* text, u32 color) {
        if (row < 0 || row >= Rows) return;
        for (int c = col; *text && c < Cols; c++, text++) {
            if (c < 0) continue;
            s_Chars[row][c] = *text;
            s_Colors[row][c] = color;
        }
        s_Dirty.store(true);
    }

    void Highlight(int row, u32 color) {
        if (row < 0 || row >= Rows) return;
        s_RowBg[row] = color;
        s_Dirty.store(true);
    }

    void SetWireColor(int index, u32 rgba) {
        if (index < 0 || index >= WireColors || s_Palette[index] == rgba) return;
        s_Palette[index] = rgba;
        s_PaletteDirty = true;
    }

    void WireClear() { s_WireCount = 0; }

    int ScreenWidth() { return int(s_Width); }
    int ScreenHeight() { return int(s_Height); }
    int WireRects() { return s_WireDrawn; }
    void SetWireThickness(int px) { s_Thick = px < 1 ? 1 : px > MaxThick ? MaxThick : px; }

    void WireBox(int x, int y, int w, int h, int color) {
        int W = s_Width ? int(s_Width) : 2560, H = s_Height ? int(s_Height) : 1440;
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > W) w = W - x;
        if (y + h > H) h = H - y;
        if (w <= 0 || h <= 0 || s_WireCount >= MaxWire) return;
        if (u64(w) * h > u64(SolidPx)) return;
        s_Wire[s_WireCount++] = WireRect{s16(x), s16(y), s16(w), s16(h), u8(color)};
    }

    void WireLine(float x0, float y0, float x1, float y1, int color) {
        float W = s_Width ? float(s_Width) : 2560.0f, H = s_Height ? float(s_Height) : 1440.0f;
        /* Liang-Barsky clip to the screen. */
        float t0 = 0, t1 = 1, dx = x1 - x0, dy = y1 - y0;
        float p[4] = {-dx, dx, -dy, dy}, q[4] = {x0, W - 1 - x0, y0, H - 1 - y0};
        for (int i = 0; i < 4; i++) {
            if (p[i] == 0) { if (q[i] < 0) return; continue; }
            float t = q[i] / p[i];
            if (p[i] < 0) { if (t > t1) return; if (t > t0) t0 = t; }
            else { if (t < t0) return; if (t < t1) t1 = t; }
        }
        float ax = x0 + t0 * dx, ay = y0 + t0 * dy, bx = x0 + t1 * dx, by = y0 + t1 * dy;
        /* Bresenham on a grid of thickness-sized cells; cells on one row (or column) become one copy. */
        int T = s_Thick;
        int gx0 = int(ax) / T, gy0 = int(ay) / T, gx1 = int(bx) / T, gy1 = int(by) / T;
        int adx = gx1 > gx0 ? gx1 - gx0 : gx0 - gx1, ady = gy1 > gy0 ? gy1 - gy0 : gy0 - gy1;
        int sx = gx0 < gx1 ? 1 : -1, sy = gy0 < gy1 ? 1 : -1;
        bool xMajor = adx >= ady;
        int err = adx - ady, x = gx0, y = gy0, rx = x, ry = y;
        auto emit = [&](int ex, int ey) {
            int lx = rx < ex ? rx : ex, ly = ry < ey ? ry : ey;
            int w = (rx > ex ? rx - ex : ex - rx) + 1, h = (ry > ey ? ry - ey : ey - ry) + 1;
            WireBox(lx * T, ly * T, w * T, h * T, color);
        };
        while (!(x == gx1 && y == gy1)) {
            int e2 = 2 * err, nx = x, ny = y;
            if (e2 > -ady) { err -= ady; nx += sx; }
            if (e2 < adx) { err += adx; ny += sy; }
            if (xMajor ? ny != y : nx != x) { emit(x, y); rx = nx; ry = ny; }
            x = nx; y = ny;
            if (s_WireCount >= MaxWire) return;
        }
        emit(x, y);
    }

    Info GetInfo() {
        return {s_State.load(), s_FailStep, static_cast<u32>(s_TextureCount.load()), s_Format, s_Width, s_Height, s_Scale, s_Presents};
    }

}
