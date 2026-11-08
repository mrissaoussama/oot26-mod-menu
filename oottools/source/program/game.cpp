#include "game.hpp"
#include "mem.hpp"

namespace oot::game {

    namespace {
        struct PtrPath { u64 global; u64 field; };
        constexpr PtrPath LinkObjPaths[] = {
            {0x4E371D0, 0x480}, {0x4E94858, 0x2E0}, {0x4E935B8, 0xEF8}, {0x4E94860, 0x328}, {0x4E94368, 0xD70},
        };
    }

    u64 FindLinkObj() {
        u64 m = mem::MainBase();
        for (auto& p : LinkObjPaths) {
            u64 st = 0, obj = 0, vt = 0;
            if (!mem::Read(m + p.global, st) || !st) continue;
            if (!mem::Read(st + p.field, obj) || !obj) continue;
            if (mem::Read(obj, vt) && vt == m + VtLinkObj) return obj;
        }
        return 0;
    }

    LinkInfo ReadLink() {
        LinkInfo info{};
        u64 obj = FindLinkObj();
        if (obj && mem::Accessible(obj, 0x4B0, Perm_R)) {
            info.valid = true;
            info.obj = obj;
            memcpy(info.pos, reinterpret_cast<const void*>(obj + 0x31C), sizeof(info.pos));
            memcpy(info.vel, reinterpret_cast<const void*>(obj + 0x388), sizeof(info.vel));
            info.stateBits = *reinterpret_cast<const u8*>(obj + 0x4AA);
        }
        u64 g = 0, q = 0;
        if (mem::Read(mem::MainBase() + DisplayPosPtr, g) && g && mem::Read(g, q) && q && mem::Accessible(q + 0x29C, 12, Perm_R))
            memcpy(info.display, reinterpret_cast<const void*>(q + 0x29C), sizeof(info.display));
        return info;
    }

}
