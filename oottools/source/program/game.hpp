#pragma once

#include "lib.hpp"

/* Game structures found with the CE table (v1.1). Offsets are relative to main. */
namespace oot::game {

    constexpr u64 VtLinkObj = 0x4B25E18;
    constexpr u64 VtParam = 0x4B63438;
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

    /* Health in quarter hearts. Returns false if not found. */
    bool ReadHealth(s32* hp, s32* max);
    bool RefillHealth();

    /* Physics position records (doubles x, y + 0.585, z). Found by a heap scan on first use and
       checked against Link's position before every use. Returns the number of records. */
    int FindPhysics(bool force);
    int PhysicsCount();

    /* Moves Link (all physics records, then a 2-frame stick nudge so the physics wakes up). */
    bool Teleport(const float pos[3]);

    /* Adds dy to Link's height in every physics record. */
    bool Lift(double dy);

    /* Moon jump: while held, Link's height is set to (height when pressed + speed * time held) every
       frame, which overrides gravity. */
    void MoonJump(bool held, double metersPerSecond);

}
