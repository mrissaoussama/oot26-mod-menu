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

    /* Reads the controller now (used while the game is paused and not polling). */
    void PollNow();

    /* Latest real input of player 1 (before any override). */
    State LatestReal();

    /* Input the game sees this frame: the TAS line while playing, otherwise the real input. */
    State Effective();

    /* Buttons held for the tool combos (menu = hold+Down, pause = hold+Up, step = hold+Right).
       While the stick click (LS) is the hold, the game sees no input at all while it is held. */
    void SetComboHold(u64 mask);
    u64 ComboHold();

    /* While blocked (menu open) the game sees neutral input. */
    void SetBlocked(bool blocked);

    /* Records the real input once per frame. Stop returns the script text (valid until the next record). */
    void RecordStart();
    const char* RecordStop(u64* size);
    bool Recording();
    /* Paused frames are not counted (menu open). */
    void RecordPause(bool paused);
    u32 RecordFrames();

    /* Small forward stick for n frames so the physics picks up a teleport. Works with the menu open. */
    void Nudge(u32 frames);

    /* Loads a script file from the SD card and plays it. */
    s32 PlayFile(const char* path, u32 delayFrames = 0);
    /* True while a delayed PlayFile has not started yet. */
    bool StartPending();

    /* Button bits (nn::hid::NpadButton). */
    enum Button : u64 {
        A = 1 << 0, B = 1 << 1, X = 1 << 2, Y = 1 << 3, LS = 1 << 4, RS = 1 << 5, L = 1 << 6, R = 1 << 7, ZL = 1 << 8, ZR = 1 << 9,
        Plus = 1 << 10, Minus = 1 << 11, Left = 1 << 12, Up = 1 << 13, Right = 1 << 14, Down = 1 << 15,
    };

}
