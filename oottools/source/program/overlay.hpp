#pragma once

#include "lib.hpp"

/* Text overlay without shaders: text is drawn on the CPU into a buffer in our own NVN memory pool,
   and a pre-recorded command copies that buffer into the window texture right before present. */
namespace oot::overlay {

    constexpr int Cols = 48;
    constexpr int Rows = 22;

    /* NVN plumbing, called from the proc address hook in main.cpp. */
    void SetGetProcAddress(void* (*fn)(void*, const char*));
    void NoteDevice(void* device);
    void* InterceptProc(const char* name, void* real);
    void BeforePresent(void* queue, void* window, int index);

    /* Canvas (character cells). Changes are drawn on the next present. */
    void Show(bool visible);
    /* HUD: only the top HudRows rows are copied, shown while the menu is closed. */
    constexpr int HudRows = 2;
    void ShowHud(bool visible);
    bool HudVisible();
    bool Visible();
    void Clear();
    void Put(int col, int row, const char* text, u32 color = 0xFFFFFFFF);
    void Highlight(int row, u32 color);

    /* Diagnostics for the server. */
    struct Info {
        u32 state;         /* 0 not started, 1 ready, 2 failed */
        u32 failStep;
        u32 textures;
        u32 format;
        u32 width, height;
        u32 scale;
        u32 presents;
    };
    Info GetInfo();

}
