#include "slingshot.hpp"
#include "gamedata.hpp"
#include "mem.hpp"
#include "log.hpp"
#include "lib.hpp"
#include <lib/patch/code_patcher.hpp>
#include <cstring>

namespace oot::slingshot {

    namespace {
        constexpr u64 Lo = 0x1000000000, Hi = 0x1800000000;
        constexpr u64 Budget = 32ull << 20;
        constexpr u64 AttackEntryVt = 0x4B73128;
        constexpr int StrEquipArrow = 0x11;
        constexpr const char Seed[] = "Work/Actor/Shootable_DekuSeed.engine__actor__ActorParam.gyml";
        constexpr const char Arrow[] = "Work/Actor/NormalArrow.engine__actor__ActorParam.gyml";
        constexpr const char Tail[] = "Shootable_DekuSeed.engine__actor__ActorParam.gyml";
        constexpr int SeedLen = sizeof(Seed);  /* with the terminator */
        constexpr int MaxPaths = 8, MaxEntries = 4;
        /* main+0x2e001a0 fills the settings of a shot; at +0x37c it reads the shooter's arrow type
           ([[[x20+0x18]+0x270]+0x358]+0x804, types 1/2/6 need magic) into w20 and stores it as ShootableArrow_ArrowType.
           Replaced by mov w20, #6 (Light) while on. */
        constexpr u64 ArrowTypeLoad = 0x2e0051c;
        constexpr u32 LoadInst = 0xB9480514;   /* ldr w20, [x8, #0x804] */
        constexpr u32 LightInst = 0x528000D4;  /* mov w20, #6 */

        struct Entry { u64 addr; u8 orig[0x108]; };

        bool s_On;
        struct { bool active; u64 addr, regionEnd; bool ok; } s_Scan;
        u64 s_Paths[MaxPaths];
        int s_PathCount;
        Entry s_Entries[MaxEntries];
        int s_EntryCount;
        char s_OldArrow[64];
        bool s_HaveOldArrow;
        u32 s_Frame;

        template<typename T> T& At(u64 a) { return *reinterpret_cast<T*>(a); }

        /* A path in one of the three files: the key name sits in the same string table, before it. */
        bool InParamFile(u64 str, u64 regionStart) {
            u64 from = str - 0x300 < regionStart ? regionStart : str - 0x300;
            const void* p = reinterpret_cast<const void*>(from);
            u64 n = str - from;
            return memmem(p, n, "ShootableActor", 14) || memmem(p, n, "ArrowActorName", 14);
        }

        void PatchPath(u64 str) {
            if (s_PathCount >= MaxPaths) return;
            for (int i = 0; i < s_PathCount; i++) if (s_Paths[i] == str) return;
            memcpy(reinterpret_cast<void*>(str), Arrow, sizeof(Arrow));
            s_Paths[s_PathCount++] = str;
        }

        /* Parsed seed attack entry: DamageType 14, AttackType 1, Impulse 1000, no elements, spare slot at +0x100. */
        void CheckEntry(u64 a, u64 regionEnd) {
            if (s_EntryCount >= MaxEntries || a + 0x108 > regionEnd) return;
            if (At<u32>(a + 0xB8) != 14 || At<u32>(a + 0xAC) != 1 || At<float>(a + 0xC4) != 1000.0f) return;
            if (At<u32>(a + 0x78) != 0 || At<u64>(a + 0x100) != 0) return;
            u64 file = At<u64>(a + 0x28) - 0x224;
            if (!mem::Accessible(file, 0x310, Perm_R)) return;
            if (At<u32>(file + 0x2FC) != 1509341457u || At<u32>(file + 0x308) != 2521722558u) return;
            Entry& e = s_Entries[s_EntryCount++];
            e.addr = a;
            memcpy(e.orig, reinterpret_cast<const void*>(a), sizeof(e.orig));
            At<u64>(a + 0x100) = 10;          /* Light */
            At<u64>(a + 0x70) = a + 0x100;    /* DamageElements data */
            At<u32>(a + 0x78) = 1;
            At<u32>(a + 0x7C) = 1;
            At<u32>(a + 0xAC) = 111;          /* LightArrow */
            At<float>(a + 0xB4) = 2.0f;
            At<u32>(a + 0xB8) = 6;            /* Arrow */
        }

        void Step(u64 budget) {
            const u64 vt = mem::MainBase() + AttackEntryVt;
            while (budget && s_Scan.addr < Hi) {
                if (s_Scan.addr >= s_Scan.regionEnd) {
                    MemoryInfo info{};
                    u32 page = 0;
                    if (R_FAILED(svcQueryMemory(&info, &page, s_Scan.addr)) || info.addr + info.size <= s_Scan.addr) { s_Scan.addr = Hi; break; }
                    s_Scan.regionEnd = info.addr + info.size < Hi ? info.addr + info.size : Hi;
                    s_Scan.ok = info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw;
                    if (!s_Scan.ok) { s_Scan.addr = s_Scan.regionEnd; continue; }
                    s_Scan.addr = (s_Scan.addr + 7) & ~7ull;
                }
                u64 regionStart = s_Scan.addr;
                MemoryInfo info{};
                u32 page = 0;
                if (R_SUCCEEDED(svcQueryMemory(&info, &page, s_Scan.addr))) regionStart = info.addr;
                u64 stop = s_Scan.regionEnd < s_Scan.addr + budget ? s_Scan.regionEnd : s_Scan.addr + budget;
                /* Strings: overlap the chunk by the path length so none is cut. */
                u64 strEnd = stop + SeedLen < s_Scan.regionEnd ? stop + SeedLen : s_Scan.regionEnd;
                for (u64 p = s_Scan.addr; p < strEnd;) {
                    void* hit = memmem(reinterpret_cast<const void*>(p), strEnd - p, Tail, sizeof(Tail));
                    if (!hit) break;
                    u64 h = reinterpret_cast<u64>(hit), str = h - 11;
                    if (str >= regionStart && !memcmp(reinterpret_cast<const void*>(str), Seed, SeedLen) && InParamFile(str, regionStart))
                        PatchPath(str);
                    p = h + 1;
                }
                u64 a = s_Scan.addr;
                for (; a + 8 <= stop; a += 8)
                    if (At<u64>(a) == vt) CheckEntry(a, s_Scan.regionEnd);
                u64 done = stop - s_Scan.addr;
                budget = budget > done ? budget - done : 0;
                s_Scan.addr = stop;
            }
            if (s_Scan.addr >= Hi) {
                s_Scan.active = false;
                Line l; l << "[oottools] slingshot: paths "; l.Dec(s_PathCount) << ", attack entries "; l.Dec(s_EntryCount);
            }
        }

        void SetArrow() {
            char cur[64] = {};
            if (!gamedata::GetString(StrEquipArrow, cur, sizeof(cur))) return;
            if (!strcmp(cur, "Item_Arrow_Light")) return;
            if (!s_HaveOldArrow) { memcpy(s_OldArrow, cur, sizeof(s_OldArrow)); s_HaveOldArrow = true; }
            gamedata::SetString(StrEquipArrow, "Item_Arrow_Light");
        }

        void PatchCode(u32 inst) {
            u64 ro = mem::MainBase() + ArrowTypeLoad;
            if (*reinterpret_cast<const u32*>(ro) != LoadInst && *reinterpret_cast<const u32*>(ro) != LightInst) {
                Line l; l << "[oottools] slingshot: unexpected instruction, code patch skipped";
                return;
            }
            exl::patch::CodePatcher p(ArrowTypeLoad);
            p.Write<u32>(inst);
            asm volatile("dc cvau, %0; dsb ish; ic ivau, %0; dsb ish; isb" :: "r"(ro) : "memory");
        }

        void Restore() {
            for (int i = 0; i < s_PathCount; i++) {
                u64 s = s_Paths[i];
                if (mem::Accessible(s, SeedLen, Perm_Rw) && !memcmp(reinterpret_cast<const void*>(s), Arrow, sizeof(Arrow)))
                    memcpy(reinterpret_cast<void*>(s), Seed, SeedLen);
            }
            for (int i = 0; i < s_EntryCount; i++) {
                const Entry& e = s_Entries[i];
                if (mem::Accessible(e.addr, sizeof(e.orig), Perm_Rw) && At<u32>(e.addr + 0xAC) == 111)
                    memcpy(reinterpret_cast<void*>(e.addr), e.orig, sizeof(e.orig));
            }
            s_PathCount = s_EntryCount = 0;
            if (s_HaveOldArrow) { gamedata::SetString(StrEquipArrow, s_OldArrow); s_HaveOldArrow = false; }
        }
    }

    namespace {
        constexpr u64 ShotSettings = 0x2e001a0;
        u32 s_ShotCalls;
        u64 s_LastLog;

        void Name(u64 actor, char* out, int max) {
            out[0] = 0;
            u64 np = 0;
            if (!mem::Read(actor + 0x20, np) || !mem::Accessible(np, 8, Perm_R)) return;
            int i = 0;
            for (const char* c = reinterpret_cast<const char*>(np); i < max - 1 && mem::Accessible(u64(c), 1, Perm_R) && *c >= 0x20 && *c < 0x7f; c++) out[i++] = *c;
            out[i] = 0;
        }
    }

    /* Logs every shot setup: the shooter and the arrow type the game reads ([[[self+0x18]+0x270]+0x358]+0x804). */
    HOOK_DEFINE_TRAMPOLINE(ShotHook) {
        static u64 Callback(u64 self, u64 bb, u64 a2, u64 a3) {
            s_ShotCalls++;
            u64 now = svcGetSystemTick();
            if (now - s_LastLog > 19200000ull / 10) {
                s_LastLog = now;
                u64 x = 0, c = 0, e = 0;
                s32 type = -1;
                if (mem::Read(self + 0x18, x) && mem::Read(x + 0x270, c) && mem::Read(c + 0x358, e)) mem::Read(e + 0x804, type);
                char n1[48], n2[48];
                Name(self, n1, sizeof(n1));
                Name(x, n2, sizeof(n2));
                Line l; l << "[oottools] shot setup #"; l.Dec(s_ShotCalls) << " self "; l.Hex(self) << " (" << n1 << ") owner "; l.Hex(x) << " (" << n2 << ") arrow type ";
                l.Dec(type) << " code ";
                l.Hex(*reinterpret_cast<const u32*>(mem::MainBase() + ArrowTypeLoad));
            }
            return Orig(self, bb, a2, a3);
        }
    };

    void InstallHooks() { ShotHook::InstallAtOffset(ShotSettings); }
    u32 ShotCalls() { return s_ShotCalls; }

    void SetEnabled(bool on) {
        if (on == s_On) return;
        s_On = on;
        if (on) {
            s_Scan = {};
            s_Scan.active = true;
            s_Scan.addr = Lo;
            SetArrow();
            PatchCode(LightInst);
        } else {
            s_Scan.active = false;
            PatchCode(LoadInst);
            Restore();
        }
    }

    bool Enabled() { return s_On; }
    int Paths() { return s_PathCount; }
    int Entries() { return s_EntryCount; }
    int ScanPercent() { return s_Scan.active ? int((s_Scan.addr - Lo) * 100 / (Hi - Lo)) : -1; }

    void OnFrame() {
        if (!s_On) return;
        if (s_Scan.active) { Step(Budget); return; }
        if ((++s_Frame % 120) == 0) SetArrow();
        /* Files reloaded (title screen): the patched strings are gone, scan again. */
        if ((s_Frame % 600) == 0 && s_PathCount) {
            u64 s = s_Paths[0];
            if (!mem::Accessible(s, sizeof(Arrow), Perm_R) || memcmp(reinterpret_cast<const void*>(s), Arrow, sizeof(Arrow))) {
                s_PathCount = s_EntryCount = 0;
                s_Scan = {};
                s_Scan.active = true;
                s_Scan.addr = Lo;
            }
        }
    }

}
