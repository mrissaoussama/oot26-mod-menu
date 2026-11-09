#include "lib.hpp"
#include "log.hpp"
#include "mem.hpp"
#include "game.hpp"
#include "abyss.hpp"
#include "anchorprobe.hpp"

/* Probe on main+0x38aef0(component): each call casts 7 of 64 rays (a sphere around Link, length 5000) and moves
   the void point [+0xBA0] to a hit nearer in 3D than the current point. Records whether it moved, the
   distances and the attribute of the hit; logs on change or every 2 s. Only Link's component is recorded. */
namespace oot::anchorprobe {

    namespace {
        constexpr u64 Update = 0x38aef0;
        State s_State;
        bool s_LastMoved = true;
        u64 s_LastLogTick;
        u32 s_Calls, s_Moves;
    }

    HOOK_DEFINE_TRAMPOLINE(UpdateHook) {
        static void Callback(u64 self) {
            u64 link = abyss::Component();
            if (self != link || !mem::Accessible(self + 0xA8, 0x10C0, Perm_R)) { Orig(self); return; }
            auto f = [&](u64 off) { return *reinterpret_cast<const float*>(self + off); };
            float before[3];
            for (int i = 0; i < 3; i++) before[i] = f(0xBA0 + i * 4);
            Orig(self);
            s_Calls++;
            State st{};
            st.component = self;
            for (int i = 0; i < 3; i++) st.point[i] = f(0xBA0 + i * 4);
            st.moved = st.point[0] != before[0] || st.point[1] != before[1] || st.point[2] != before[2];
            st.sideways = f(0x115C);
            st.distance = f(0x1158);
            st.hitAttr = *reinterpret_cast<const u32*>(self + 0xD48);
            st.phase = *reinterpret_cast<const u32*>(self + 0x1160);
            st.valid = *reinterpret_cast<const u8*>(self + 0xBBC) & 1;
            st.checkOff = *reinterpret_cast<const u8*>(self + 0x37C) & 1;
            st.reset = (*reinterpret_cast<const u32*>(self + 0xA8) >> 15) & 1;
            s_State = st;
            if (st.moved) s_Moves++;
            u64 now = svcGetSystemTick();
            if (st.moved == s_LastMoved && now - s_LastLogTick < 19200000ull * 2) return;
            s_LastMoved = st.moved; s_LastLogTick = now;
            auto li = game::ReadLink();
            Line l; l << "[oottools] void point " << (st.moved ? "UPDATE" : "kept") << (st.valid ? "" : " invalid")
                      << (st.reset ? " reset" : "") << (st.checkOff ? " checkOFF" : "") << " link ";
            for (int i = 0; i < 3; i++) { l.Dec(s64((li.valid ? li.pos[i] : 0) * 100)); l << (i < 2 ? "," : ""); }
            l << " point ";
            for (int i = 0; i < 3; i++) { l.Dec(s64(st.point[i] * 100)); l << (i < 2 ? "," : ""); }
            l << " side "; l.Dec(s64(st.sideways * 100)); l << " d3 "; l.Dec(s64(st.distance * 100));
            l << " attr "; l.Hex(st.hitAttr);
        }
    };

    void InstallHooks() { UpdateHook::InstallAtOffset(Update); }
    const State& Last() { return s_State; }
    u32 Calls() { return s_Calls; }
    u32 Moves() { return s_Moves; }

}
