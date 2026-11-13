#pragma once

#include "lib.hpp"

/* Bombchu aim line and trails.
   Aim line: the chu's run predicted at once from Link's facing, on the map collision (terrain files): it sticks to
   surfaces up to 70 degrees away (GroundAdsorber MaxGroundAngle), turns up walls it runs into, wraps down over
   edges, falls with gravity x2 when nothing is under it, and stops at the fuse, in water or lava. Objects and
   actors are not in the terrain files, so crates, doors and enemies are not seen.
   Trails: real Item_Bombchu actors (Link keeps a pool of them at 0,0,0) recorded while they run. Each one ending
   calibrates the speed (and the fuse, from the longest run) the aim line uses. */
namespace oot::bombchu {

    constexpr int MaxTrails = 4;
    constexpr int MaxPoints = 512;

    struct Trail {
        float pts[MaxPoints][3];
        int n;
        bool live;
        float seconds;
    };

    enum AimMode { AimOff, AimHolding, AimAlways, AimModeCount };
    void SetAim(int mode);
    int Aim();
    void SetTrack(bool on);
    bool Track();
    void Clear();

    /* m/s and seconds the aim line uses. */
    void SetSpeed(float mps);
    float Speed();
    void SetFuse(float s);
    float Fuse();
    /* True once a real chu was measured. */
    bool Calibrated();

    /* Game thread, once per frame. */
    void Tick();

    int Count();
    const Trail* Get(int i);

    /* Predicted path (contact points, one per 1/30 s) while the aim line is shown; n = 0 when hidden. */
    enum End { EndNone, EndFuse, EndWater, EndLava, EndFell, EndNoMap };
    int AimPath(const float (**pts)[3], int* end);
    const char* EndName(int end);

    const char* Status();

}
