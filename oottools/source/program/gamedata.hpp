#pragma once

#include "lib.hpp"

/* Live GameData fields (layout from PracticeROM/oot-switch2-practice-menu docs/FINDINGS.md):
   GameData keeps a type list of (type vtable, count, objects, hash table) entries. The hash table maps
   field hash -> object index. Bool objects are 0x18 apart (value byte +0x16, copy +0x17); Int/Float
   0x28 apart and Enum 0x38 apart (value +0x1C, copy +0x20). */
namespace oot::gamedata {

    enum Kind { Bool, Int, Float, Enum, KindCount };

    /* Finds the type list (scans the GameData heap range once, revalidated on every use). */
    bool Ready();

    bool Get(Kind k, u32 hash, u32* value);
    bool Set(Kind k, u32 hash, u32 value);

    /* Kind from the type name used in flags.txt ("Bool", "Int", "Float", "Enum"); KindCount if unknown. */
    Kind KindFromName(const char* name);

}
