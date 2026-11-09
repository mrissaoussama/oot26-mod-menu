#pragma once

#include "lib.hpp"

/* Probe on the void point update (see anchorprobe.cpp). */
namespace oot::anchorprobe {

    struct State {
        u64 component;
        float point[3];
        float sideways;  /* [+0x115C] horizontal distance to the point */
        float distance;  /* [+0x1158] 3D distance to the point */
        u32 hitAttr;     /* [+0xD48] attribute of the hit that set the point, ~0 = none */
        u32 phase;       /* [+0x1160] which 7 of the 64 rays ran (0..9) */
        bool moved;      /* the point moved in the last update */
        bool valid;      /* [+0xBBC] bit 0 */
        bool checkOff;   /* [+0x37C] bit 0 */
        bool reset;      /* [+0xA8] bit 15: the update cleared the point instead of casting */
    };

    /* Updates of Link's component seen since boot, and how many moved the point. */
    u32 Calls();
    u32 Moves();

    void InstallHooks();
    const State& Last();

}
