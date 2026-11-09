#pragma once

#include "lib.hpp"

/* Logs what drives the void point updates (see anchorprobe.cpp). */
namespace oot::anchorprobe {

    struct State {
        u64 component;
        u64 flags;       /* the flag word the update branches on (shape-tag bits) */
        float point[3];
        bool moved;      /* the point moved in the last update */
        bool checkOff;   /* [+0x37C] bit 0 */
        float radius;    /* [+0xC64], 8 */
        float sideways;  /* [+0x115C] */
    };

    /* Updates seen since boot, and how many moved the point. */
    u32 Calls();
    u32 Moves();

    void InstallHooks();
    const State& Last();
    const char* BitName(int bit);

}
