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

    /* The ground point the game remembers (Link's last ground, or nearest ground he is level with): voided
       once he is VoidRadius or more sideways from it. Component [[[player+0x18]+0x270]+0x460]:
       +0xBA0 point, +0xBBC bit 0 valid, +0x1158 3D distance, +0x115C sideways distance. */
    constexpr float VoidRadius = 8.0f;
    struct Anchor {
        bool valid;
        float point[3];
        float sideways, distance3d;
        /* States that switch the void check off (main+0x5f9c3x, main+0x82c634): any of these set = no void. */
        bool skip1c54;   /* [player+0x1C54] bit 0 */
        bool skip37c;    /* [component+0x37C] bit 0 */
        s32 state7e8;    /* [player+0x7E8], 2 = abyss ignored by the decider */
    };
    bool GetAnchor(Anchor* out);

    /* Called once per game frame: tracks whether the point is still being updated ("mapped ground" under or
       level with Link) and keeps a trail of the points it took. */
    void Track();
    /* Game frames since the point last moved (0 = updated this frame). */
    u32 FramesFrozen();
    constexpr int TrailMax = 64;
    int Trail(float (*out)[3], int max);

    void InstallHooks();
    const Event& Last();
    u32 Count();
    u32 Blocked();

}
