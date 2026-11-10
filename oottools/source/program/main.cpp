#include "lib.hpp"
#include "log.hpp"
#include "pad.hpp"
#include "server.hpp"
#include "menu.hpp"
#include "overlay.hpp"
#include "control.hpp"
#include "freecam.hpp"
#include "collview.hpp"
#include "gear.hpp"
#include "abyss.hpp"
#include "anchorprobe.hpp"
#include "slingshot.hpp"
#include "lightreact.hpp"
#include <atomic>

extern "C" void* nvnBootstrapLoader(const char*);

namespace oot::probe { void Install(); }

namespace oot {

    namespace {

        std::atomic<u64> s_Frames{0};

    }

    bool StrEq(const char* a, const char* b) {
        while (*a && *a == *b) { a++; b++; }
        return *a == *b;
    }

    /* NVN: the game gets nvnDeviceGetProcAddress from nvnBootstrapLoader, then every other proc from it.
       Wrapping nvnQueuePresentTexture gives one call per presented frame. */
    using GetProcAddressFn = void* (*)(void* device, const char* name);
    using PresentFn = void (*)(void* queue, void* window, int index);
    GetProcAddressFn s_RealGetProcAddress;
    PresentFn s_RealPresent;

    void PresentHook(void* queue, void* window, int index) {
        s_Frames.fetch_add(1);
        pad::OnFrame();
        menu::OnFrame();
        collview::OnFrame();
        server::OnFrame();
        overlay::BeforePresent(queue, window, index);
        s_RealPresent(queue, window, index);
        control::AfterPresent();
    }

    void* GetProcAddressHook(void* device, const char* name) {
        void* real = s_RealGetProcAddress(device, name);
        overlay::NoteDevice(device);
        if (!name || !real) return real;
        if (StrEq(name, "nvnQueuePresentTexture")) {
            s_RealPresent = reinterpret_cast<PresentFn>(real);
            Line l; l << "[oottools] present hooked";
            return reinterpret_cast<void*>(PresentHook);
        }
        if (StrEq(name, "nvnDeviceGetProcAddress")) return reinterpret_cast<void*>(GetProcAddressHook);
        return overlay::InterceptProc(name, real);
    }

    u64 GetFrame() { return s_Frames.load(); }

}

HOOK_DEFINE_TRAMPOLINE(BootstrapHook) {
    static void* Callback(const char* name) {
        void* real = Orig(name);
        if (name && real && oot::StrEq(name, "nvnDeviceGetProcAddress")) {
            oot::s_RealGetProcAddress = reinterpret_cast<oot::GetProcAddressFn>(real);
            oot::overlay::SetGetProcAddress(oot::s_RealGetProcAddress);
            return reinterpret_cast<void*>(oot::GetProcAddressHook);
        }
        return real;
    }
};

extern "C" void exl_main(void* x0, void* x1) {
    { oot::Line l; l << "[oottools] loaded, main at "; l.Hex(exl::util::GetMainModuleInfo().m_Total.m_Start); }
    exl::hook::Initialize();
    oot::pad::InstallHooks();
    oot::freecam::InstallHooks();
    oot::gear::InstallHooks();
    oot::abyss::InstallHooks();
    oot::anchorprobe::InstallHooks();
    oot::slingshot::InstallHooks();
    oot::lightreact::InstallHooks();
    BootstrapHook::InstallAtFuncPtr(nvnBootstrapLoader);
    oot::probe::Install();
    { oot::Line l; l << "[oottools] hooks installed"; }
}

extern "C" NORETURN void exl_exception_entry() {
    EXL_ABORT("Default exception handler called!");
}
