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

    /* GameData String64 fields (PracticeROM: anchor DA89611D1F000000, first value at +0x207C, stride 0x108).
       Index 0x1F is the current map ("HyruleField_Child"), 0x22 the next map, 0x23 the spawn point. */
    constexpr int StrMap = 0x1F, StrNextMap = 0x22, StrSpawn = 0x23;
    bool GetString(int index, char* out, int max);
    bool SetString(int index, const char* value);

    /* Kind from the type name used in flags.txt ("Bool", "Int", "Float", "Enum"); KindCount if unknown. */
    Kind KindFromName(const char* name);

}
