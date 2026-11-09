#pragma once

#include "lib.hpp"

/* Long lists in the menu (actors, spawner, flags): pages, first/last, text filter with an on-screen
   character picker, category filters. */
namespace oot::lists {

    enum class Kind { Actors, Spawner, Flags, Travel };

    void Enter(Kind k);
    /* Handles the input for the page. Returns false when the page should be left (B with no picker open). */
    bool Input(Kind k, u64 now, u64 prev);
    /* Draws the page from the given row; status line text is returned through Status(). */
    void Draw(Kind k, int row);
    const char* Status();

}
