#pragma once

#include "lib.hpp"

/* Link's PlayerGameParam (romfs Player/PlayerGameParam/Player.game__player__PlayerGameParam.bgyml) in memory.
   Field offsets come from the game's parameter registration (main+0x300d2xx): InvalidFallTime +0x31C (4.0 s:
   Link is voided after falling this long), JumpHeight +0x334 (0.7), LargeLandHeight +0x340 (5.0),
   PlayerHeight +0x3D0 (1.68). The blocks are found by those values with a background heap scan. */
namespace oot::params {

    /* No void-out: InvalidFallTime set very high while on, 4.0 restored when off. */
    void SetNoVoid(bool on);
    bool NoVoid();

    /* Called once per frame (scan slice and re-apply). */
    void OnFrame();

    int Found();          /* parameter blocks found */
    int Count();
    u64 Block(int i);     /* address of a block (0 if gone) */
    /* Finds the blocks even when no void-out is off (hover boots need them). */
    void Require();
    int ScanPercent();    /* -1 when idle */

}
