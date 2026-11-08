#pragma once

#include "lib.hpp"

namespace oot::pad {

    /* nn::hid::NpadFullKeyState as of SDK 1x-2x. Checked at runtime against the sampling numbers
       before overrides are allowed (see LayoutConfirmed). */
    struct State {
        s64 sampling;
        u64 buttons;
        s32 lx, ly;
        s32 rx, ry;
        u32 attributes;
        u32 reserved;
    };
    static_assert(sizeof(State) == 0x28);

    struct Entry {
        u32 frame;
        u32 buttons;
        s32 lx, ly, rx, ry;
    };

    enum class TasState : u32 { Idle = 0, Loaded = 1, Playing = 2 };

    void InstallHooks();

    /* Called once per presented frame (game thread). */
    void OnFrame();

    /* Parse an Eden/yuzu TAS script ("FRAME KEYS LX;LY RX;RY" per line). Returns number of entries or -1. */
    s32 LoadScript(const char* text, u64 size);
    void Play();
    void Stop();

    TasState GetTasState();
    u32 GetTasFrame();
    u32 GetTasLength();
    u64 GetPollCount();
    bool LayoutConfirmed();
    void CopyLastReal(State* out, int max, int* count);

}
