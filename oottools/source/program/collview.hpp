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
    void OnFrameInner();
    /* Time the last OnFrame took, in microseconds. */
    u32 CostUs();

    /* Surfaces filled with see-through stripes in their type color, within range (0 = off). */
    void SetFillRange(float r);
    float FillRange();
    void SetFillStride(int px);
    int FillStride();

    /* Floor under Link (terrain), highlighted in magenta when on. */
    void SetFloorHighlight(bool on);
    bool FloorHighlight();
    const char* FloorText();

    /* Zones switched by GameData (geom.bin version 2), e.g. the castle escape's void zones per escape step:
       off ones drawn grey when shown, ones that depend on triggers yellow. */
    void SetShowInactive(bool on);
    bool ShowInactive();
    /* Current value of the step enum this map's zones check ("Step07"), nullptr when they check none. */
    const char* StepText();
    void ZoneCounts(int* on, int* off, int* unknown);

    /* Markers for spots of the ground page: a cross and a post on each, shown while refreshed every frame. */
    void SetMarkers(const float (*pts)[3], int n);

    const char* Map();
    int Loaded();      /* edges loaded for the map, -1 if geom.bin is missing */
    int Drawn();       /* edges drawn last frame */

}
