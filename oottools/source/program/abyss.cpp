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
        u64 s_Player; /* Link's player object, seen by the abyss decision each frame */
        float s_LastPoint[3];
        u32 s_Frozen = 0xFFFF;
        float s_Trail[TrailMax][3];
        int s_TrailHead, s_TrailCount;
    }

    HOOK_DEFINE_TRAMPOLINE(DecideHook) {
        static void Callback(void* self) {
            u64 p = reinterpret_cast<u64>(self);
            s_Player = p;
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

    u64 Component() {
        u64 a = 0, b = 0, c = 0;
        if (!s_Player || !mem::Read(s_Player + 0x18, a) || !mem::Read(a + 0x270, b) || !mem::Read(b + 0x460, c)) return 0;
        return c;
    }

    bool GetAnchor(Anchor* out) {
        *out = Anchor{};
        u64 a = 0, b = 0, c = 0;
        if (!s_Player || !mem::Read(s_Player + 0x18, a) || !mem::Read(a + 0x270, b) || !mem::Read(b + 0x460, c) ||
            !mem::Accessible(c + 0xBA0, 0x5C0, Perm_R))
            return false;
        auto f = [&](u64 off) { return *reinterpret_cast<const float*>(c + off); };
        out->valid = *reinterpret_cast<const u8*>(c + 0xBBC) & 1;
        for (int i = 0; i < 3; i++) out->point[i] = f(0xBA0 + i * 4);
        out->distance3d = f(0x1158);
        out->sideways = f(0x115C);
        out->skip37c = *reinterpret_cast<const u8*>(c + 0x37C) & 1;
        if (mem::Accessible(s_Player + 0x7E8, 4, Perm_R)) out->state7e8 = *reinterpret_cast<const s32*>(s_Player + 0x7E8);
        if (mem::Accessible(s_Player + 0x1C54, 1, Perm_R)) out->skip1c54 = *reinterpret_cast<const u8*>(s_Player + 0x1C54) & 1;
        return true;
    }
    void Track() {
        Anchor an;
        if (!GetAnchor(&an) || !an.valid) { if (s_Frozen < 0xFFFF) s_Frozen++; return; }
        bool moved = false;
        for (int i = 0; i < 3; i++) if (an.point[i] != s_LastPoint[i]) moved = true;
        if (!moved) { if (s_Frozen < 0xFFFF) s_Frozen++; return; }
        s_Frozen = 0;
        for (int i = 0; i < 3; i++) s_LastPoint[i] = an.point[i];
        /* Trail: keep points at least 0.5 apart. */
        if (s_TrailCount) {
            const float* l = s_Trail[(s_TrailHead + TrailMax - 1) % TrailMax];
            float dx = l[0] - an.point[0], dy = l[1] - an.point[1], dz = l[2] - an.point[2];
            if (dx * dx + dy * dy + dz * dz < 0.25f) return;
        }
        for (int i = 0; i < 3; i++) s_Trail[s_TrailHead][i] = an.point[i];
        s_TrailHead = (s_TrailHead + 1) % TrailMax;
        if (s_TrailCount < TrailMax) s_TrailCount++;
    }

    u32 FramesFrozen() { return s_Frozen; }

    int Trail(float (*out)[3], int max) {
        int n = s_TrailCount < max ? s_TrailCount : max;
        for (int k = 0; k < n; k++) {
            const float* p = s_Trail[(s_TrailHead + TrailMax - 1 - k) % TrailMax];
            for (int i = 0; i < 3; i++) out[k][i] = p[i];
        }
        return n;
    }

    const Event& Last() { return s_Last; }
    u32 Count() { return s_Count; }
    u32 Blocked() { return s_Blocked; }

}
