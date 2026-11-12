#pragma once

#include "lib.hpp"

/* Invisible floor under Link: the game's FldObj_AirWall_Player (a 4 m collision box standing on its origin),
   spawned flat through the spawner's scale. Removing finds the spawned actors with an actor scan and deletes them.
   The map unloads them on a map change. */
namespace oot::platform {

    constexpr int Max = 8;
    struct Box { float pos[3]; float size; float thick; };

    void SetSize(float meters);
    float Size();
    /* Top flush with Link's feet. */
    bool Place();
    /* Starts an actor scan; Tick deletes the platforms when it ends. */
    void RemoveAll();
    /* Once per presented frame. */
    void Tick();

    int Boxes(Box* out, int max);
    int Count();
    const char* Status();

}
