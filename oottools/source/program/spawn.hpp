#pragma once

#include "lib.hpp"

/* Actor creation through the game's own ActorMgr request (main+0x372a70, manager *(main+0x4e91888)), the call
   used by the ExecuteGenericRequestCreateActor AINB node and by item drops. The actor pack is loaded by name,
   so actors that are not in the current map work too. Requests are queued and sent from the game's update
   (camera hook), never from the present thread. */
namespace oot::spawn {

    /* Queues a spawn, optionally scaled. Returns false if the queue is full or the name is empty. */
    bool Request(const char* name, const float pos[3], const float scale[3] = nullptr);
    /* Spawn turned so its forward (+Z) points along dir (x, z on the ground plane, unit length). */
    bool RequestFacing(const char* name, const float pos[3], const float dir[2]);
    /* Spawn point dist units in front of Link (camera forward on the ground plane), at his height + up. */
    bool InFrontOfLink(float dist, float up, float out[3]);

    /* Inventory through the game's own pouch code (PracticeROM FINDINGS 3): AddPouch main+0x110d570 and its
       notify, or the removal main+0x33a4fa0. Queued like spawns. */
    bool Give(const char* item, bool equip);
    bool Remove(const char* item);
    /* Calls main+fn(a0, a1) once on the game thread. */
    bool Call(u64 fn, u64 a0, u64 a1);

    /* Called from the game's update thread once per frame. */
    void Service();

    /* Last result for the menu ("spawned X", "failed: status N"). */
    const char* Status();

}
