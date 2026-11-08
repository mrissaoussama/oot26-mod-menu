#pragma once

#include "lib.hpp"

/* Pause and frame advance. The pause happens after present, so the shown frame is the current one.
   Input keeps being polled by the game's own hid thread while paused. */
namespace oot::control {

    void SetPaused(bool paused);
    bool Paused();
    /* Lets n frames run, then pauses again. */
    void Step(u32 frames);

    /* Called from the present hook after the real present. Blocks while paused. */
    void AfterPresent();

    /* Combos: L+R+Up pause/unpause, L+R+Right advance one frame. */
    void CheckCombos(u64 buttons, u64 previous);

}
