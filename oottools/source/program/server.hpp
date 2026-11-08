#pragma once

#include "lib.hpp"

namespace oot {

    /* Presented frames since boot (main.cpp). */
    u64 GetFrame();

    namespace server {
        /* Called once per presented frame, never blocks waiting for a client. */
        void OnFrame();
        u16 Port();
        bool HasClient();
    }

}
