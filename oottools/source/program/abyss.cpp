#include "lib.hpp"
#include "log.hpp"
#include "mem.hpp"
#include "game.hpp"
#include "params.hpp"
#include "abyss.hpp"

/* Link's abyss (void-out) decision, main+0x82c510(this). It is the only code that sets the abyss state
   [this+0x191C] to a non-zero type, which makes the reaction scheduler pick PreAbyss (DmF_SY_FallDown):
     1 normal, 3 when [this+0x16A0] passes a parameter (fall measure, main+0xe13f70), 4/5/8/9 from the flag
     bits 3..6 of [this+0x28], 7 from bit 7 of [this+0x13D0].
   Inputs seen in the code: [this+0x13E8] bit 4, [this+0x28] bit 2, [this+0x13D2] & 0x208, the float at
   [this+0x16A0], and main+0x82c710 (an "over an abyss" test on [this+0x18]+0x140). */
namespace oot::abyss {

    namespace {
        constexpr u64 Decide = 0x82c510;
        constexpr u64 State = 0x191C;
        Event s_Last;
        u32 s_Count;
        u32 s_Blocked;
    }

    HOOK_DEFINE_TRAMPOLINE(DecideHook) {
        static void Callback(void* self) {
            u64 p = reinterpret_cast<u64>(self);
            s32 before = *reinterpret_cast<const s32*>(p + State);
            Orig(self);
            s32 after = *reinterpret_cast<const s32*>(p + State);
            if (after == before || after == 0) return;
            auto li = game::ReadLink();
            Event e{};
            e.type = after;
            if (li.valid) for (int i = 0; i < 3; i++) e.pos[i] = li.pos[i];
            e.fallMeasure = *reinterpret_cast<const float*>(p + 0x16A0);
            e.flags28 = *reinterpret_cast<const u32*>(p + 0x28);
            e.flags13d0 = *reinterpret_cast<const u32*>(p + 0x13D0);
            e.flags13e8 = *reinterpret_cast<const u32*>(p + 0x13E8);
            e.blocked = params::NoVoid();
            s_Last = e;
            s_Count++;
            if (e.blocked) {
                *reinterpret_cast<s32*>(p + State) = before;
                s_Blocked++;
            }
            Line l; l << "[oottools] abyss type "; l.Dec(after) << (e.blocked ? " BLOCKED" : "") << " at ";
            for (int i = 0; i < 3; i++) { l.Dec(s64(e.pos[i] * 100)); l << (i < 2 ? "," : ""); }
            l << " (x100) fall "; l.Dec(s64(e.fallMeasure * 1000)); l << "/1000 f28 "; l.Hex(e.flags28) << " f13d0 "; l.Hex(e.flags13d0);
            l << " f13e8 "; l.Hex(e.flags13e8) << " this "; l.Hex(p);
        }
    };

    void InstallHooks() { DecideHook::InstallAtOffset(Decide); }
    const Event& Last() { return s_Last; }
    u32 Count() { return s_Count; }
    u32 Blocked() { return s_Blocked; }

}
