#pragma once

#include "lib.hpp"

/* Enemy HP: enemies from the game's actor table ([main+0x4E94870]), HP read from their life component.
   Drawn as numbers above each enemy by collview. */
namespace oot::enemyhp {

    constexpr int Max = 64;

    struct Shown {
        float pos[3];
        s32 hp, max;
    };

    void SetEnabled(bool on);
    bool Enabled();
    void SetRange(float r);
    float Range();

    /* Game thread: refreshes the enemy list every 30 frames. */
    void Tick();
    /* Enemies in range that are alive, with their current HP (any thread). */
    int Current(Shown* out, int max);
    /* Enemies found by the last refresh (alive or not). */
    int Count();

}
