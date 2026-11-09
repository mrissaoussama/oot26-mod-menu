#include "control.hpp"
#include "pad.hpp"
#include "server.hpp"
#include "log.hpp"
#include <atomic>

namespace oot::control {

    namespace {
        std::atomic<bool> s_Paused{false};
        std::atomic<u32> s_Steps{0};
        u64 s_PrevButtons;


        bool Edge(u64 now, u64 prev, u64 combo) { return (now & combo) == combo && (prev & combo) != combo; }
    }

    void SetPaused(bool paused) {
        s_Paused.store(paused);
        s_Steps.store(0);
        Line l; l << "[oottools] " << (paused ? "paused" : "unpaused");
    }

    bool Paused() { return s_Paused.load(); }

    void Step(u32 frames) {
        s_Steps.fetch_add(frames);
        s_Paused.store(true);
        Line l; l << "[oottools] step "; l.Dec(frames);
    }

    void CheckCombos(u64 now, u64 prev) {
        u64 hold = pad::ComboHold();
        if (Edge(now, prev, hold | pad::Up)) SetPaused(!s_Paused.load());
        else if (Edge(now, prev, hold | pad::Right)) Step(1);
    }

    void AfterPresent() {
        if (!s_Paused.load()) return;
        if (u32 steps = s_Steps.load()) { s_Steps.store(steps - 1); return; }
        s_PrevButtons = pad::LatestReal().buttons;
        while (s_Paused.load() && s_Steps.load() == 0) {
            svcSleepThread(4'000'000);
            pad::PollNow();
            u64 now = pad::LatestReal().buttons;
            CheckCombos(now, s_PrevButtons);
            s_PrevButtons = now;
            server::OnFrame();
        }
        /* A step that ended the wait lets exactly this frame through. */
        if (u32 steps = s_Steps.load()) s_Steps.store(steps - 1);
    }

}
