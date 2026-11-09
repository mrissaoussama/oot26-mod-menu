#include "lib.hpp"
#include "log.hpp"
#include "mem.hpp"

/* Logging probe on the actor create request (main+0x2c2b220), called after the
   "createActorAndConnectSync" label. Logs the first calls so the argument layout can be read.
   The real function is called first, before any of our code can touch floating point registers. */
namespace oot::probe {

    namespace {
        int s_Logged;

        void Describe(Line& l, u64 v) {
            l.Hex(v);
            /* Pointer to text, or pointer to a pointer to text (sead::SafeString). */
            for (int depth = 0; depth < 2; depth++) {
                if (v < 0x1000000 || !mem::Accessible(v, 16, Perm_R)) return;
                auto c = reinterpret_cast<const char*>(v);
                int n = 0;
                while (n < 40 && c[n] >= 0x20 && c[n] < 0x7f) n++;
                if (n >= 4 && (c[n] == 0 || n == 40)) {
                    char buf[44];
                    for (int i = 0; i < n; i++) buf[i] = c[i];
                    buf[n] = 0;
                    l << "\"" << buf << "\"";
                    return;
                }
                v = *reinterpret_cast<const u64*>(v);
            }
        }
    }

    HOOK_DEFINE_TRAMPOLINE(CreateRequestHook) {
        static u64 Callback(u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7,
                            u64 s0, u64 s1, u64 s2, u64 s3, u64 s4, u64 s5, u64 s6, u64 s7) {
            u64 r = Orig(a0, a1, a2, a3, a4, a5, a6, a7, s0, s1, s2, s3, s4, s5, s6, s7);
            if (s_Logged < 40) {
                s_Logged++;
                u64 m = mem::MainBase();
                u64 regs[8] = {a0, a1, a2, a3, a4, a5, a6, a7};
                u64 stack[8] = {s0, s1, s2, s3, s4, s5, s6, s7};
                {
                    Line l; l << "[oottools] create#"; l.Dec(s_Logged) << " ret "; l.Hex(r) << " lr main+";
                    l.Hex(reinterpret_cast<u64>(__builtin_return_address(0)) - m);
                }
                for (int i = 0; i < 8; i++) {
                    Line l; l << "[oottools]   x"; l.Dec(i) << " "; Describe(l, regs[i]);
                    l << "   sp+"; l.Hex(i * 8) << " "; Describe(l, stack[i]);
                }
            }
            return r;
        }
    };

    /* main+0xf220: 4 register arguments, 103 callers, also used next to the "ActorMgr" label at main+0x372c44. */
    HOOK_DEFINE_TRAMPOLINE(RequestHook) {
        static u64 Callback(u64 a0, u64 a1, u64 a2, u64 a3) {
            u64 r = Orig(a0, a1, a2, a3);
            static int s_Count;
            if (s_Count < 60) {
                s_Count++;
                u64 m = mem::MainBase();
                Line l; l << "[oottools] req#"; l.Dec(s_Count) << " lr main+"; l.Hex(reinterpret_cast<u64>(__builtin_return_address(0)) - m);
                l << " ret "; l.Hex(r);
                u64 regs[4] = {a0, a1, a2, a3};
                for (int i = 0; i < 4; i++) { l << " x"; l.Dec(i) << "="; Describe(l, regs[i]); }
            }
            return r;
        }
    };

    void Install() {
        CreateRequestHook::InstallAtOffset(0x2c2b220);
        RequestHook::InstallAtOffset(0xf220);
    }

}
