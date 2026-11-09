#pragma once

#include "lib.hpp"

/* Live actors and drop slots, ported from viewer/game.py (actors, delete_actor, freeze_actor, drop_slots). */
namespace oot::actors {

    constexpr int MaxActors = 1024;
    constexpr int MaxDrops = 512;

    struct Actor {
        u64 addr;
        char name[48];
        float dist;
    };

    /* Starts a background scan of actors and drop slots (a slice per frame). */
    void StartScan();
    /* Call once per frame. */
    void Step(u64 budget);
    /* -1 when no scan is running. */
    int ScanPercent();

    /* Actors from the last scan, sorted by distance to Link (distances refreshed). */
    int Nearest(Actor* out, int max);
    int DropCount();

    bool Delete(u64 actor);
    bool Freeze(u64 actor, bool frozen);
    bool Position(u64 actor, float pos[3]);

    /* Every drop slot (pots, grass, rocks, chests) now drops this actor; originals are kept for Restore. */
    int SetDrops(const char* actorName);
    int RestoreDrops();

}
