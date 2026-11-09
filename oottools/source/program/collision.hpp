#pragma once

#include "lib.hpp"

/* Runtime compound instance records (viewer: static_instances / shrink). 64 bytes: quaternion, translation,
   state u32 at +28 (bit 0x20) with 0xFFFF at +30, scale at +32. Scaling a record to ~0 switches that
   collision piece off; writing the old scale back restores it. */
namespace oot::collision {

    constexpr int MaxRecords = 512;

    struct Piece {
        u64 rec;
        float pos[3];
        float dist;
        bool disabled;
    };

    /* Background scan for records within radius of Link (a slice per frame). */
    void StartScan(float radius);
    void Step(u64 budget);
    /* Stops a running scan; records found so far stay listed. */
    void StopScan();
    int ScanPercent();

    int Nearest(Piece* out, int max);
    bool Toggle(u64 rec);
    int DisableWithin(float radius);
    int RestoreAll();

}
