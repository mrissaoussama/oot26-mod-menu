#pragma once

#include "lib.hpp"

/* Bombchu trail: the real Item_Bombchu actors (the game's own chu logic and Havok character controller, so walls,
   ceilings and objects are handled exactly as in play) found in the actor table and their position recorded every
   frame. A test chu is a real Item_Bombchu spawned in front of Link facing the camera's direction. */
namespace oot::bombchu {

    constexpr int MaxTrails = 4;
    constexpr int MaxPoints = 512;

    struct Trail {
        float pts[MaxPoints][3];
        int n;
        bool live;     /* actor still exists */
        bool test;     /* spawned by SendTest */
        u32 frames;    /* frames since it left Link */
    };

    void SetTrack(bool on);
    bool Track();
    /* Spawns a real chu in front of Link. */
    bool SendTest();
    /* Test chus are deleted after this many seconds (0 = they run until they explode). */
    void SetRemoveAfter(int seconds);
    int RemoveAfter();
    void Clear();

    /* Game thread, once per frame. */
    void Tick();

    int Count();
    const Trail* Get(int i);
    const char* Status();

}
