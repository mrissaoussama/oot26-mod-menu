#pragma once

#include "lib.hpp"

/* SD card files under sd:/oottools. The card is mounted on first use only, because mounting goes
   through the game's fs allocator. */
namespace oot::sdfs {

    constexpr const char* TasDir = "sd:/oottools/tas";

    bool Ready();
    /* Reads a whole file into buf. Returns bytes read or -1. */
    s64 ReadAll(const char* path, void* buf, u64 size);
    /* Reads size bytes at offset. Returns bytes read or -1. */
    s64 ReadAt(const char* path, u64 offset, void* buf, u64 size);
    /* Creates or replaces a file. */
    bool WriteAll(const char* path, const void* data, u64 size);
    /* Lists file names in a directory (names copied into out[i], up to max). Returns count or -1. */
    int List(const char* dir, char (*out)[64], int max);
    bool Exists(const char* path);

}
