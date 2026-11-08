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
        using SetTexturesFn = void (*)(void*, s32, void* const*);
        SetTexturesFn s_RealSetTextures;

        constexpr s32 PoolCpuUncached = 0x2, PoolGpuCached = 0x20;
        constexpr int MaxTextures = 8;
        constexpr int MaxScale = 2;
        constexpr int MaxBpp = 8;
        constexpr int PixW = Cols * font::Width;
        constexpr int PixH = Rows * font::Height;
        constexpr u64 PixelBytes = ((u64(PixW) * MaxScale * PixH * MaxScale * MaxBpp) + 0xFFF) & ~0xFFFull;
        constexpr u64 CmdBytes = 0x40000;
        constexpr u64 CtrlBytes = 0x10000;

        alignas(0x1000) u8 s_PixelMem[PixelBytes];
        alignas(0x1000) u8 s_CmdMem[CmdBytes];
        alignas(0x1000) u8 s_CtrlMem[CtrlBytes];
        Opaque s_PixelPoolBuilder, s_PixelPool, s_CmdPoolBuilder, s_CmdPool, s_Cmd;

        void* s_Textures[MaxTextures];
        std::atomic<int> s_TextureCount{0};
        std::atomic<u32> s_TexturesGeneration{0};
        u32 s_RecordedGeneration = ~0u;
        CommandHandle s_Handles[MaxTextures];
        CommandHandle s_HudHandles[MaxTextures];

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
            {
                Line l; l << "[oottools] overlay window textures="; l.Dec(s_TextureCount.load()) << " format="; l.Hex(s_Format);
                l << " size="; l.Dec(s_Width) << "x"; l.Dec(s_Height) << " scale="; l.Dec(s_Scale);
            }
            if (!InitPool(s_PixelPoolBuilder, s_PixelPool, s_PixelMem, PixelBytes)) return Fail(4);
            if (!InitPool(s_CmdPoolBuilder, s_CmdPool, s_CmdMem, CmdBytes)) return Fail(5);
            if (!CmdInitialize(&s_Cmd, s_Device)) return Fail(6);
            CmdAddCommandMemory(&s_Cmd, &s_CmdPool, 0, CmdBytes);
            CmdAddControlMemory(&s_Cmd, s_CtrlMem, CtrlBytes);
            s_State.store(1);
            Line l; l << "[oottools] overlay ready";
            return true;
        }

        void Record() {
            int n = s_TextureCount.load();
            BufferAddress src = PoolGetBufferAddress(&s_PixelPool);
            int w = PixW * s_Scale, h = PixH * s_Scale;
            int x = 24 * s_Scale, y = 24 * s_Scale;
            if (x + w > static_cast<int>(s_Width)) w = s_Width - x;
            if (y + h > static_cast<int>(s_Height)) h = s_Height - y;
            int hudH = HudRows * font::Height * s_Scale;
            if (hudH > h) hudH = h;
            for (int i = 0; i < n; i++) {
                CopyRegion r{x, y, 0, w, h, 1};
                CmdBeginRecording(&s_Cmd);
                CmdCopyBufferToTexture(&s_Cmd, src, s_Textures[i], nullptr, &r, 0);
                s_Handles[i] = CmdEndRecording(&s_Cmd);
                CopyRegion hr{x, y, 0, w, hudH, 1};
                CmdBeginRecording(&s_Cmd);
                CmdCopyBufferToTexture(&s_Cmd, src, s_Textures[i], nullptr, &hr, 0);
                s_HudHandles[i] = CmdEndRecording(&s_Cmd);
            }
            s_RecordedGeneration = s_TexturesGeneration.load();
            Line l; l << "[oottools] overlay recorded copies for "; l.Dec(n) << " textures";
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

        void Render(int rows) {
            int s = s_Scale;
            int width = PixW * s;
            u64 pitch = u64(width) * s_Bpp;
            u8* base = s_PixelMem;
            for (int r = 0; r < rows; r++) {
                for (int gy = 0; gy < font::Height; gy++) {
                    for (int sy = 0; sy < s; sy++) {
                        u8* row = base + (u64(r * font::Height + gy) * s + sy) * pitch;
                        for (int c = 0; c < Cols; c++) {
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
        if (!full && !s_Hud.load()) return;
        u32 st = s_State.load();
        if (st == 2) return;
        if (st == 0 && !Init()) return;
        if (s_RecordedGeneration != s_TexturesGeneration.load()) Record();
        if (index < 0 || index >= s_TextureCount.load()) return;
        if (s_Dirty.exchange(false)) Render(full ? Rows : HudRows);
        QueueSubmitCommands(queue, 1, full ? &s_Handles[index] : &s_HudHandles[index]);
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

    void Clear() {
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

    Info GetInfo() {
        return {s_State.load(), s_FailStep, static_cast<u32>(s_TextureCount.load()), s_Format, s_Width, s_Height, s_Scale, s_Presents};
    }

}
