#pragma once

#include "lib.hpp"

/* Free camera. The game camera is a sead::LookAtCamera: [[main+0x4E98068]+0x68], view matrix at +8,
   eye/at as floats at +0x38/+0x44 and as doubles at +0x60/+0x78. Its doUpdateMatrix (main+0x7139c0)
   builds the view matrix from the doubles; the hook writes our eye/at first while the free camera is on. */
namespace oot::freecam {

    void InstallHooks();

    void SetActive(bool on);
    bool Active();
    /* While on, input goes to Link instead of the camera (camera stays where it is). */
    bool LinkControl();

    /* Called once per frame with the real pad state (menu closed). Returns true when the game's input
       should be blocked. */
    bool OnFrame(u64 buttons, u64 prev, s32 lx, s32 ly, s32 rx, s32 ry);

    bool Eye(float out[3]);
    const char* Status();

    /* Speed in units per frame at full stick. */
    void SetSpeed(float s);
    float Speed();

    /* Camera of the game: eye position, forward and the projection (vertical fov, aspect). */
    struct View {
        float m[12];   /* 3x4 row major view matrix */
        float fovy, aspect;
    };
    bool ReadView(View* v);

    /* Server/debug: move the camera (world units) and turn it (radians). */
    void Move(const float d[3], float yaw, float pitch);
    struct Debug {
        u8 active, linkControl, pad[2];
        u32 calls, matches;  /* hook calls in total, and for the game camera */
        float eye[3], fwd[3];
        u64 camera;
    };
    Debug GetDebug();

}
