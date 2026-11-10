#include "lightreact.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::lightreact {

    namespace {
        constexpr u64 Pick = 0x3f5360;
        constexpr u64 FlagsLo = 0x140, FlagsLen = 0x30;
        constexpr u64 LightByte = 0x156, LightTrigByte = 0x166;

        bool s_Force;
        u32 s_Logged, s_Forced;
        u64 s_LastFlags;
        u8 s_Last[FlagsLen];

        bool LightActor(u64 ctx, u64* flags) {
            u64 param = 0;
            if (!mem::Read(ctx + 0x28, *flags) || !mem::Read(ctx + 0x60, param)) return false;
            if (!*flags || !param || !mem::Accessible(*flags + FlagsLo, FlagsLen, Perm_Rw) || !mem::Accessible(param + 0x288, 1, Perm_R)) return false;
            return *reinterpret_cast<const u8*>(param + 0x287) & 1;
        }
    }

    HOOK_DEFINE_TRAMPOLINE(PickHook) {
        static u64 Callback(u64 self, u64 ctx, u64 out, u64 a3) {
            u64 flags = 0;
            if (LightActor(ctx, &flags)) {
                u8* f = reinterpret_cast<u8*>(flags + FlagsLo);
                bool any = false;
                /* +0x140 holds a pointer; the hit flags start at +0x148. */
                for (u64 i = 8; i < FlagsLen; i++) if (f[i]) { any = true; break; }
                if (flags != s_LastFlags || memcmp(f, s_Last, FlagsLen)) {
                    s_LastFlags = flags;
                    memcpy(s_Last, f, FlagsLen);
                    if (any) {
                        s_Logged++;
                        u32 reaction = 0;
                        mem::Read(ctx + 0x68, reaction);
                        Line l; l << "[oottools] light react: flags "; l.Hex(flags) << " reaction "; l.Hex(reaction) << " bytes+140 ";
                        l.Bytes(f, FlagsLen);
                    }
                }
                if (s_Force && any && !(f[LightByte - FlagsLo] & 1)) {
                    f[LightByte - FlagsLo] |= 1;
                    f[LightTrigByte - FlagsLo] |= 1;
                    s_Forced++;
                    Line l; l << "[oottools] light react: forced light arrow bits";
                }
            }
            return Orig(self, ctx, out, a3);
        }
    };

    void InstallHooks() { PickHook::InstallAtOffset(Pick); }
    void SetForce(bool on) { s_Force = on; }
    bool Force() { return s_Force; }
    u32 Logged() { return s_Logged; }
    u32 Forced() { return s_Forced; }

}
