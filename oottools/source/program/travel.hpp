#pragma once

#include "lib.hpp"

/* Travel to any map and spawn point (method of the CE table / PracticeROM): clear the reserved next map, wait
   for any exit to reserve a map change, then swap in the chosen map, spawn point and arrival event. Link is
   moved into the nearest exit of the current map so the change starts right away. Exits whose own target is a
   dungeon are left alone (swapping those leaves the screen black, PracticeROM FINDINGS 5.16). */
namespace oot::travel {

    /* Exits per map from sd:/oottools/travel.txt ("E|map|x|y|z" lines). */
    void LoadExits(const char* text);

    bool Arm(const char* map, const char* spawn, const char* event);
    void Cancel();
    bool Armed();

    /* Polled often from the game's update (camera hook). */
    void Poll();

    const char* Status();

}
