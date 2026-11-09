#pragma once

#include "lib.hpp"

/* Hover boots on demand (child or adult): the boots GameData string (index 0x12) is set to
   Armor_Adult_HoverBoot, the hover float times in both PlayerGameParam blocks (+0x2F8 HoverBootsFloatingTime,
   +0x2FC ...AfterJump, in frames) are raised, and the game re-applies Link's gear with main+0xf201b0(owner, 0)
   (PracticeROM FINDINGS 5.1). Owner: vtable main+0x4BDFE68 holding the equipment component (vtable
   main+0x4B49698, Link's object at +0x18) at +0x470. */
namespace oot::gear {

    void SetHoverBoots(bool on);
    bool HoverBoots();
    /* Float time while on; 0 = unlimited. */
    void SetFloatFrames(float frames);
    float FloatFrames();

    void OnFrame();
    /* Once per game frame: keeps the boot type at hover. */
    void GameTick();
    /* Hook on Link's boot check (main+0x4b6eb0, part of his per-frame update): forces the hover boot type
       right where the game sets it, and runs the Link tools before the physics step. */
    void InstallHooks();
    const char* Status();

}
