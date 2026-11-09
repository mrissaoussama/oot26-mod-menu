#pragma once

#include "lib.hpp"

/* Hook on Link's abyss (void-out) decision: logs every abyss with its type, position and inputs, and undoes it
   while no void-out is on (params::NoVoid). */
namespace oot::abyss {

    struct Event {
        s32 type;
        float pos[3];
        float fallMeasure;
        u32 flags28, flags13d0, flags13e8;
        bool blocked;
    };

    void InstallHooks();
    const Event& Last();
    u32 Count();
    u32 Blocked();

}
