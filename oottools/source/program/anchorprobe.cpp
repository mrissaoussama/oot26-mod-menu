#include "lib.hpp"
#include "log.hpp"
#include "mem.hpp"
#include "game.hpp"
#include "anchorprobe.hpp"

/* Probe on the update of Link's ground component (main+0x3ae120(component, input, u64* flags)), which moves the
   remembered void point [component+0xBA0] towards a target. Logs the flag word it branches on (bits 4, 5, 6,
   39, 40, 41 among others), whether the point moved, the check-off bit [+0x37C] and the radius [+0xC64]. */
namespace oot::anchorprobe {

    namespace {
        constexpr u64 Update = 0x3ae120;
        State s_State;
        u64 s_LastFlags = ~0ull;
        bool s_LastMoved;
        bool s_LastOff;
        u32 s_Calls, s_Moves;
        u64 s_LastLogTick;

        const char* const Bits[64] = {
            "LadderUp", "Ladder", "Slip", "LadderSide", "Abyss", "NarrowPlace", "FlowFall", "InvalidateRestartPosForHorse",
            "NoPreventFall", "NoStick", "IndoorCamera", "IndoorWithWall", "IndoorWithRoof", "IndoorStatIgnore", "Wet",
            "EdgeOfTheWorld", "DisableRespawn", "DisableSurfaceVelocity", "DisableImpulse", "DontIgnoreInertiaForce",
            "DontGenerateNavMesh", "Unridable", "DisableContactExceptAlready", "ForbiddenGeneratingEnemy",
            "ForbiddenGeneratingEnemyLeeverBig", "ForbiddenGeneratingAnimal", "ForbiddenGeneratingInsect",
            "ForbiddenGeneratingFish", "ForbiddenGeneratingBird", "ForbiddenGeneratingMaterial", "NonEnemySearch",
            "IgnoredByNavMesh", "Spike_Y_Minus", "Invalid_00", "BakeInstanceID", "Fruit", "ForbiddenPlayerWaitNarrow",
            "Invalid_02", "CameraAtBlock", "IgnoreAttach", "Climb", "NoClamber", "JumpField", "DelayClamber", "StickHookshot",
            "CameraChange", "ForbiddenExclusionGuay", "GlassTruthPassThrough", "SlipWithoutHeavyBoot", "ThroughPlayerAttack",
            "HookshotEffective", "NoHandClamber", "Invalid_03", "CameraPassThroughWhenOccluded", "DisableCGOForNavMesh",
            "CameraPassThroughUnder", "Fountain", "Low2dVolume", "FallLiftedCucco", "WallWater",
            "ForbiddenAllIfPlayerContacting", "ForbiddenCreateDrop", "Filter_Air", "GlassTruthPassThroughFloor",
        };
    }

    HOOK_DEFINE_TRAMPOLINE(UpdateHook) {
        static u64 Callback(u64 self, u64 input, u64 flagsPtr, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7) {
            float before[3] = {};
            bool readable = mem::Accessible(self + 0xBA0, 0x5C0, Perm_R);
            if (readable) for (int i = 0; i < 3; i++) before[i] = *reinterpret_cast<const float*>(self + 0xBA0 + i * 4);
            u64 r = Orig(self, input, flagsPtr, a3, a4, a5, a6, a7);
            if (!readable) return r;
            s_Calls++;
            State st{};
            st.component = self;
            st.flags = mem::Accessible(flagsPtr, 8, Perm_R) ? *reinterpret_cast<const u64*>(flagsPtr) : 0;
            for (int i = 0; i < 3; i++) st.point[i] = *reinterpret_cast<const float*>(self + 0xBA0 + i * 4);
            st.moved = st.point[0] != before[0] || st.point[1] != before[1] || st.point[2] != before[2];
            st.checkOff = *reinterpret_cast<const u8*>(self + 0x37C) & 1;
            st.radius = *reinterpret_cast<const float*>(self + 0xC64);
            st.sideways = *reinterpret_cast<const float*>(self + 0x115C);
            s_State = st;
            if (st.moved) s_Moves++;
            u64 now = svcGetSystemTick();
            bool change = st.flags != s_LastFlags || st.moved != s_LastMoved || st.checkOff != s_LastOff;
            if (!change && now - s_LastLogTick < 19200000ull * 2) return r;
            s_LastFlags = st.flags; s_LastMoved = st.moved; s_LastOff = st.checkOff; s_LastLogTick = now;
            auto li = game::ReadLink();
            Line l; l << "[oottools] anchor " << (st.moved ? "UPDATE" : "frozen") << (st.checkOff ? " checkOFF" : "") << " link ";
            for (int i = 0; i < 3; i++) { l.Dec(s64((li.valid ? li.pos[i] : 0) * 100)); l << (i < 2 ? "," : ""); }
            l << " point ";
            for (int i = 0; i < 3; i++) { l.Dec(s64(st.point[i] * 100)); l << (i < 2 ? "," : ""); }
            l << " side "; l.Dec(s64(st.sideways * 100)); l << " r "; l.Dec(s64(st.radius * 100)); l << " flags "; l.Hex(st.flags);
            for (int b = 0; b < 64; b++) if (st.flags >> b & 1) l << " " << Bits[b];
            return r;
        }
    };

    void InstallHooks() { UpdateHook::InstallAtOffset(Update); }
    const State& Last() { return s_State; }
    u32 Calls() { return s_Calls; }
    u32 Moves() { return s_Moves; }
    const char* BitName(int b) { return b >= 0 && b < 64 ? Bits[b] : "?"; }

}
