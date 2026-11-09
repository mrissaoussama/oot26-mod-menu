#pragma once

#include "lib.hpp"

namespace oot::menu {

    /* Called once per presented frame, before the overlay copy. */
    void OnFrame();

    void Toggle();
    /* Called from the game's update once per game frame (moon jump, air control). */
    void GameTick();
    void DrawHud();
    bool IsOpen();

    /* Air control settings (also changed from the Link page). */
    void SetAir(bool airJump, bool steer, float launch, float gravity, float steerSpeed);

}
