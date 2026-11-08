#pragma once

#include "lib.hpp"

/* Custom memory watches from sd:/oottools/watches.txt, one per line:
       name type expression
   type: u8 u16 u32 s32 u64 f32 f64 hex
   expression: terms joined by +, a term is main, a hex number, or [expression] (read a pointer)
   example: link_y f32 [[main+0x4C7E740]]+0x2A0 */
namespace oot::watches {

    constexpr int Max = 12;

    /* Reloads the file. Returns the number of watches or -1 when the file is missing. */
    int Reload();
    int Count();
    /* Formats watch i as "name  value" into out. */
    void Format(int i, char* out, int size);

}
