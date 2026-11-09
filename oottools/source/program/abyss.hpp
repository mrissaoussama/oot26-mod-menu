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

    /* The point the void check measures from: the nearest collision hit of a 64-ray sphere cast from Link
       (main+0x38aef0, 7 rays a frame). It is replaced only by a hit nearer in 3D, and Link is voided once he is
       VoidRadius or more sideways from it (main+0x5fb1d4, a fixed 8.0). Component [[[player+0x18]+0x270]+0x460]:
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
    /* Link's component holding the point, 0 until the abyss decision has run once. */
    u64 Component();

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
