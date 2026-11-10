#pragma once

#include "lib.hpp"

/* Inventory page (like PracticeROM's inventory menu). Items, equipment, quest items and songs are game data fields:
   owned = PouchData.<item>.StockNum > 0 plus IsGet.<item> (the item screen needs both). Upgrades (bags, quiver,
   wallet, magic, double defense, strength, scale) go through the game's own pouch add / remove functions so the game
   applies their effects; those run one item per frame on the game thread. Offsets for build 1.1.1 (PracticeROM
   z64hd_builds.h): pouch manager [[main+0x4C7E0D0]], add main+0x110D570, notify main+0x110D0B0 on [main+0x4E6B718],
   remove main+0x33A4FA0, UI manager [[main+0x4C7E098]], HUD = the screen whose [+0x330] widget has vtable
   main+0x4BE1068, refresh = its vtable slot 98. */
namespace oot::inventory {

    int Count();
    /* Draws the page from `row` with the cursor line highlighted (scrolls to keep the cursor visible). */
    void Draw(int& row, int cursor, int rows);
    /* A on the cursor line; returns a status message. */
    const char* Activate(int cursor);
    /* Magic to capacity (capacity raised to 240 = one meter if lower); writes the meter object too. */
    void RefillMagic();
    /* Game thread, once per frame: runs queued pouch operations. */
    void Tick();

}
