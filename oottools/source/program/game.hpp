#pragma once

#include "lib.hpp"

/* Game structures found with the CE table (v1.1). Offsets are relative to main. */
namespace oot::game {

    constexpr u64 VtLinkObj = 0x4B25E18;
    constexpr u64 VtParam = 0x4B63438;
    constexpr u64 DisplayPosPtr = 0x4C7E740;
    constexpr u64 CameraPtr = 0x4E98068; /* [[main+0x4E98068]+0x68] = game camera, view matrix at +8 */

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

    /* Physics position records (doubles x, y + 0.585 child / 0.84 adult, z), checked against Link's position before every use.
       When they are missing a background heap scan starts (PhysicsScanStep) and 0 is returned until it ends. */
    int FindPhysics(bool force);
    int PhysicsCount();
    /* Runs part of a pending physics scan; budget in bytes. Call once per frame. */
    void PhysicsScanStep(u64 budget);
    /* -1 when no scan is running. */
    int PhysicsScanPercent();
    void StopPhysicsScan();
    u64 PhysicsRecord(int i);

    /* Moves Link (all physics records, then a 2-frame stick nudge so the physics wakes up). */
    bool Teleport(const float pos[3]);

    /* Adds dy to Link's height in every physics record. */
    bool Lift(double dy);

    /* Moon jump: while held, Link's height is set to (height when pressed + speed * time held) every
       frame, which overrides gravity. */
    void MoonJump(bool held, double metersPerSecond);

    /* Moon jump v2, called once per frame:
       - jump pressed while in the air starts a new jump arc (launch speed, then the game's gravity per frame),
       - while in the air the left stick moves Link relative to the camera.
       Height and position are written to the physics records every frame, like moon jump. */
    struct AirSettings {
        bool airJump;
        bool steer;
        float launchSpeed;    /* m/s, game jump is about 4.2-4.5 */
        float gravityPerFrame; /* m/s lost per frame, measured about 0.93 at 30 fps */
        float steerSpeed;     /* m/s at full stick */
        bool hover = false;   /* no falling: Link keeps his height in the air (jumps still go up) */
    };
    void AirControl(const AirSettings& s, u64 buttons, u64 prevButtons, s32 lx, s32 ly);

    /* Camera right and forward on the ground plane (unit vectors x,z). False if not found. */
    bool CameraAxes(float right[2], float forward[2]);

}
