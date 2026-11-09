#include "gear.hpp"
#include "params.hpp"
#include "gamedata.hpp"
#include "game.hpp"
#include "spawn.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::gear {

    namespace {
        constexpr u64 VtEquip = 0x4B49698, VtOwner = 0x4BDFE68;
        /* Link's movement object keeps the boot type main+0x4b6eb0 derives from the boots actor he wears:
           +0x28 (0 none, 1 heavy, 2 hover), +0x2C previous. Found by its vtable and Link's actor at +0x110. */
        constexpr u64 VtMove = 0x498C2C0, MoveLink = 0x110, MoveBootType = 0x28;
        u64 s_Move;
        constexpr u64 OwnerOfLink = 0x18, CompInOwner = 0x470;
        constexpr u64 ReapplyGear = 0xf201b0;
        constexpr int StrBoots = 0x12;
        constexpr const char* HoverBootsName = "Armor_Adult_HoverBoot";
        constexpr u64 FloatOff = 0x2F8, FloatAfterJumpOff = 0x2FC;

        bool s_On;
        float s_Frames;
        char s_SavedBoots[64];
        bool s_Saved;
        u64 s_Comp, s_Owner;
        bool s_Pending; /* waiting for the owner to be found before applying */
        u32 s_Frame;
        char s_Status[96];

        struct SavedTimes { u64 block; float t[2]; };
        SavedTimes s_Times[8];
        int s_TimeCount;

        struct Scan { bool active; u64 addr, regionEnd; bool second; } s_Scan;
        constexpr u64 Lo = 0x2000000000, Hi = 0x2400000000;

        void SetStatus(const char* a) {
            int k = 0;
            for (; a[k] && k < 95; k++) s_Status[k] = a[k];
            s_Status[k] = 0;
        }

        bool CompValid(u64 c, u64 link) {
            u64 vt = 0, o = 0;
            return c && mem::Read(c, vt) && vt == mem::MainBase() + VtEquip && mem::Read(c + OwnerOfLink, o) && o == link;
        }

        bool OwnerValid(u64 o, u64 c) {
            u64 vt = 0, x = 0;
            return o && mem::Read(o, vt) && vt == mem::MainBase() + VtOwner && mem::Read(o + CompInOwner, x) && x == c;
        }

        /* First pass finds the component (vtable + Link), second pass the owner (vtable + component). */
        void Step(u64 budget) {
            u64 link = game::FindLinkObj();
            if (!link) return;
            u64 m = mem::MainBase();
            while (budget && s_Scan.active) {
                if (s_Scan.addr >= Hi) {
                    if (!s_Scan.second && s_Comp) { s_Scan.second = true; s_Scan.addr = Lo; s_Scan.regionEnd = 0; continue; }
                    s_Scan.active = false;
                    break;
                }
                if (s_Scan.addr >= s_Scan.regionEnd) {
                    MemoryInfo info{};
                    u32 page = 0;
                    if (R_FAILED(svcQueryMemory(&info, &page, s_Scan.addr)) || info.addr + info.size <= s_Scan.addr) { s_Scan.addr = Hi; continue; }
                    s_Scan.regionEnd = info.addr + info.size < Hi ? info.addr + info.size : Hi;
                    if (info.type == 0 || (info.perm & Perm_Rw) != Perm_Rw) { s_Scan.addr = s_Scan.regionEnd; continue; }
                }
                u64 a = (s_Scan.addr + 7) & ~7ull;
                u64 stop = s_Scan.regionEnd < a + budget ? s_Scan.regionEnd : a + budget;
                u64 want = m + (s_Scan.second ? VtOwner : VtEquip), move = m + VtMove;
                for (; a + 8 <= stop; a += 8) {
                    u64 v = *reinterpret_cast<const u64*>(a);
                    if (s_Scan.second && v == move && !s_Move && mem::Accessible(a + MoveLink, 8, Perm_R) &&
                        *reinterpret_cast<const u64*>(a + MoveLink) == link) { s_Move = a; if (s_Owner) { s_Scan.active = false; break; } continue; }
                    if (v != want) continue;
                    if (!s_Scan.second && CompValid(a, link)) { s_Comp = a; a = Hi; break; }
                    if (s_Scan.second && OwnerValid(a, s_Comp)) { s_Owner = a; if (s_Move) { s_Scan.active = false; break; } }
                }
                u64 done = a > s_Scan.addr ? a - s_Scan.addr : 8;
                budget = budget > done ? budget - done : 0;
                s_Scan.addr = a >= s_Scan.regionEnd ? (a >= Hi ? Hi : s_Scan.regionEnd) : a;
            }
            if (!s_Scan.active) {
                Line l; l << "[oottools] gear: component "; l.Hex(s_Comp) << " owner "; l.Hex(s_Owner) << " movement "; l.Hex(s_Move);
            }
        }

        void ApplyTimes() {
            float v = s_On ? (s_Frames > 0 ? s_Frames : 1.0e6f) : 0;
            for (int i = 0; i < params::Count(); i++) {
                u64 b = params::Block(i);
                if (!b) continue;
                int k = 0;
                while (k < s_TimeCount && s_Times[k].block != b) k++;
                if (k == s_TimeCount && s_TimeCount < 8) {
                    s_Times[k].block = b;
                    memcpy(s_Times[k].t, reinterpret_cast<const void*>(b + FloatOff), 8);
                    s_TimeCount++;
                }
                auto t = reinterpret_cast<float*>(b + FloatOff);
                if (s_On) { t[0] = v; t[1] = v; }
                else if (k < s_TimeCount) { t[0] = s_Times[k].t[0]; t[1] = s_Times[k].t[1]; }
            }
            if (!s_On) s_TimeCount = 0;
        }

        void Apply() {
            if (s_On) {
                if (!s_Saved) { gamedata::GetString(StrBoots, s_SavedBoots, sizeof(s_SavedBoots)); s_Saved = true; }
                /* Owning them matters too (PouchData.Armor_Adult_HoverBoot.StockNum, IsGet): give them through the
                   game's pouch code with IsEquipDirect, the way a chest does, then re-apply the gear. */
                spawn::Give(HoverBootsName, true);
                gamedata::SetString(StrBoots, HoverBootsName);
            } else if (s_Saved) {
                gamedata::SetString(StrBoots, s_SavedBoots);
                s_Saved = false;
            }
            ApplyTimes();
            spawn::Call(ReapplyGear, s_Owner, 0);
            SetStatus(s_On ? "hover boots on" : "hover boots off");
        }
    }

    void SetHoverBoots(bool on) {
        if (on == s_On && !s_Pending) return;
        s_On = on;
        params::Require();
        u64 link = game::FindLinkObj();
        if (!OwnerValid(s_Owner, s_Comp) || !CompValid(s_Comp, link)) {
            s_Comp = s_Owner = s_Move = 0;
            s_Scan = {true, Lo, 0, false};
            s_Pending = true;
            SetStatus("finding Link's equipment...");
            return;
        }
        Apply();
    }

    bool HoverBoots() { return s_On; }

    void GameTick() {
        if (!s_On || !s_Move) return;
        u64 vt = 0, l = 0;
        if (!mem::Read(s_Move, vt) || vt != mem::MainBase() + VtMove || !mem::Read(s_Move + MoveLink, l) || l != game::FindLinkObj()) { s_Move = 0; return; }
        *reinterpret_cast<s32*>(s_Move + MoveBootType) = 2;
    }
    void SetFloatFrames(float f) { s_Frames = f < 0 ? 0 : f; if (s_On) ApplyTimes(); }
    float FloatFrames() { return s_Frames; }
    const char* Status() { return s_Status; }

    void OnFrame() {
        s_Frame++;
        if (s_Scan.active) { Step(64ull << 20); return; }
        if (s_Pending) {
            s_Pending = false;
            if (s_Owner) Apply();
            else SetStatus("Link's equipment not found");
            return;
        }
        /* Parameter blocks come back with Link (age or map change). */
        if (s_On && (s_Frame % 60) == 0) ApplyTimes();
    }

}
