#pragma once

#include "lib.hpp"

/* Text overlay without shaders: text is drawn on the CPU into a buffer in our own NVN memory pool,
   and a pre-recorded command copies that buffer into the window texture right before present. */
namespace oot::overlay {

    constexpr int Cols = 72;
    constexpr int Rows = 30;
    /* The HUD only copies this many columns (it sits over the game). */
    constexpr int HudCols = 48;

    /* NVN plumbing, called from the proc address hook in main.cpp. */
    void SetGetProcAddress(void* (*fn)(void*, const char*));
    void NoteDevice(void* device);
    void* InterceptProc(const char* name, void* real);
    void BeforePresent(void* queue, void* window, int index);

    /* Canvas (character cells). Changes are drawn on the next present. */
    void Show(bool visible);
    /* HUD: only the top rows rows are copied, shown while the menu is closed, in a screen corner
       (0 top left, 1 top right, 2 bottom left, 3 bottom right). */
    void ShowHud(bool visible);
    bool HudVisible();
    void SetHudRows(int rows);
    void SetHudCorner(int corner);

    /* Shapes drawn after the text, in canvas pixels (one character cell is 8x16). Cleared by Clear(). */
    void FillRect(int x, int y, int w, int h, u32 color);
    void Frame(int x, int y, int w, int h, u32 color);
    void Circle(int cx, int cy, int r, u32 color, bool fill);
    bool Visible();
    void Clear();
    void Put(int col, int row, const char* text, u32 color = 0xFFFFFFFF);
    void Highlight(int row, u32 color);

    /* Lines drawn straight onto the game picture (window texture pixels), as runs of small solid
       copies; there is no blending. Colors come from a palette set once. Wire lines are kept until
       WireClear and drawn on every present, under the menu and HUD. */
    constexpr int WireColors = 50;
    void SetWireColor(int index, u32 rgba);
    void WireClear();
    void WireLine(float x0, float y0, float x1, float y1, int color);
    void WireBox(int x, int y, int w, int h, int color);
    /* Window size in pixels (0 until the window textures are known), and rects used last present. */
    int ScreenWidth();
    int ScreenHeight();
    int WireRects();
    void SetWireThickness(int px);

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
