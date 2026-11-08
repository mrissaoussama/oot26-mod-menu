#pragma once

#include "lib.hpp"

namespace oot::menu {

    /* Called once per presented frame, before the overlay copy. */
    void OnFrame();

    void Toggle();
    bool IsOpen();

}
