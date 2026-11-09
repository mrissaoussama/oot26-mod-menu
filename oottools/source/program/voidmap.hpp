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
    void Stop();
    /* Once per game frame (menu::GameTick). */
    void Tick();

    /* Solid cubes the rays hit (the probe sees a grid of 1-unit cubes, not the collision triangles): the cell
       just past each hit face, every ray of the scan, without duplicates. */
    struct Voxel { s16 x, y, z, pad; };
    constexpr u32 MaxVoxels = 1u << 15;
    u32 VoxelCount();
    const Voxel* Voxels();

    Status GetStatus();
    u32 Done();
    u32 Total();
    const Sample* Samples();
    void Grid(float center[3], float* half, float* step, u32* side);

}
