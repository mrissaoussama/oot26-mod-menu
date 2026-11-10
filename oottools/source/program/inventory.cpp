#include "inventory.hpp"
#include "gamedata.hpp"
#include "overlay.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::inventory {

    namespace {
        enum Kind : u8 { Action, Heading, Own, Acquired, Flag };
        enum ActionId : u8 { GiveAll, FillAmmo, MaxUpgrades, AllDungeonItems, AllSmallKeys };

        /* label, IsGet / flag hash, PouchData.<item>.StockNum hash */
        struct Entry { Kind kind; const char* label; u32 get; u32 stock; };

        constexpr Entry Entries[] = {
            {Action, "Give everything", GiveAll, 0},
            {Action, "Fill ammo (to bag capacity)", FillAmmo, 0},
            {Action, "Max upgrades (bags, quiver, wallet, magic, defense, gold gauntlets, gold scale)", MaxUpgrades, 0},
            {Action, "All dungeon maps, compasses and boss keys", AllDungeonItems, 0},
            {Action, "9 small keys in every dungeon", AllSmallKeys, 0},
            {Heading, "items", 0, 0},
            {Own, "fairy slingshot", 0x0ec22ee1, 0x80d34ce9},
            {Own, "boomerang", 0x7f4ce38d, 0xa1d76d31},
            {Own, "fairy bow", 0x69ec28be, 0x938d56bf},
            {Own, "fire arrow", 0x4db7eae0, 0x5e529ab9},
            {Own, "ice arrow", 0x5c8f3099, 0x40735a8d},
            {Own, "light arrow", 0x8637bab4, 0xbfb285c8},
            {Own, "megaton hammer", 0x7227efd8, 0x1aafdb66},
            {Own, "hookshot", 0xff98ed58, 0x8573d2cd},
            {Own, "longshot", 0x38aea3bb, 0x8499ea34},
            {Own, "din's fire", 0xfa04e611, 0xb796c16d},
            {Own, "farore's wind", 0xffabf058, 0x47f2ca87},
            {Own, "nayru's love", 0x00b44241, 0xf0828cd0},
            {Own, "lens of truth", 0x7fe2a5b2, 0x49d1c374},
            {Own, "gerudo card", 0x0e6264c7, 0xfeb4d56b},
            {Acquired, "deku sticks", 0xc4e21ac2, 0},
            {Acquired, "deku nuts", 0x00c2ee37, 0},
            {Acquired, "bombs", 0x2bb00768, 0},
            {Acquired, "bombchus", 0x5ab49c8e, 0},
            {Acquired, "magic beans", 0x6d39c600, 0},
            {Heading, "equipment", 0, 0},
            {Own, "kokiri sword", 0x405d8a0f, 0xeeb495b9},
            {Own, "master sword", 0x7ae38e5b, 0xf1c45294},
            {Own, "biggoron's sword", 0x33466812, 0xb0b3e399},
            {Own, "deku shield", 0x5217da1e, 0x7ca64f23},
            {Own, "hylian shield", 0x2f817d54, 0x08befd3a},
            {Own, "mirror shield", 0x75e94e42, 0xf58e0e2f},
            {Own, "goron tunic", 0xae5611af, 0x21ecbd19},
            {Own, "zora tunic", 0x4f5a929c, 0xb816af94},
            {Own, "iron boots", 0x5fa190e6, 0x2bad189a},
            {Own, "hover boots", 0x1109c920, 0xc9220366},
            {Own, "stone of agony", 0xdd587ed8, 0xf3b14ce2},
            {Heading, "quest items", 0, 0},
            {Own, "kokiri's emerald", 0x110b83ec, 0xcbd1e58c},
            {Own, "goron's ruby", 0x8908d6ad, 0x7d69ad47},
            {Own, "zora's sapphire", 0xeec383f5, 0xb8e3bf45},
            {Own, "forest medallion", 0xfcd8d653, 0x692d57cb},
            {Own, "fire medallion", 0x103a0dc7, 0x5ce254a6},
            {Own, "water medallion", 0xcf64e780, 0x0151a68f},
            {Own, "spirit medallion", 0xe269df38, 0x0c7a5fd0},
            {Own, "shadow medallion", 0x12d63ac6, 0x204d2063},
            {Own, "light medallion", 0x9026c187, 0x235c7d9a},
            {Heading, "songs", 0, 0},
            {Flag, "zelda's lullaby", 0x01c20002, 0},
            {Flag, "epona's song", 0xb492ac33, 0},
            {Flag, "saria's song", 0xd3f8bfcc, 0},
            {Flag, "sun's song", 0x165dd1ad, 0},
            {Flag, "song of time", 0x03b3450e, 0},
            {Flag, "song of storms", 0x2b39dd4f, 0},
            {Flag, "scarecrow's song", 0x5e86fb4d, 0},
            {Flag, "minuet of forest", 0xdc0a0b54, 0},
            {Flag, "bolero of fire", 0x49041ab9, 0},
            {Flag, "serenade of water", 0x3fa63986, 0},
            {Flag, "requiem of spirit", 0x802a36a8, 0},
            {Flag, "nocturne of shadow", 0xc2fb95f4, 0},
            {Flag, "prelude of light", 0xd6320ba4, 0},
        };
        constexpr int N = int(sizeof(Entries) / sizeof(Entries[0]));

        /* DungeonInfo.<dungeon>.IsGetMap / IsGetCompass / IsGetBossKey */
        constexpr u32 DungeonItems[] = {
            0x9402715c, 0x9d6efaac, 0x77c47ec9, 0xfaabc084, 0x8b93edf9, 0xa52c3a19, 0x6d0fea11, 0x874493ce, 0xb3b65c1a,
            0xb72d73df, 0x0aa068b6, 0x5b3ac0ba, 0x427333a0, 0xf240eeb2, 0xe704f9b4, 0x95fbcb7c, 0x5eb80679, 0xbcaad6ce,
            0x6d155841, 0x3d9a2750, 0x4b36041e, 0x275f4512, 0xea1846e6, 0x322f2a94, 0x2fd59293, 0xc4d4734e, 0x9bbc0c4a,
            0x656bd5ee, 0x9a2218db, 0xfcadd210, 0xf6995cee, 0x06c51ff2, 0x89787395, 0xc33c66cf, 0x1e2feec5, 0xf6177b93,
            0x1984c03f, 0x9bd1181c, 0xb85002ba, 0x79daf80a, 0x2e82c8fe, 0x4a4402ab,
        };
        /* IsGet.Item_Dungeon_Map / Compass / BossKey: the item screens show them once seen */
        constexpr u32 DungeonAcquired[] = {0xffe25805, 0x14fcc563, 0x6ac27606};
        /* DungeonInfo.<dungeon>.SmallKeyNum for the dungeons with small keys (PracticeROM data_small_keys) */
        constexpr u32 SmallKeys[] = {0x90237092, 0x1df11487, 0x877bdcee, 0x5edda9e3, 0x79eeec8e, 0x7dd79d10, 0xea9786f5, 0xfbfd2910};

        /* Ammo: count, capacity field (0 = fixed), fixed maximum, IsGet */
        struct Ammo { u32 count, cap; s32 fixed; u32 get; };
        constexpr Ammo Ammos[] = {
            {0xb9494411, 0x457616b0, 0, 0xc4e21ac2},   /* deku sticks */
            {0xf30d9f54, 0x735b00f7, 0, 0x00c2ee37},   /* deku nuts */
            {0x5fadf7fc, 0xae8cc742, 0, 0x4d779571},   /* deku seeds */
            {0xdb1bcd4f, 0xe753508b, 0, 0x2bb00768},   /* bombs */
            {0x518ec74b, 0x418db791, 0, 0x572701ea},   /* arrows */
            {0xdf7c517a, 0, 50, 0x5ab49c8e},           /* bombchus */
            {0xb003124d, 0, 10, 0x6d39c600},           /* magic beans */
        };

        /* Upgrades to the top level: pouch items to take away, then to add (the game's pouch functions), then the
           capacity field written. */
        struct Upgrade { const char* remove[2]; const char* add[2]; u32 cap; s32 capValue; };
        constexpr Upgrade Upgrades[] = {
            {{"Item_StickBag_Small", "Item_StickBag_Medium"}, {"Item_StickBag_Large", nullptr}, 0x457616b0, 30},
            {{"Item_NutBag_Small", "Item_NutBag_Medium"}, {"Item_NutBag_Large", nullptr}, 0x735b00f7, 40},
            {{"Item_BulletBag_Small", "Item_BulletBag_Medium"}, {"Item_BulletBag_Large", nullptr}, 0xae8cc742, 50},
            {{"Item_BombBag_Small", "Item_BombBag_Medium"}, {"Item_BombBag_Large", nullptr}, 0xe753508b, 40},
            {{"Item_Quiver_Small", "Item_Quiver_Medium"}, {"Item_Quiver_Large", nullptr}, 0x418db791, 50},
            {{"Item_Wallet_Small", "Item_Wallet_Medium"}, {"Item_Wallet_Large", nullptr}, 0xe0010a50, 1000},
            {{nullptr, nullptr}, {"Item_FairyBless_MP", "Item_FairyBless_MPDouble"}, 0x12d63a97, 480},
            {{nullptr, nullptr}, {"Item_FairyBless_DefenseDouble", nullptr}, 0, 0},
            {{nullptr, nullptr}, {"Armor_Child_Gauntlet_Goron", nullptr}, 0, 0},
            {{"Armor_Adult_Gauntlet_Silver", nullptr}, {"Armor_Adult_Gauntlet_Gold", nullptr}, 0, 0},
            {{"Item_Scale_Silver", nullptr}, {"Item_Scale_Gold", nullptr}, 0, 0},
        };
        constexpr u32 DoubleDefense = 0x56bbe07c;                       /* Bool */
        constexpr u32 LiftGrade = 0x59979321, LiftHigh = 0x165af889;    /* PlayerStatus.LiftGrade enum: High */
        constexpr u32 DiveDepth = 0x61466c21;                           /* PlayerStatus.DiveDepth float */
        constexpr u32 MP = 0x76b18200, MPMax = 0x12d63a97;

        /* Game functions (build 1.1.1) */
        constexpr u64 PouchMgrPtr = 0x4C7E0D0, PouchAdd = 0x110D570, PouchNotify = 0x110D0B0, PouchNotifyPtr = 0x4E6B718,
                      PouchRemove = 0x33A4FA0, UiMgrPtr = 0x4C7E098, VtDpad = 0x4BE1068;
        constexpr u64 HudDpadWidget = 0x330, UiRefreshSlot = 0x310;

        struct PouchName { char* top; s32 size; char buf[0x80]; };
        using AddFn = bool (*)(void*, PouchName*, s32, s32, s64, s32, s32, bool, bool);
        using NotifyFn = void (*)(void*, PouchName*, bool, s64);
        using RemoveFn = void (*)(void*, PouchName*, s32, s32, s32, s32);
        using RefreshFn = void (*)(u64);

        char s_Status[96];

        /* Queue of pouch operations for the game thread. */
        struct Op { const char* item; bool add; };
        constexpr int MaxOps = 32;
        Op s_Ops[MaxOps];
        int s_OpHead, s_OpCount;
        bool s_FillAfter, s_RefreshAfter;

        u32 Hash(const char* prefix, const char* item, const char* suffix) {
            char buf[128];
            int n = 0;
            for (const char* p : {prefix, item, suffix})
                for (; *p && n < 127; p++) buf[n++] = *p;
            /* murmur3_32, seed 0 */
            u32 h = 0;
            int i = 0;
            for (; i + 4 <= n; i += 4) {
                u32 k = u32(u8(buf[i])) | u32(u8(buf[i + 1])) << 8 | u32(u8(buf[i + 2])) << 16 | u32(u8(buf[i + 3])) << 24;
                k *= 0xcc9e2d51; k = (k << 15) | (k >> 17); k *= 0x1b873593;
                h ^= k; h = (h << 13) | (h >> 19); h = h * 5 + 0xe6546b64;
            }
            u32 k = 0;
            switch (n & 3) {
                case 3: k ^= u32(u8(buf[i + 2])) << 16; [[fallthrough]];
                case 2: k ^= u32(u8(buf[i + 1])) << 8; [[fallthrough]];
                case 1: k ^= u32(u8(buf[i])); k *= 0xcc9e2d51; k = (k << 15) | (k >> 17); k *= 0x1b873593; h ^= k;
            }
            h ^= u32(n);
            h ^= h >> 16; h *= 0x85ebca6b; h ^= h >> 13; h *= 0xc2b2ae35; h ^= h >> 16;
            return h;
        }

        s32 Stock(const char* item) {
            u32 v = 0;
            return gamedata::Get(gamedata::Int, Hash("PouchData.", item, ".StockNum"), &v) ? s32(v) : -1;
        }

        void Push(const char* item, bool add) {
            if (s_OpCount >= MaxOps) return;
            s_Ops[(s_OpHead + s_OpCount++) % MaxOps] = {item, add};
        }

        void SetName(PouchName& n, const char* item) {
            int i = 0;
            for (; item[i] && i < int(sizeof(n.buf)) - 1; i++) n.buf[i] = item[i];
            n.buf[i] = 0;
            n.top = n.buf;
            n.size = sizeof(n.buf);
        }

        u64 Deref2(u64 off) {
            u64 a = 0, b = 0;
            if (!mem::Read(mem::MainBase() + off, a) || !a || !mem::Read(a, b)) return 0;
            return b;
        }

        void RunOp(const Op& op) {
            const u64 M = mem::MainBase();
            u64 mgr = Deref2(PouchMgrPtr);
            if (!mgr) { Line l; l << "[oottools] inventory: pouch manager not found"; return; }
            PouchName name;
            SetName(name, op.item);
            if (op.add) {
                bool ok = reinterpret_cast<AddFn>(M + PouchAdd)(reinterpret_cast<void*>(mgr), &name, 0, 1, 0, 0, 0, false, false) & 1;
                u64 target = 0;
                if (mem::Read(M + PouchNotifyPtr, target) && target)
                    reinterpret_cast<NotifyFn>(M + PouchNotify)(reinterpret_cast<void*>(target), &name, ok, 0);
                Line l; l << "[oottools] inventory: add " << op.item << (ok ? " ok" : " refused");
            } else {
                reinterpret_cast<RemoveFn>(M + PouchRemove)(reinterpret_cast<void*>(mgr), &name, 1, 0, 0, 0);
                gamedata::Set(gamedata::Bool, Hash("IsGet.", op.item, ""), 0);
                Line l; l << "[oottools] inventory: remove " << op.item;
            }
        }

        /* Redraw the HUD (hearts, magic, item buttons) from the game data. */
        void RefreshHud() {
            const u64 M = mem::MainBase();
            u64 ui = Deref2(UiMgrPtr);
            u32 count = 0;
            u64 screens = 0;
            if (!ui || !mem::Read(ui + 0x8, count) || !mem::Read(ui + 0x10, screens) || !screens) return;
            for (u32 i = 0; i < count && i < 256; i++) {
                u64 screen = 0, widget = 0, vt = 0, fn = 0;
                if (!mem::Read(screens + 8 * i, screen) || !screen) continue;
                if (!mem::Read(screen + HudDpadWidget, widget) || !widget || !mem::Read(widget, vt) || vt != M + VtDpad) continue;
                if (mem::Read(screen, vt) && vt && mem::Read(vt + UiRefreshSlot, fn) && fn) reinterpret_cast<RefreshFn>(fn)(screen);
                return;
            }
        }

        /* The magic meter object (vtable main+0x4B633F0) keeps the real current magic at +0x44 and holds the hashes of
           PlayerStatus.MP / MPMax at +0x38 / +0x3C; every frame the game copies clamp(value, 0, capacity) into the save
           field (PracticeROM FINDINGS "Magic"), so a refill writes both. Found by a background heap scan, then kept. */
        constexpr u64 VtMagicMeter = 0x4B633F0;
        constexpr u64 MeterLo = 0x2000000000, MeterHi = 0x2400000000;
        u64 s_Meter, s_MeterScan, s_MeterEnd;
        bool s_MeterWanted;

        bool MeterOk(u64 a) {
            u64 vt = 0;
            u32 h[2] = {};
            return a && mem::Read(a, vt) && vt == mem::MainBase() + VtMagicMeter && mem::Accessible(a + 0x38, 0x10, Perm_Rw) &&
                   mem::Read(a + 0x38, h[0]) && mem::Read(a + 0x3C, h[1]) && h[0] == MP && h[1] == MPMax;
        }

        /* Slice of the meter scan (32 MB per call); true when the meter is known. */
        bool MeterStep() {
            if (MeterOk(s_Meter)) return true;
            if (!s_MeterScan) s_MeterScan = MeterLo;
            const u64 vt = mem::MainBase() + VtMagicMeter;
            u64 budget = 32ull << 20;
            while (budget && s_MeterScan < MeterHi) {
                if (s_MeterScan >= s_MeterEnd) {
                    MemoryInfo info{};
                    u32 page = 0;
                    if (R_FAILED(svcQueryMemory(&info, &page, s_MeterScan)) || info.addr + info.size <= s_MeterScan) { s_MeterScan = MeterHi; break; }
                    s_MeterEnd = info.addr + info.size < MeterHi ? info.addr + info.size : MeterHi;
                    if (info.type == 0 || (info.perm & Perm_Rw) != Perm_Rw) { s_MeterScan = s_MeterEnd; continue; }
                    s_MeterScan = (s_MeterScan + 7) & ~7ull;
                }
                u64 stop = s_MeterEnd < s_MeterScan + budget ? s_MeterEnd : s_MeterScan + budget;
                for (u64 a = s_MeterScan; a + 0x48 <= stop; a += 8)
                    if (*reinterpret_cast<const u64*>(a) == vt && MeterOk(a)) { s_Meter = a; s_MeterScan = 0; s_MeterEnd = 0; return true; }
                budget -= stop - s_MeterScan;
                s_MeterScan = stop;
            }
            if (s_MeterScan >= MeterHi) { s_MeterScan = 0; s_MeterEnd = 0; s_MeterWanted = false; Line l; l << "[oottools] inventory: magic meter not found"; }
            return false;
        }

        void SetMeter() {
            u32 mx = 0;
            if (!gamedata::Get(gamedata::Int, MPMax, &mx) || s32(mx) <= 0) return;
            gamedata::Set(gamedata::Int, MP, mx);
            if (MeterOk(s_Meter)) *reinterpret_cast<s32*>(s_Meter + 0x44) = s32(mx);
            else s_MeterWanted = true;
        }

        void FillAmmoNow() {
            for (const auto& a : Ammos) {
                u32 cap = 0;
                s32 max = a.fixed;
                if (a.cap && gamedata::Get(gamedata::Int, a.cap, &cap)) max = s32(cap);
                if (max <= 0) continue;
                gamedata::Set(gamedata::Int, a.count, u32(max));
                gamedata::Set(gamedata::Bool, a.get, 1);
            }
            SetMeter();
        }

        void QueueUpgrades() {
            for (const auto& u : Upgrades) {
                for (const char* r : u.remove) if (r && Stock(r) > 0) Push(r, false);
                for (const char* a : u.add) if (a && Stock(a) <= 0) Push(a, true);
            }
            s_RefreshAfter = true;
        }

        /* Capacities, strength, scale and defense fields that go with the top upgrades. */
        void UpgradeFields() {
            for (const auto& u : Upgrades) if (u.cap) gamedata::Set(gamedata::Int, u.cap, u32(u.capValue));
            gamedata::Set(gamedata::Bool, DoubleDefense, 1);
            gamedata::Set(gamedata::Enum, LiftGrade, LiftHigh);
            float depth = 9.0f;
            u32 bits;
            memcpy(&bits, &depth, 4);
            gamedata::Set(gamedata::Float, DiveDepth, bits);
        }

        bool Owned(const Entry& e) {
            u32 v = 0;
            if (e.kind == Own) return gamedata::Get(gamedata::Int, e.stock, &v) && s32(v) > 0;
            return gamedata::Get(gamedata::Bool, e.get, &v) && v;
        }

        void SetOwned(const Entry& e, bool on) {
            if (e.kind == Own) {
                gamedata::Set(gamedata::Int, e.stock, on ? 1 : 0);
                if (on) gamedata::Set(gamedata::Bool, e.get, 1);
            } else {
                gamedata::Set(gamedata::Bool, e.get, on ? 1 : 0);
            }
        }

        void Status(const char* s) {
            int i = 0;
            for (; s[i] && i < int(sizeof(s_Status)) - 1; i++) s_Status[i] = s[i];
            s_Status[i] = 0;
        }
    }

    int Count() { return N; }

    void Draw(int& row, int cursor, int rows) {
        int first = 0;
        if (cursor >= rows) first = cursor - rows + 1;
        bool ready = gamedata::Ready();
        for (int i = first; i < N && i < first + rows; i++) {
            const Entry& e = Entries[i];
            char line[96];
            int n = 0;
            auto put = [&](const char* s) { for (; *s && n < 94; s++) line[n++] = *s; };
            u32 color = 0xFFFFFFFF;
            if (e.kind == Heading) { put("-- "); put(e.label); put(" --"); color = 0xFF40C0FF; }
            else if (e.kind == Action) { put("> "); put(e.label); }
            else {
                bool on = ready && Owned(e);
                put(on ? "[x] " : "[ ] ");
                put(e.label);
                if (on) color = 0xFF40FF40;
            }
            line[n] = 0;
            if (i == cursor) overlay::Highlight(row, 0xFF604020);
            overlay::Put(2, row++, line, color);
        }
        if (s_OpCount) {
            char q[48] = "working: ";
            int n = 9;
            int c = s_OpCount;
            char d[8]; int k = 0;
            do { d[k++] = char('0' + c % 10); c /= 10; } while (c && k < 7);
            while (k) q[n++] = d[--k];
            const char* t = " pouch items left";
            for (; *t; t++) q[n++] = *t;
            q[n] = 0;
            overlay::Put(2, row++, q, 0xFF00E0FF);
        }
    }

    const char* Activate(int cursor) {
        if (cursor < 0 || cursor >= N) return "";
        if (!gamedata::Ready()) return "game data not found yet, try again";
        const Entry& e = Entries[cursor];
        switch (e.kind) {
            case Heading:
                return "";
            case Own:
            case Acquired:
            case Flag: {
                bool on = !Owned(e);
                SetOwned(e, on);
                Status(on ? "given (open and close the item screen to see it)" : "taken away");
                return s_Status;
            }
            case Action:
                switch (ActionId(e.get)) {
                    case FillAmmo:
                        FillAmmoNow();
                        s_RefreshAfter = true;
                        return "ammo and magic filled to capacity";
                    case MaxUpgrades:
                        QueueUpgrades();
                        s_FillAfter = true;
                        return "upgrading (one pouch item per frame), then filling ammo";
                    case AllDungeonItems:
                        for (u32 h : DungeonItems) gamedata::Set(gamedata::Bool, h, 1);
                        for (u32 h : DungeonAcquired) gamedata::Set(gamedata::Bool, h, 1);
                        return "all dungeon maps, compasses and boss keys given";
                    case AllSmallKeys:
                        for (u32 h : SmallKeys) gamedata::Set(gamedata::Int, h, 9);
                        return "9 small keys in every dungeon";
                    case GiveAll:
                        for (const auto& x : Entries) if (x.kind == Own || x.kind == Acquired || x.kind == Flag) SetOwned(x, true);
                        for (u32 h : DungeonItems) gamedata::Set(gamedata::Bool, h, 1);
                        for (u32 h : DungeonAcquired) gamedata::Set(gamedata::Bool, h, 1);
                        QueueUpgrades();
                        s_FillAfter = true;
                        return "everything given; upgrades run one per frame, then ammo is filled (save to keep)";
                }
        }
        return "";
    }

    void RefillMagic() {
        u32 mx = 0;
        if (!gamedata::Get(gamedata::Int, MPMax, &mx)) return;
        /* 240 = normal meter, 480 = double; 24 (or less) is a broken value from an older version of this tool */
        if (s32(mx) < 240) gamedata::Set(gamedata::Int, MPMax, 240);
        SetMeter();
    }

    void Tick() {
        if (s_MeterWanted && MeterStep()) { s_MeterWanted = false; SetMeter(); }
        if (s_OpCount) {
            Op op = s_Ops[s_OpHead];
            s_OpHead = (s_OpHead + 1) % MaxOps;
            s_OpCount--;
            RunOp(op);
            return;
        }
        if (s_FillAfter || s_RefreshAfter) {
            if (s_FillAfter) { UpgradeFields(); FillAmmoNow(); }
            s_FillAfter = s_RefreshAfter = false;
            RefreshHud();
        }
    }

}
