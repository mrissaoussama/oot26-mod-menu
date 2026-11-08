#pragma once

#include "lib.hpp"
#include <cstring>

namespace oot::mem {

    /* True if every byte of [addr, addr+size) is mapped with the given permission bits. */
    inline bool Accessible(u64 addr, u64 size, u32 perm) {
        if (!size || addr + size < addr) return false;
        u64 end = addr + size;
        while (addr < end) {
            MemoryInfo info{};
            u32 page = 0;
            if (R_FAILED(svcQueryMemory(&info, &page, addr))) return false;
            if (info.type == 0 || (info.perm & perm) != perm) return false;
            u64 next = info.addr + info.size;
            if (next <= addr) return false;
            addr = next;
        }
        return true;
    }

    template<typename T>
    inline bool Read(u64 addr, T& out) {
        if (!Accessible(addr, sizeof(T), Perm_R)) return false;
        memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
        return true;
    }

    inline u64 MainBase() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }

}
