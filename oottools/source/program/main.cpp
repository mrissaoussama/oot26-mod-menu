#include "lib.hpp"

/* Phase 0: prove the module loads and the input hooks fire, without changing game behaviour. */

namespace nn::hid {
    struct NpadFullKeyState;
    struct NpadHandheldState;
    struct NpadJoyDualState;
    int GetNpadStates(NpadFullKeyState*, int, const unsigned int&);
    int GetNpadStates(NpadHandheldState*, int, const unsigned int&);
    int GetNpadStates(NpadJoyDualState*, int, const unsigned int&);
}

namespace {

    void Log(const char* s) {
        u64 n = 0;
        while (s[n]) n++;
        svcOutputDebugString(s, n);
    }

    void LogCount(const char* prefix, u64 value) {
        char buf[96];
        u64 n = 0;
        while (prefix[n] && n < 64) { buf[n] = prefix[n]; n++; }
        char digits[24];
        int d = 0;
        do { digits[d++] = '0' + value % 10; value /= 10; } while (value && d < 20);
        while (d) buf[n++] = digits[--d];
        buf[n] = 0;
        Log(buf);
    }

    u64 s_FullKeyCalls, s_HandheldCalls, s_JoyDualCalls;

    void Count(u64& calls, const char* name) {
        if (calls == 0) LogCount(name, 0);
        calls++;
        if (calls % 600 == 0) LogCount(name, calls);
    }

}

HOOK_DEFINE_TRAMPOLINE(FullKeyHook) {
    static int Callback(nn::hid::NpadFullKeyState* out, int count, const unsigned int& id) {
        Count(s_FullKeyCalls, "[oottools] GetNpadStates(FullKey) calls=");
        return Orig(out, count, id);
    }
};

HOOK_DEFINE_TRAMPOLINE(HandheldHook) {
    static int Callback(nn::hid::NpadHandheldState* out, int count, const unsigned int& id) {
        Count(s_HandheldCalls, "[oottools] GetNpadStates(Handheld) calls=");
        return Orig(out, count, id);
    }
};

HOOK_DEFINE_TRAMPOLINE(JoyDualHook) {
    static int Callback(nn::hid::NpadJoyDualState* out, int count, const unsigned int& id) {
        Count(s_JoyDualCalls, "[oottools] GetNpadStates(JoyDual) calls=");
        return Orig(out, count, id);
    }
};

extern "C" void exl_main(void* x0, void* x1) {
    Log("[oottools] exl_main: module loaded");
    exl::hook::Initialize();

    FullKeyHook::InstallAtFuncPtr(static_cast<int (*)(nn::hid::NpadFullKeyState*, int, const unsigned int&)>(nn::hid::GetNpadStates));
    HandheldHook::InstallAtFuncPtr(static_cast<int (*)(nn::hid::NpadHandheldState*, int, const unsigned int&)>(nn::hid::GetNpadStates));
    JoyDualHook::InstallAtFuncPtr(static_cast<int (*)(nn::hid::NpadJoyDualState*, int, const unsigned int&)>(nn::hid::GetNpadStates));

    Log("[oottools] hooks installed");
}

extern "C" NORETURN void exl_exception_entry() {
    EXL_ABORT("Default exception handler called!");
}
