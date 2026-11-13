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

    /* Void probe view: each loaded triangle gets a status from the probe's own ray cast in along its normal at 4
       points (voidmap.cpp). Fill then colours surfaces by it instead of by type: green the probe sees a cube at all
       4 (the void point follows Link there), yellow at some, red at none, grey not tested. */
    enum ProbeStatus : u8 { ProbeUntested, ProbeSeen, ProbeNear, ProbeUnseen };
    constexpr int ProbeGreen = 41, ProbeYellow = 42, ProbeRed = 43, ProbeGrey = 45;
    void SetProbeView(bool on);
    bool ProbeView();
    /* Next untested triangle within range of center (walks the loaded triangles, at most `steps` per call):
       its index and corners, or false when there is none this call. */
    bool NextUntested(const float center[3], float range, int steps, u32* index, float v[9]);
    void SetProbe(u32 index, ProbeStatus st);
    /* Tested / in range counts of the last full pass. */
    void ProbeCounts(u32* tested, u32* seen);

    /* Grip view: Fill colours walkable surfaces green, ones Link slides down red (steeper than 50 degrees, or a slip
       floor), and yellow where it depends (slip floors iron boots hold on, ice). Walls (over 74.9 degrees) are left out. */
    enum Grip { GripHolds, GripSlides, GripIronBoots, GripIce, GripWall };
    Grip GripOf(u8 material, u64 flags, float slopeCos);
    void SetGripView(bool on);
    bool GripView();

    /* Nearest places Link can stand (GripHolds surfaces) around pos, within range, from the loaded cells: the closest
       point of each surface, one per 1.5 m, nearest first. */
    struct Spot { float pos[3]; float dist; float deg; u8 material; };
    int Standable(const float pos[3], float range, Spot* out, int max);
    const char* MaterialName(u8 m);

    /* Ray against the map collision (both sides of every triangle), with its own cache of cells loaded on demand, so
       it reaches beyond the drawn range. dir must be unit length. Normal faces against the ray. */
    struct Hit { float t; float n[3]; u8 cat; };
    bool Ray(const char* map, const float o[3], const float dir[3], float maxT, Hit* hit);

    /* Triangles loaded, or -1 when the map has no terrain file. */
    int Loaded();

}
