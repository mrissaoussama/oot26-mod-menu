#pragma once

#include "lib.hpp"

/* Game structures found with the CE table (v1.1). Offsets are relative to main. */
namespace oot::game {

    constexpr u64 VtLinkObj = 0x4B25E18;
    constexpr u64 DisplayPosPtr = 0x4C7E740;

    struct LinkInfo {
        bool valid;
        u64 obj;
        float pos[3];
        float vel[3];
        u8 stateBits;     /* linkobj+0x4AA, 0x40 = in air */
        float display[3]; /* [[main+0x4C7E740]]+0x29C */
    };

    /* Returns 0 if Link's object is not found. */
    u64 FindLinkObj();
    LinkInfo ReadLink();

}
