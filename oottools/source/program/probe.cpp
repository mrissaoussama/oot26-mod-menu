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

    namespace {
        /* Return addresses up the frame-pointer chain, as main offsets. */
        void Backtrace(Line& l, u64 fp) {
            u64 m = mem::MainBase();
            for (int i = 0; i < 10 && fp; i++) {
                if (!mem::Accessible(fp, 16, Perm_R)) break;
                u64 next = *reinterpret_cast<const u64*>(fp), lr = *reinterpret_cast<const u64*>(fp + 8);
                lr &= 0x0000FFFFFFFFFFFFull;
                l << " ";
                if (lr >= m && lr < m + 0x6000000) { l << "main+"; l.Hex(lr - m); } else l.Hex(lr);
                if (next <= fp) break;
                fp = next;
            }
        }

        void LogAbyss(const char* which, u64 self) {
            u64 m = mem::MainBase();
            Line l; l << "[oottools] void-out " << which << " this "; l.Hex(self) << " from main+";
            l.Hex((reinterpret_cast<u64>(__builtin_return_address(0)) & 0x0000FFFFFFFFFFFFull) - m) << " chain";
            Backtrace(l, reinterpret_cast<u64>(__builtin_frame_address(0)));
        }
    }

    /* Code that starts the DmF_SY_FallDown (void-out) event. Logged with the call chain so the check that
       decided the void-out can be found. */
    HOOK_DEFINE_TRAMPOLINE(FallDownA) {
        static u64 Callback(u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7) {
            static u32 n; if (n++ < 12 || (n % 600) == 0) LogAbyss("A(27fe4d0)", a0);
            return Orig(a0, a1, a2, a3, a4, a5, a6, a7);
        }
    };
    HOOK_DEFINE_TRAMPOLINE(FallDownB) {
        static u64 Callback(u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7) {
            static u32 n; if (n++ < 12 || (n % 600) == 0) LogAbyss("B(32af320)", a0);
            return Orig(a0, a1, a2, a3, a4, a5, a6, a7);
        }
    };

    void Install() {
        CreateRequestHook::InstallAtOffset(0x2c2b220);
        FallDownA::InstallAtOffset(0x27fe4d0);
        FallDownB::InstallAtOffset(0x32af320);
    }

}
