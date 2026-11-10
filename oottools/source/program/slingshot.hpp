#pragma once

#include "lib.hpp"

/* Slingshot fires light arrows (experimental). Child Link's projectile is named in three parameter files that stay
   in memory as raw BYML and are read through char* into their string tables: PlayerParam ArrowActorName, the
   slingshot's BowParam ShootableActor and Link's ActorHolderParam (the pool of 20 pre-created projectiles). The
   strings are pointed at NormalArrow; the seed's parsed attack entry gets the light arrow values (AttackType 111,
   DamageType 6 Arrow, element 10 Light, multiplier 2); the equipped arrow is set to Item_Arrow_Light. The pool is
   only rebuilt when Link is recreated (die and Continue), not on area loads. */
namespace oot::slingshot {

    void InstallHooks();
    /* Calls of the shot setup (main+0x2e001a0) since boot. */
    u32 ShotCalls();
    void SetEnabled(bool on);
    bool Enabled();
    /* Called once per frame (scan slice, keeps the equipped arrow). */
    void OnFrame();
    int ScanPercent();   /* -1 when idle */
    int Paths();         /* projectile paths patched */
    int Entries();       /* seed attack entries patched */

}
