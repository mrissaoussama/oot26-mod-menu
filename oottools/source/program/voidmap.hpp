#pragma once

#include "lib.hpp"

/* Void map: runs the game's own void probe (64 rays, see anchorprobe.cpp) at grid points around Link, on the
   game thread, and keeps for each point the nearest hit and its sideways distance. A point whose fresh probe
   finds nothing within 8 sideways is one Link is voided at. */
namespace oot::voidmap {

    struct Sample {
        float pos[3];
        float sideways;  /* horizontal distance to the nearest hit, < 0 = no ray hit anything */
        float distance;  /* 3D distance to it */
        float hit[3];
    };
    constexpr int MaxSide = 64;
    constexpr int MaxSamples = MaxSide * MaxSide;

    enum class Status : u32 { Idle, Running, Done };

    /* Grid of points spaced `step` apart on the plane y = center[1], within `half` of the center on x and z.
       Thread safe: the scan starts on the next game frame. */
    void Start(const float center[3], float half, float step, u32 raysPerFrame);
    /* Any plane: points origin + i * u + j * v for i < nu, j < nv (at most MaxSamples), e.g. a vertical slice. */
    void StartPlane(const float origin[3], const float u[3], const float v[3], u32 nu, u32 nv, u32 raysPerFrame);
    void Stop();
    /* Once per game frame (menu::GameTick). */
    void Tick();

    /* Solid cubes the rays hit (the probe sees a grid of 1-unit cubes, not the collision triangles): the cell
       just past each hit face, every ray of the scan, without duplicates. */
    struct Voxel { s16 x, y, z, pad; };
    constexpr u32 MaxVoxels = 1u << 15;
    u32 VoxelCount();
    const Voxel* Voxels();

    /* Ground test: rays straight down (probe's ray, from 2 above each point). The viewer uses it to colour floors
       by whether the probe sees them. Points are added from the server thread, cast on the game thread. */
    constexpr u32 MaxDown = 1u << 15;
    /* Clears the list when `first` is 0; returns false when the points do not fit. */
    bool AddDown(u32 first, const float* xyz, u32 count, u32 raysPerFrame);
    u32 DownTotal();
    u32 DownDone();
    /* Hit height of each ray, NaN = no hit. */
    const float* DownHits();

    /* Live grid: keeps re-running the probe on LiveSide x LiveSide points LiveStep apart around Link at his
       height (a sweep takes about 1.5 s), for the in-game overlay. A manual scan pauses it. */
    constexpr int LiveSide = 13;
    constexpr float LiveStep = 2.0f;
    void SetLive(bool on);
    bool LiveOn();
    struct LiveView { float origin[3]; float sideways[LiveSide * LiveSide]; bool ready; };
    const LiveView& Live();

    Status GetStatus();
    u32 Done();
    u32 Total();
    const Sample* Samples();
    void Grid(float center[3], float* half, float* step, u32* side);

}
