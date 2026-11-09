#pragma once

#include "lib.hpp"

/* Collision drawn over the game: edges of the walls, death zones, loading zones etc. of the current map
   (sd:/oottools/geom.bin, built by tools/make_geom.py from the viewer's geom.json), projected with the
   game camera and drawn as wire lines. */
namespace oot::collview {

    /* Kinds in geom.bin order. */
    enum Kind { Player, Other, Object, Void, NoRespawn, Loading, Climb, Push, SafePath, Event, Whirlpool, KindCount };
    const char* KindName(int k);

    void SetEnabled(bool on);
    bool Enabled();
    void SetKindMask(u32 mask);
    u32 KindMask();
    void SetRange(float r);
    float Range();
    void SetThickness(int px);
    int Thickness();

    /* Called once per frame before the overlay present. */
    void OnFrame();

    /* Floor under Link (terrain), highlighted in magenta when on. */
    void SetFloorHighlight(bool on);
    bool FloorHighlight();
    const char* FloorText();

    const char* Map();
    int Loaded();      /* edges loaded for the map, -1 if geom.bin is missing */
    int Drawn();       /* edges drawn last frame */

}
