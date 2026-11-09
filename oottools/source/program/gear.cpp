#include "gear.hpp"
#include "params.hpp"
#include "mem.hpp"
#include "log.hpp"
#include "menu.hpp"
#include <cstring>

namespace oot::gear {

    namespace {
        /* Link's movement object keeps the boot type that main+0x4b6eb0 derives every frame from the boots actor
           he wears: +0x28 (0 none, 1 heavy, 2 hover), +0x2C previous frame's. */
        constexpr u64 BootCheck = 0x4b6eb0;
        constexpr u64 MoveBootType = 0x28;
        constexpr u64 FloatOff = 0x2F8; /* PlayerGameParam: HoverBootsFloatingTime, then ...AfterJump (frames) */
        constexpr u64 GameFrameCounter = 0x4E84BA0;

        bool s_On;
        float s_Frames;
        u32 s_Frame;
        u32 s_LastPlayerFrame;
        char s_Status[96];

        struct SavedTimes { u64 block; float t[2]; };
        SavedTimes s_Times[8];
        int s_TimeCount;

        void SetStatus(const char* a) {
            int k = 0;
            for (; a[k] && k < 95; k++) s_Status[k] = a[k];
            s_Status[k] = 0;
        }

        void ApplyTimes() {
            float v = s_Frames > 0 ? s_Frames : 1.0e6f;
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
    }

    HOOK_DEFINE_TRAMPOLINE(BootCheckHook) {
        static void Callback(void* self) {
            Orig(self);
            u64 m = reinterpret_cast<u64>(self);
            if (s_On && mem::Accessible(m + MoveBootType, 8, Perm_Rw)) {
                reinterpret_cast<s32*>(m + MoveBootType)[0] = 2;
                reinterpret_cast<s32*>(m + MoveBootType)[1] = 2;
            }
            /* Link's update: the Link tools write here, before the physics step of this frame. */
            u32 gf = *reinterpret_cast<const u32*>(mem::MainBase() + GameFrameCounter);
            if (gf != s_LastPlayerFrame) { s_LastPlayerFrame = gf; menu::GameTick(); }
        }
    };

    void InstallHooks() { BootCheckHook::InstallAtOffset(BootCheck); }

    void SetHoverBoots(bool on) {
        s_On = on;
        params::Require();
        ApplyTimes();
        SetStatus(on ? (params::Count() ? "hover boots on" : "hover boots on (finding the float time parameters...)") : "hover boots off");
        Line l; l << "[oottools] hover boots " << (on ? "on" : "off");
    }

    bool HoverBoots() { return s_On; }
    void SetFloatFrames(float f) { s_Frames = f < 0 ? 0 : f; if (s_On) ApplyTimes(); }
    float FloatFrames() { return s_Frames; }
    const char* Status() { return s_Status; }
    void GameTick() {}

    void OnFrame() {
        s_Frame++;
        /* Parameter blocks come back with Link (age or map change), and may be found after the toggle. */
        if (s_On && (s_Frame % 30) == 0) ApplyTimes();
    }

}
