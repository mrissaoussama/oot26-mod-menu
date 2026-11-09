#pragma once

#include "lib.hpp"

namespace oot::menu {

    /* Called once per presented frame, before the overlay copy. */
    void OnFrame();

    void Toggle();
    /* Called from the game's update once per game frame (moon jump, air control). */
    void GameTick();

    /* Debug: write a 4-byte value at addr on each of the next n game frames (from the game thread). */
    bool TickWrite(u64 addr, u32 value, u32 frames);
    /* Debug/server: 0 hover boots, 1 hold height in air, 2 no void-out. */
    void SetToggle(int which, bool on);
    void DrawHud();
    bool IsOpen();

    /* Air control settings (also changed from the Link page). */
    void SetAir(bool airJump, bool steer, float launch, float gravity, float steerSpeed);

}
