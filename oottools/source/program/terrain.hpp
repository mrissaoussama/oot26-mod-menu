#pragma once

#include "lib.hpp"

/* Map terrain collision with surface types, from sd:/oottools/terrain/<Map>.bin (tools/make_terrain.py).
   Only the 16-unit cells around a point are loaded. */
namespace oot::terrain {

    enum Cat { Floors, Void, NoRespawn, Lava, Water, Slip, Climb, Hookshot, Shape, CatCount };
    const char* CatName(int c);

    /* Wire palette entries used by the terrain (overlay colors PaletteBase..PaletteBase+PaletteSize-1). */
    constexpr int PaletteBase = 22, PaletteSize = 19;
    void SetPalette();

    void SetMask(u32 mask);
    u32 Mask();
    void SetRange(float r);
    float Range();

    /* Loads the cells around center for the map (cheap when nothing changed). */
    void Update(const char* map, const float center[3]);
    /* Calls fn for every edge to draw within range of center. Returns the number of edges. */
    using EdgeFn = void (*)(const float a[3], const float b[3], int color);
    int Draw(const float center[3], EdgeFn fn);
    /* Surface fill: calls fn for each triangle of an enabled category within fillRange of center. */
    using FillFn = void (*)(const float v[9], int color);
    int Fill(const float center[3], float fillRange, FillFn fn);

    struct Floor {
        bool valid;
        u8 material, sub;
        u64 flags;
        float y;
        float tri[9];
    };
    /* The surface right under pos (highest one at most 0.5 above it). */
    Floor Under(const float pos[3]);
    /* "Grass (Moss) [Slip, Abyss]" */
    void Describe(const Floor& f, char* out, int size);

    /* Triangles loaded, or -1 when the map has no terrain file. */
    int Loaded();

}
