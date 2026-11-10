#pragma once

#include "lib.hpp"

/* Light arrow reaction (Ganondorf's drop). main+0x3f5360(self, ctx, out) picks an actor's reaction; with the BSA
   param IsInterruptLightArrow ([[ctx+0x60]+0x287]) set it picks the light arrow interrupt (0xfb) when bit 0 of the
   hit flags byte [[ctx+0x28]+0x156] is set (and [+0x166] bit 0 with IsLightArrowTrigOnly). The hook logs the hit
   flag bytes of such actors when they change, and can force the light arrow bits on any hit. */
namespace oot::lightreact {

    void InstallHooks();
    void SetForce(bool on);
    bool Force();
    u32 Logged();   /* flag changes logged */
    u32 Forced();   /* times the light arrow bits were set */

}
