#include "menu.hpp"
#include "overlay.hpp"
#include "pad.hpp"
#include "game.hpp"
#include "sdfs.hpp"
#include "server.hpp"
#include "log.hpp"
#include "control.hpp"
#include "settings.hpp"
#include "watches.hpp"
#include "actors.hpp"
#include "collision.hpp"
#include "lists.hpp"
#include "freecam.hpp"
#include "collview.hpp"
#include "terrain.hpp"
#include "travel.hpp"
#include "gamedata.hpp"
#include "params.hpp"
#include "gear.hpp"
#include "abyss.hpp"
#include "anchorprobe.hpp"
#include "voidmap.hpp"
#include "enemyhp.hpp"
#include "slingshot.hpp"
#include "lightreact.hpp"
#include "inventory.hpp"
#include "platform.hpp"
#include "bombchu.hpp"
#include "mem.hpp"
#include <cstring>

namespace oot::menu {

    namespace {

        constexpr u32 White = 0xFFFFFFFF, Gray = 0xFFA0A0A0, Yellow = 0xFF40E0FF, Green = 0xFF60FF60, Red = 0xFF6060FF;
        constexpr u32 CursorBg = 0xF0704020;
        struct ComboChoice { u64 hold; const char* name; };
        constexpr ComboChoice Combos[] = {{pad::LS, "LS"}, {pad::L | pad::R, "L+R"}, {pad::ZL | pad::ZR, "ZL+ZR"}, {pad::Minus, "Minus"}};
        int s_Combo;
        u64 OpenCombo() { return Combos[s_Combo].hold | pad::Down; }

        enum class Page { Main, Link, Tas, Watches, Settings, Actors, Spawner, Collision, Flags, View, ViewZones, ViewSurfaces, Travel, Inventory, Platform, LinkPos, LinkMove, LinkVoid, LinkStuff, Ground, Bombchu };
        constexpr int PageCount = int(Page::Bombchu) + 1;

        bool s_Open;
        bool s_PendingRecord;
        bool s_MoonJump;
        game::AirSettings s_Air{false, false, 6.5f, 0.93f, 4.0f};
        u64 s_AirPrev;
        bool s_RetryMode;
        constexpr int RepeatChoices[] = {1, 3, 5, 10, 0}; /* 0 = until stopped */
        int s_RepeatChoice;
        int s_RepeatsLeft;
        bool s_WasPlaying;
        char s_LastFile[96];
        bool s_Hud;

        /* Collision page. */
        collision::Piece s_CollList[12];
        int s_CollShown;

        /* Collision view page. */
        enum ViewItem { ViewOn, ViewRange, ViewWidth, ViewFloor, ViewInactive, ViewZonesItem, ViewSurfacesItem, ViewPieces, ViewItems };
        enum SurfItem { SurfRange, SurfFill, SurfStride, SurfGrip, SurfProbe, SurfCat0, SurfItems = SurfCat0 + terrain::CatCount };
        constexpr int FillRanges[] = {0, 3, 6, 10, 15};
        constexpr int Ranges[] = {20, 40, 80, 150};
        constexpr int TerrainRanges[] = {6, 12, 20, 30};
        u64 s_FcPrev;

        /* HUD pins. */
        enum Pin : u32 { PinInputs = 1, PinPos = 2, PinVel = 4, PinHealth = 8, PinFrame = 16, PinFloor = 32, PinVoid = 64, PinProbe = 128, PinProbeCount = 256 };
        u32 s_Pins = PinInputs | PinPos | PinVel | PinFrame;
        int s_Ctrl;          /* controller display: 0 off, 1 small, 2 large */
        int s_Corner;        /* 0 TL, 1 TR, 2 BL, 3 BR */
        int s_PinWatches;    /* first N custom watches */
        enum SettingItem { SetHud, SetCorner, SetInputs, SetCtrl, SetPos, SetVel, SetHealth, SetFrame, SetFloor, SetVoid, SetProbe, SetProbeCount, SetWatches, SetCombo, SetReload, SetItems };

        constexpr int Slots = 3;
        float s_Slots[Slots][3];
        bool s_SlotUsed[Slots];

        /* Platform page. */
        enum PlatformItem { PlatPlace, PlatSize, PlatRemove, PlatItems };
        enum ChuItem { ChuAim, ChuTrack, ChuSpeed, ChuFuse, ChuClear, ChuItems };
        constexpr float ChuSpeeds[] = {3, 4, 5, 6, 7, 8, 10, 12};
        constexpr float ChuFuses[] = {4, 5, 6, 7, 8, 10};
        constexpr int PlatSizes[] = {2, 4, 8, 16};

        /* Link page items. */
        enum LinkItem { LinkSave0, LinkLoad0, LinkSave1, LinkLoad1, LinkSave2, LinkLoad2, LinkRefill, LinkMoon, LinkAirJump, LinkSteer, LinkHoverBoots, LinkHover, LinkNoVoid, LinkVoidGrid, LinkEnemyHp, LinkSling, LinkLightReact, LinkMagic, LinkArrows, LinkAge, LinkRescan, LinkPlatform, LinkItems };
        /* The Link page is a hub; its items live on four sub-pages. */
        enum LinkHubItem { HubPos, HubGround, HubMove, HubVoid, HubStuff, HubChu, HubRescan, HubItems };
        constexpr int GroundShown = 12;
        terrain::Spot s_Ground[GroundShown];
        int s_GroundCount;
        constexpr LinkItem LinkPosItems[] = {LinkSave0, LinkLoad0, LinkSave1, LinkLoad1, LinkSave2, LinkLoad2};
        constexpr LinkItem LinkMoveItems[] = {LinkMoon, LinkAirJump, LinkSteer, LinkHoverBoots, LinkHover, LinkPlatform};
        constexpr LinkItem LinkVoidItems[] = {LinkNoVoid, LinkVoidGrid};
        constexpr LinkItem LinkStuffItems[] = {LinkRefill, LinkMagic, LinkArrows, LinkAge, LinkEnemyHp, LinkSling, LinkLightReact};
        Page s_PlatformBack;
        Page s_Page = Page::Main;
        int s_Cursor;
        int s_PageCursor[PageCount];
        u64 s_Prev;
        int s_RepeatFrames;
        char s_Status[128];

        char s_Files[32][64];
        int s_FileCount = -2; /* -2 not listed yet, -1 sd unavailable */

        /* Small formatting helpers into a fixed buffer. */
        struct Fmt {
            char b[128];
            int n = 0;
            Fmt& S(const char* s) { while (*s && n < 127) b[n++] = *s++; b[n] = 0; return *this; }
            Fmt& I(s64 v) {
                char d[24]; int k = 0; bool neg = v < 0; u64 u = neg ? -v : v;
                do { d[k++] = '0' + u % 10; u /= 10; } while (u);
                if (neg) S("-");
                while (k && n < 127) b[n++] = d[--k];
                b[n] = 0;
                return *this;
            }
            Fmt& F(float f, int decimals = 3) {
                if (f != f) return S("nan");
                if (f < 0) { S("-"); f = -f; }
                s64 whole = static_cast<s64>(f);
                I(whole);
                S(".");
                float frac = f - whole;
                for (int i = 0; i < decimals; i++) { frac *= 10; int d = static_cast<int>(frac); char c[2] = {char('0' + d), 0}; S(c); frac -= d; }
                return *this;
            }
            Fmt& H(u64 v) {
                S("0x");
                bool started = false;
                for (int i = 15; i >= 0; i--) {
                    int x = (v >> (i * 4)) & 0xF;
                    if (!x && !started && i) continue;
                    started = true;
                    char c[2] = {"0123456789abcdef"[x], 0};
                    S(c);
                }
                return *this;
            }
        };

        void SetStatus(const char* s) {
            u64 i = 0;
            for (; s[i] && i < sizeof(s_Status) - 1; i++) s_Status[i] = s[i];
            s_Status[i] = 0;
        }

        void ListFiles() {
            s_FileCount = sdfs::List(sdfs::TasDir, s_Files, 32);
        }

        const LinkItem* LinkTable(Page p, int* n) {
            switch (p) {
                case Page::LinkPos: *n = int(sizeof(LinkPosItems) / sizeof(LinkPosItems[0])); return LinkPosItems;
                case Page::LinkMove: *n = int(sizeof(LinkMoveItems) / sizeof(LinkMoveItems[0])); return LinkMoveItems;
                case Page::LinkVoid: *n = int(sizeof(LinkVoidItems) / sizeof(LinkVoidItems[0])); return LinkVoidItems;
                case Page::LinkStuff: *n = int(sizeof(LinkStuffItems) / sizeof(LinkStuffItems[0])); return LinkStuffItems;
                default: *n = 0; return nullptr;
            }
        }

        /* Item id under the cursor on a Link sub-page, -1 elsewhere. */
        int LinkCursorItem() {
            int n;
            const LinkItem* t = LinkTable(s_Page, &n);
            return t && s_Cursor < n ? int(t[s_Cursor]) : -1;
        }

        int ItemCount() {
            switch (s_Page) {
                case Page::Main: return 13;
                case Page::Platform: return PlatItems;
                case Page::Bombchu: return ChuItems;
                case Page::Inventory: return inventory::Count();
                case Page::View: return ViewItems;
                case Page::ViewZones: return collview::KindCount;
                case Page::ViewSurfaces: return SurfItems;
                case Page::Collision: return s_CollShown > 0 ? s_CollShown : 1;
                case Page::Settings: return SetItems;
                case Page::Tas: return 4 + (s_FileCount > 0 ? s_FileCount : 0);
                case Page::Link: return HubItems;
                case Page::Ground: return 1 + (s_GroundCount > 0 ? s_GroundCount : 0);
                case Page::LinkPos: return int(sizeof(LinkPosItems) / sizeof(LinkPosItems[0]));
                case Page::LinkMove: return int(sizeof(LinkMoveItems) / sizeof(LinkMoveItems[0]));
                case Page::LinkVoid: return int(sizeof(LinkVoidItems) / sizeof(LinkVoidItems[0]));
                case Page::LinkStuff: return int(sizeof(LinkStuffItems) / sizeof(LinkStuffItems[0]));
                default: return 0;
            }
        }

        void SaveSettings() {
            settings::SetInt("hud", s_Hud);
            settings::SetInt("hud_pins", int(s_Pins));
            settings::SetInt("hud_controller", s_Ctrl);
            settings::SetInt("hud_corner", s_Corner);
            settings::SetInt("hud_watches", s_PinWatches);
            settings::SetInt("combo", s_Combo);
            settings::SetInt("retry", s_RetryMode);
            settings::SetInt("repeat", s_RepeatChoice);
            settings::SetInt("moonjump", s_MoonJump);
            settings::SetInt("airjump", s_Air.airJump);
            settings::SetInt("steer", s_Air.steer);
            settings::SetInt("hover", s_Air.hover);
            settings::SetFloat("air_launch", s_Air.launchSpeed);
            settings::SetFloat("air_gravity", s_Air.gravityPerFrame);
            settings::SetFloat("air_steer_speed", s_Air.steerSpeed);
            settings::SetInt("novoid", params::NoVoid());
            settings::SetInt("void_grid", voidmap::LiveOn());
            settings::SetInt("enemy_hp", enemyhp::Enabled() ? int(enemyhp::Range()) : 0);
            settings::SetInt("view", collview::Enabled());
            settings::SetInt("view_mask", int(collview::KindMask()));
            settings::SetInt("view_range", int(collview::Range()));
            settings::SetInt("view_width", collview::Thickness());
            settings::SetInt("view_floor", collview::FloorHighlight());
            settings::SetInt("view_inactive", collview::ShowInactive());
            settings::SetInt("platform_size", int(platform::Size()));
            settings::SetInt("chu_track", bombchu::Track());
            settings::SetInt("chu_aim", bombchu::Aim());
            settings::SetFloat("chu_speed", bombchu::Speed());
            settings::SetFloat("chu_fuse", bombchu::Fuse());
            settings::SetInt("terrain_mask", int(terrain::Mask()));
            settings::SetInt("terrain_range", int(terrain::Range()));
            settings::SetInt("fill_range", int(collview::FillRange()));
            settings::SetInt("fill_stride", collview::FillStride());
            for (int i = 0; i < Slots; i++) {
                if (!s_SlotUsed[i]) continue;
                char key[8] = {'p', 'o', 's', char('1' + i), 0};
                char val[64];
                int n = 0;
                for (int k = 0; k < 3; k++) {
                    if (k) val[n++] = ',';
                    n += settings::FormatFloat(val + n, int(sizeof(val)) - n, s_Slots[i][k]);
                }
                val[n] = 0;
                settings::Set(key, val);
            }
            settings::Save();
        }

        /* Bow, large quiver, 50 arrows, fire/ice/light arrows and their bow+arrow item entries (IsGet, PouchData
           StockNum, HavePlayedGetEvent), and a magic meter for the elemental arrows. Hashes = murmur3 of the names. */
        void GiveArrows() {
            struct G { gamedata::Kind k; u32 hash; u32 value; };
            static constexpr G Gives[] = {
                {gamedata::Bool, 0x69ec28be, 1}, {gamedata::Int, 0x938d56bf, 1}, {gamedata::Bool, 0x5a25d660, 1},   /* Weapon_Range_Bow */
                {gamedata::Bool, 0x21985b09, 1}, {gamedata::Int, 0xd331c7da, 1}, {gamedata::Bool, 0x07e6df1d, 1},   /* Item_Quiver_Large */
                {gamedata::Bool, 0x572701ea, 1}, {gamedata::Int, 0x518ec74b, 50}, {gamedata::Bool, 0xe60ecb10, 1},  /* Item_Arrow_Normal */
                {gamedata::Bool, 0x4db7eae0, 1}, {gamedata::Int, 0x5e529ab9, 1}, {gamedata::Bool, 0x4ff00a5e, 1},   /* Item_Arrow_Fire */
                {gamedata::Bool, 0x5c8f3099, 1}, {gamedata::Int, 0x40735a8d, 1}, {gamedata::Bool, 0xa2ec3d6f, 1},   /* Item_Arrow_Ice */
                {gamedata::Bool, 0x8637bab4, 1}, {gamedata::Int, 0xbfb285c8, 1}, {gamedata::Bool, 0x0e0f988c, 1},   /* Item_Arrow_Light */
                {gamedata::Bool, 0xf9fe4ffc, 1}, {gamedata::Int, 0xe32ad20f, 1}, {gamedata::Bool, 0x48a03e62, 1},   /* Pouch_Range_BowAndArrow_Fire */
                {gamedata::Bool, 0x0989e62d, 1}, {gamedata::Int, 0x667c7ba3, 1}, {gamedata::Bool, 0x6a86b26e, 1},   /* Pouch_Range_BowAndArrow_Ice */
                {gamedata::Bool, 0xb03ae135, 1}, {gamedata::Int, 0x28298287, 1}, {gamedata::Bool, 0x9b869c05, 1},   /* Pouch_Range_BowAndArrow_Light */
            };
            int ok = 0, n = int(sizeof(Gives) / sizeof(Gives[0]));
            for (const auto& g : Gives) ok += gamedata::Set(g.k, g.hash, g.value);
            inventory::RefillMagic();
            Fmt m; m.S("bow + arrows given: ").I(ok).S("/").I(n).S(" flags set (bow is adult only; save to keep)");
            SetStatus(ok ? m.b : "game data not found yet, try again");
        }

        /* Age = game data Sequence_IsChildhood; maps with _Child/_Adult versions are reloaded in the other one
           (Travel, current spawn point), other maps are reloaded as they are so the new age takes effect. */
        void SwitchAge() {
            u32 child = 1;
            char map[64] = {}, spawn[64] = {}, target[64];
            if (!gamedata::Get(gamedata::Bool, 0xcea220d3, &child) || !gamedata::GetString(gamedata::StrMap, map, sizeof(map)) || !map[0]) {
                SetStatus("game data not found yet, try again");
                return;
            }
            gamedata::GetString(gamedata::StrSpawn, spawn, sizeof(spawn));
            int n = int(strlen(map));
            const char* alt = strstr(map, "_Adult_Alternative");
            if (alt) n = int(alt - map);
            int k = 0;
            for (; k < n && k < 50; k++) target[k] = map[k];
            target[k] = 0;
            if (k >= 6 && !strcmp(target + k - 6, "_Child")) { target[k - 6] = 0; strcat(target, "_Adult"); }
            else if (k >= 6 && !strcmp(target + k - 6, "_Adult")) { target[k - 6] = 0; strcat(target, "_Child"); }
            gamedata::Set(gamedata::Bool, 0xcea220d3, child ? 0 : 1);
            travel::Arm(target, spawn, "Dm_SY_BancChangeArrive");
            Fmt m; m.S(child ? "switching to adult: " : "switching to child: ").S(target);
            SetStatus(m.b);
        }

        void LoadSettings() {
            settings::Load();
            s_Hud = settings::GetInt("hud", 0);
            s_Pins = u32(settings::GetInt("hud_pins", int(s_Pins)));
            s_Ctrl = settings::GetInt("hud_controller", 0) % 3;
            s_Corner = settings::GetInt("hud_corner", 0) & 3;
            s_PinWatches = settings::GetInt("hud_watches", 0);
            if (s_PinWatches < 0 || s_PinWatches > watches::Max) s_PinWatches = 0;
            s_Combo = settings::GetInt("combo", 0);
            if (s_Combo < 0 || s_Combo >= int(sizeof(Combos) / sizeof(Combos[0]))) s_Combo = 0;
            pad::SetComboHold(Combos[s_Combo].hold);
            s_RetryMode = settings::GetInt("retry", 0);
            s_RepeatChoice = settings::GetInt("repeat", 0);
            if (s_RepeatChoice < 0 || s_RepeatChoice >= int(sizeof(RepeatChoices) / sizeof(RepeatChoices[0]))) s_RepeatChoice = 0;
            s_MoonJump = settings::GetInt("moonjump", 0);
            s_Air.airJump = settings::GetInt("airjump", 0);
            s_Air.steer = settings::GetInt("steer", 0);
            s_Air.hover = settings::GetInt("hover", 0);
            s_Air.launchSpeed = settings::GetFloat("air_launch", 6.5f);
            if (s_Air.launchSpeed == 4.5f) s_Air.launchSpeed = 6.5f;
            s_Air.gravityPerFrame = settings::GetFloat("air_gravity", 0.93f);
            s_Air.steerSpeed = settings::GetFloat("air_steer_speed", 4.0f);
            collview::SetEnabled(settings::GetInt("view", 0));
            if (settings::GetInt("novoid", 0)) params::SetNoVoid(true);
            voidmap::SetLive(settings::GetInt("void_grid", 0));
            if (int r = settings::GetInt("enemy_hp", 0)) { enemyhp::SetRange(float(r)); enemyhp::SetEnabled(true); }
            collview::SetKindMask(u32(settings::GetInt("view_mask", int(collview::KindMask()))));
            collview::SetRange(float(settings::GetInt("view_range", 40)));
            collview::SetThickness(settings::GetInt("view_width", 2));
            collview::SetFloorHighlight(settings::GetInt("view_floor", 1));
            collview::SetShowInactive(settings::GetInt("view_inactive", 1));
            platform::SetSize(float(settings::GetInt("platform_size", 4)));
            bombchu::SetTrack(settings::GetInt("chu_track", 1));
            bombchu::SetAim(settings::GetInt("chu_aim", bombchu::AimHolding));
            bombchu::SetSpeed(settings::GetFloat("chu_speed", 5.0f));
            bombchu::SetFuse(settings::GetFloat("chu_fuse", 7.0f));
            terrain::SetMask(u32(settings::GetInt("terrain_mask", int(terrain::Mask()))));
            terrain::SetRange(float(settings::GetInt("terrain_range", 12)));
            collview::SetFillRange(float(settings::GetInt("fill_range", 0)));
            collview::SetFillStride(settings::GetInt("fill_stride", 6));
            for (int i = 0; i < Slots; i++) {
                char key[8] = {'p', 'o', 's', char('1' + i), 0};
                const char* v = settings::Get(key);
                if (!v) continue;
                float f[3];
                int k = 0;
                for (; k < 3; k++) {
                    if (!settings::ParseFloat(v, f[k])) break;
                    if (*v == ',') v++;
                }
                if (k == 3) { memcpy(s_Slots[i], f, sizeof(f)); s_SlotUsed[i] = true; }
            }
            watches::Reload();
        }

        void Enter(Page p) {
            s_PageCursor[int(s_Page)] = s_Cursor;
            s_Page = p;
            s_Cursor = s_PageCursor[int(p)];
            if (p == Page::Tas) ListFiles();
            if (p == Page::Actors) lists::Enter(lists::Kind::Actors);
            if (p == Page::Spawner) lists::Enter(lists::Kind::Spawner);
            if (p == Page::Flags) lists::Enter(lists::Kind::Flags);
            if (p == Page::Travel) lists::Enter(lists::Kind::Travel);
            if (p == Page::Collision && collision::ScanPercent() < 0) collision::StartScan(40.0f);
        }

        void SaveRecording() {
            u64 size = 0;
            const char* text = pad::RecordStop(&size);
            char path[128];
            for (int i = 1; i < 1000; i++) {
                Fmt f; f.S(sdfs::TasDir).S("/rec").I(i).S(".txt");
                memcpy(path, f.b, sizeof(path));
                if (!sdfs::Exists(path)) break;
            }
            bool ok = sdfs::WriteAll(path, text, size);
            Fmt s; s.S(ok ? "saved " : "save failed ").S(path + 13);
            SetStatus(s.b);
            ListFiles();
        }

        void Activate() {
            switch (s_Page) {
                case Page::Main:
                    if (s_Cursor == 0) Enter(Page::Link);
                    else if (s_Cursor == 1) Enter(Page::Tas);
                    else if (s_Cursor == 2) Enter(Page::Actors);
                    else if (s_Cursor == 3) Enter(Page::Spawner);
                    else if (s_Cursor == 4) Enter(Page::Flags);
                    else if (s_Cursor == 5) Enter(Page::View);
                    else if (s_Cursor == 6) { freecam::SetActive(!freecam::Active()); SetStatus(freecam::Status()); if (freecam::Active()) Toggle(); }
                    else if (s_Cursor == 7) Enter(Page::Travel);
                    else if (s_Cursor == 8) Enter(Page::Watches);
                    else if (s_Cursor == 9) Enter(Page::Settings);
                    else if (s_Cursor == 10) Enter(Page::Inventory);
                    else if (s_Cursor == 11) { s_PlatformBack = Page::Main; Enter(Page::Platform); }
                    else Toggle();
                    break;
                case Page::Tas:
                    if (s_Cursor == 0) {
                        if (pad::Recording()) SaveRecording();
                        else { s_PendingRecord = true; SetStatus("recording"); Toggle(); }
                    } else if (s_Cursor == 1) {
                        pad::Stop();
                        SetStatus("playback stopped");
                    } else if (s_Cursor == 2) {
                        ListFiles();
                        SetStatus(s_FileCount < 0 ? "sd card unavailable" : "list refreshed");
                    } else if (s_Cursor == 3) {
                        s_RetryMode = !s_RetryMode;
                        SetStatus(s_RetryMode ? (s_SlotUsed[0] ? "retry mode on" : "retry mode on: save position 1 first") : "retry mode off");
                        SaveSettings();
                    } else {
                        int i = s_Cursor - 4;
                        Fmt path; path.S(sdfs::TasDir).S("/").S(s_Files[i]);
                        u32 delay = 0;
                        if (s_RetryMode && s_SlotUsed[0] && game::Teleport(s_Slots[0])) delay = 4;
                        s32 n = pad::PlayFile(path.b, delay);
                        if (n > 0) {
                            int k = 0;
                            for (; path.b[k] && k < 95; k++) s_LastFile[k] = path.b[k];
                            s_LastFile[k] = 0;
                            int choice = RepeatChoices[s_RepeatChoice];
                            s_RepeatsLeft = s_RetryMode ? (choice ? choice - 1 : -1) : 0;
                        }
                        Fmt s;
                        if (n > 0) { s.S("playing ").S(s_Files[i]); Toggle(); }
                        else s.S("load failed: ").S(s_Files[i]);
                        SetStatus(s.b);
                    }
                    break;
                case Page::View:
                    if (s_Cursor == ViewOn) collview::SetEnabled(!collview::Enabled());
                    else if (s_Cursor == ViewRange) {
                        int n = sizeof(Ranges) / sizeof(Ranges[0]), i = 0;
                        while (i < n && Ranges[i] <= int(collview::Range())) i++;
                        collview::SetRange(float(Ranges[i % n]));
                    } else if (s_Cursor == ViewWidth) collview::SetThickness(collview::Thickness() % 4 + 1);
                    else if (s_Cursor == ViewFloor) collview::SetFloorHighlight(!collview::FloorHighlight());
                    else if (s_Cursor == ViewInactive) collview::SetShowInactive(!collview::ShowInactive());
                    else if (s_Cursor == ViewZonesItem) { Enter(Page::ViewZones); break; }
                    else if (s_Cursor == ViewSurfacesItem) { Enter(Page::ViewSurfaces); break; }
                    else if (s_Cursor == ViewPieces) { Enter(Page::Collision); break; }
                    SaveSettings();
                    break;
                case Page::ViewZones:
                    collview::SetKindMask(collview::KindMask() ^ (1u << s_Cursor));
                    SaveSettings();
                    break;
                case Page::ViewSurfaces:
                    if (s_Cursor == SurfRange) {
                        int n = sizeof(TerrainRanges) / sizeof(TerrainRanges[0]), i = 0;
                        while (i < n && TerrainRanges[i] <= int(terrain::Range())) i++;
                        terrain::SetRange(float(TerrainRanges[i % n]));
                    } else if (s_Cursor == SurfFill) {
                        int n = sizeof(FillRanges) / sizeof(FillRanges[0]), i = 0;
                        while (i < n && FillRanges[i] <= int(collview::FillRange())) i++;
                        collview::SetFillRange(float(FillRanges[i % n]));
                    } else if (s_Cursor == SurfStride) {
                        collview::SetFillStride(collview::FillStride() >= 12 ? 3 : collview::FillStride() + 3);
                    } else if (s_Cursor == SurfGrip) {
                        terrain::SetGripView(!terrain::GripView());
                        SetStatus(terrain::GripView() ? "grip view: green Link stands, red slides down, yellow iron boots hold / ice (needs Show on; floor line shows the slope)" : "grip view off");
                    } else if (s_Cursor == SurfProbe) {
                        terrain::SetProbeView(!terrain::ProbeView());
                        SetStatus(terrain::ProbeView() ? "probe view: green = void point follows Link there, yellow = partly, red = invisible to it (needs View on)" : "probe view off");
                    } else terrain::SetMask(terrain::Mask() ^ (1u << (s_Cursor - SurfCat0)));
                    SaveSettings();
                    break;
                case Page::Collision:
                    if (s_Cursor < s_CollShown) SetStatus(collision::Toggle(s_CollList[s_Cursor].rec) ? "toggled (move Link to wake physics)" : "toggle failed");
                    break;
                case Page::Settings:
                    switch (s_Cursor) {
                        case SetHud: s_Hud = !s_Hud; break;
                        case SetCorner: s_Corner = (s_Corner + 1) & 3; break;
                        case SetInputs: s_Pins ^= PinInputs; break;
                        case SetCtrl: s_Ctrl = (s_Ctrl + 1) % 3; break;
                        case SetPos: s_Pins ^= PinPos; break;
                        case SetVel: s_Pins ^= PinVel; break;
                        case SetHealth: s_Pins ^= PinHealth; break;
                        case SetFrame: s_Pins ^= PinFrame; break;
                        case SetFloor: s_Pins ^= PinFloor; break;
                        case SetVoid: s_Pins ^= PinVoid; break;
                        case SetProbe: s_Pins ^= PinProbe; break;
                        case SetProbeCount: s_Pins ^= PinProbeCount; break;
                        case SetWatches: s_PinWatches = (s_PinWatches + 1) % (watches::Max + 1); break;
                        case SetCombo:
                            s_Combo = (s_Combo + 1) % int(sizeof(Combos) / sizeof(Combos[0]));
                            pad::SetComboHold(Combos[s_Combo].hold);
                            break;
                        default: {
                            int n = watches::Reload();
                            Fmt f; if (n < 0) f.S("watches.txt not found"); else f.S("loaded ").I(n).S(" watches");
                            SetStatus(f.b);
                        }
                    }
                    SaveSettings();
                    break;
                case Page::Link:
                    if (s_Cursor == HubPos) Enter(Page::LinkPos);
                    else if (s_Cursor == HubGround) Enter(Page::Ground);
                    else if (s_Cursor == HubMove) Enter(Page::LinkMove);
                    else if (s_Cursor == HubVoid) Enter(Page::LinkVoid);
                    else if (s_Cursor == HubStuff) Enter(Page::LinkStuff);
                    else if (s_Cursor == HubChu) Enter(Page::Bombchu);
                    else { game::FindPhysics(true); SetStatus("physics scan started"); }
                    break;
                case Page::LinkPos: case Page::LinkMove: case Page::LinkVoid: case Page::LinkStuff: {
                    const int cur = LinkCursorItem();
                    if (cur < 0) break;
                    if (cur <= LinkLoad2) {
                        int slot = cur / 2;
                        if ((cur & 1) == 0) {
                            auto li = game::ReadLink();
                            if (li.valid) {
                                memcpy(s_Slots[slot], li.pos, sizeof(li.pos));
                                s_SlotUsed[slot] = true;
                                SaveSettings();
                                game::FindPhysics(false);
                                SetStatus(game::PhysicsCount() ? "position saved" : "position saved (physics scan running)");
                            } else SetStatus("Link not found");
                        } else if (s_SlotUsed[slot]) {
                            SetStatus(game::Teleport(s_Slots[slot]) ? "position loaded" : "physics scan running, try again");
                        } else SetStatus("slot is empty");
                    } else if (cur == LinkRefill) {
                        SetStatus(game::RefillHealth() ? "health refilled" : "health not found");
                    } else if (cur == LinkMoon) {
                        s_MoonJump = !s_MoonJump;
                        SetStatus(s_MoonJump ? "moon jump on: hold X" : "moon jump off");
                        SaveSettings();
                    } else if (cur == LinkAirJump) {
                        s_Air.airJump = !s_Air.airJump;
                        SetStatus(s_Air.airJump ? "air jump on: press X in the air" : "air jump off");
                        SaveSettings();
                    } else if (cur == LinkSteer) {
                        s_Air.steer = !s_Air.steer;
                        SetStatus(s_Air.steer ? "air steering on" : "air steering off");
                        SaveSettings();
                    } else if (cur == LinkHoverBoots) {
                        gear::SetHoverBoots(!gear::HoverBoots());
                        SetStatus(gear::Status());
                    } else if (cur == LinkHover) {
                        s_Air.hover = !s_Air.hover;
                        SetStatus(s_Air.hover ? "hover on: Link keeps his height in the air (turn on no void-out too)" : "hover off");
                        SaveSettings();
                    } else if (cur == LinkNoVoid) {
                        params::SetNoVoid(!params::NoVoid());
                        SetStatus(params::NoVoid() ? (params::Found() ? "no void-out on" : "no void-out on (finding the player parameters)") : "no void-out off");
                        SaveSettings();
                    } else if (cur == LinkVoidGrid) {
                        voidmap::SetLive(!voidmap::LiveOn());
                        SetStatus(voidmap::LiveOn() ? "void grid on: green safe, yellow close, red X = void in the air (refreshes every ~1.5 s)" : "void grid off");
                        SaveSettings();
                    } else if (cur == LinkEnemyHp) {
                        /* off -> 30 -> 60 -> 120 -> off */
                        if (!enemyhp::Enabled()) { enemyhp::SetRange(30); enemyhp::SetEnabled(true); }
                        else if (enemyhp::Range() < 60) enemyhp::SetRange(60);
                        else if (enemyhp::Range() < 120) enemyhp::SetRange(120);
                        else enemyhp::SetEnabled(false);
                        SetStatus(enemyhp::Enabled() ? "enemy HP shown above enemies (current/max, refreshes every 30 frames)" : "enemy HP off");
                        SaveSettings();
                    } else if (cur == LinkSling) {
                        slingshot::SetEnabled(!slingshot::Enabled());
                        SetStatus(slingshot::Enabled() ? "slingshot light arrows on: scanning; then die + Continue so Link rebuilds his projectiles" : "slingshot light arrows off (restored)");
                    } else if (cur == LinkLightReact) {
                        lightreact::SetForce(!lightreact::Force());
                        SetStatus(lightreact::Force() ? "any hit counts as a light arrow for bosses with a light arrow reaction (Ganondorf)" : "light arrow forcing off (still logging)");
                    } else if (cur == LinkMagic) {
                        /* PlayerStatus.MPMax / MP plus the magic meter object; 240 = one meter, 480 = double */
                        u32 mx = 0;
                        if (!gamedata::Ready()) SetStatus("game data not found yet, try again");
                        else {
                            inventory::RefillMagic();
                            gamedata::Get(gamedata::Int, 0x12d63a97, &mx);
                            Fmt m; m.S("magic refilled: ").I(s32(mx)).S(" (240 = one meter, 480 = double)");
                            SetStatus(m.b);
                        }
                    } else if (cur == LinkArrows) {
                        GiveArrows();
                    } else if (cur == LinkAge) {
                        SwitchAge();
                    } else if (cur == LinkPlatform) {
                        s_PlatformBack = Page::LinkMove;
                        Enter(Page::Platform);
                    }
                    break;
                }
                case Page::Inventory:
                    SetStatus(inventory::Activate(s_Cursor));
                    break;
                case Page::Ground:
                    if (s_Cursor == 0) {
                        int n = sizeof(TerrainRanges) / sizeof(TerrainRanges[0]), i = 0;
                        while (i < n && TerrainRanges[i] <= int(terrain::Range())) i++;
                        terrain::SetRange(float(TerrainRanges[i % n]));
                        SaveSettings();
                    } else if (s_Cursor - 1 < s_GroundCount) {
                        const auto& g = s_Ground[s_Cursor - 1];
                        float p[3] = {g.pos[0], g.pos[1] + 0.1f, g.pos[2]};
                        SetStatus(game::Teleport(p) ? "teleported onto that ground" : "physics scan running, try again");
                    }
                    break;
                case Page::Bombchu:
                    if (s_Cursor == ChuAim) { bombchu::SetAim((bombchu::Aim() + 1) % bombchu::AimModeCount); SaveSettings(); }
                    else if (s_Cursor == ChuTrack) { bombchu::SetTrack(!bombchu::Track()); SaveSettings(); }
                    else if (s_Cursor == ChuSpeed) {
                        int n = sizeof(ChuSpeeds) / sizeof(ChuSpeeds[0]), i = 0;
                        while (i < n && ChuSpeeds[i] <= bombchu::Speed() + 0.01f) i++;
                        bombchu::SetSpeed(ChuSpeeds[i % n]);
                        SaveSettings();
                    } else if (s_Cursor == ChuFuse) {
                        int n = sizeof(ChuFuses) / sizeof(ChuFuses[0]), i = 0;
                        while (i < n && ChuFuses[i] <= bombchu::Fuse() + 0.01f) i++;
                        bombchu::SetFuse(ChuFuses[i % n]);
                        SaveSettings();
                    } else { bombchu::Clear(); SetStatus(bombchu::Status()); }
                    break;
                case Page::Platform:
                    if (s_Cursor == PlatPlace) platform::Place();
                    else if (s_Cursor == PlatRemove) platform::RemoveAll();
                    else {
                        int n = sizeof(PlatSizes) / sizeof(PlatSizes[0]), i = 0;
                        while (i < n && PlatSizes[i] <= int(platform::Size())) i++;
                        platform::SetSize(float(PlatSizes[i % n]));
                        SaveSettings();
                    }
                    SetStatus(platform::Status());
                    break;
                default: break;
            }
        }

        void Back() {
            if (s_Page == Page::Main) Toggle();
            else if (s_Page == Page::Collision || s_Page == Page::ViewZones || s_Page == Page::ViewSurfaces) Enter(Page::View);
            else if (s_Page == Page::Ground || s_Page == Page::Bombchu || s_Page == Page::LinkPos || s_Page == Page::LinkMove || s_Page == Page::LinkVoid || s_Page == Page::LinkStuff) Enter(Page::Link);
            else if (s_Page == Page::Platform) Enter(s_PlatformBack);
            else Enter(Page::Main);
        }

        bool Pressed(u64 now, u64 bit) { return (now & bit) && !(s_Prev & bit); }

        bool ListPage(lists::Kind* k) {
            if (s_Page == Page::Actors) { *k = lists::Kind::Actors; return true; }
            if (s_Page == Page::Spawner) { *k = lists::Kind::Spawner; return true; }
            if (s_Page == Page::Flags) { *k = lists::Kind::Flags; return true; }
            if (s_Page == Page::Travel) { *k = lists::Kind::Travel; return true; }
            return false;
        }

        void HandleInput() {
            u64 now = pad::LatestReal().buttons;
            lists::Kind lk;
            if (ListPage(&lk)) {
                if (!lists::Input(lk, now, s_Prev)) {
                    if (s_Page == Page::Travel && travel::Armed()) { SetStatus(travel::Status()); Toggle(); }
                    else Back();
                }
                s_Prev = now;
                return;
            }
            int count = ItemCount();
            bool up = Pressed(now, pad::Up), down = Pressed(now, pad::Down);
            /* Hold to repeat. */
            if (now & (pad::Up | pad::Down)) {
                if (++s_RepeatFrames > 12 && (s_RepeatFrames & 1)) { up = now & pad::Up; down = now & pad::Down; }
            } else {
                s_RepeatFrames = 0;
            }
            if (count) {
                if (up) s_Cursor = (s_Cursor + count - 1) % count;
                if (down) s_Cursor = (s_Cursor + 1) % count;
            }
            if (s_Page == Page::Collision) {
                if (Pressed(now, pad::X)) { Fmt f; f.S("disabled ").I(collision::DisableWithin(5.0f)).S(" pieces within 5 m"); SetStatus(f.b); }
                if (Pressed(now, pad::Y)) { Fmt f; f.S("restored ").I(collision::RestoreAll()).S(" pieces"); SetStatus(f.b); }
                if (Pressed(now, pad::R)) { collision::StartScan(40.0f); SetStatus("rescanning collision"); }
                if (Pressed(now, pad::ZL)) { collision::StopScan(); SetStatus("scan stopped"); }
            }
            if (s_Page == Page::Tas) {
                int nChoices = sizeof(RepeatChoices) / sizeof(RepeatChoices[0]);
                if (Pressed(now, pad::Right)) { s_RepeatChoice = (s_RepeatChoice + 1) % nChoices; SaveSettings(); }
                if (Pressed(now, pad::Left)) { s_RepeatChoice = (s_RepeatChoice + nChoices - 1) % nChoices; SaveSettings(); }
            }
            if ((s_Page == Page::Link || s_Page == Page::LinkPos) && Pressed(now, pad::ZL) && game::PhysicsScanPercent() >= 0) { game::StopPhysicsScan(); SetStatus("physics scan stopped"); }
            if (Pressed(now, pad::A)) Activate();
            else if (Pressed(now, pad::B)) Back();
            s_Prev = now;
        }

        void Item(int row, int index, const char* text, u32 color = White) {
            if (s_Cursor == index) overlay::Highlight(row, CursorBg);
            overlay::Put(2, row, text, color);
        }

        /* A Link item: drawn only on the sub-page that lists it, at its place in that list. */
        void LItem(int& row, int id, const char* text, u32 color = White) {
            int n;
            const LinkItem* t = LinkTable(s_Page, &n);
            for (int k = 0; k < n; k++)
                if (t[k] == id) { Item(row++, k, text, color); return; }
        }

        void DrawLink(int& row) {
            auto li = game::ReadLink();
            if (!li.valid) { overlay::Put(2, row++, "Link object not found", Red); return; }
            Fmt a; a.S("obj ").H(li.obj); overlay::Put(2, row++, a.b, Gray);
            Fmt p; p.S("pos ").F(li.pos[0]).S("  ").F(li.pos[1]).S("  ").F(li.pos[2]); overlay::Put(2, row++, p.b);
            Fmt d; d.S("disp ").F(li.display[0]).S("  ").F(li.display[1]).S("  ").F(li.display[2]); overlay::Put(2, row++, d.b, Gray);
            Fmt v; v.S("vel ").F(li.vel[0]).S("  ").F(li.vel[1]).S("  ").F(li.vel[2]); overlay::Put(2, row++, v.b);
            Fmt s; s.S("state ").H(li.stateBits).S((li.stateBits & 0x40) ? "  in air" : "  grounded"); overlay::Put(2, row++, s.b);
        }

        void Draw() {
            overlay::Clear();
            Fmt title; title.S("oottools  frame ").I(GetFrame());
            if (pad::Recording()) title.S("  REC ").I(pad::RecordFrames());
            if (pad::GetTasState() == pad::TasState::Playing) title.S("  TAS ").I(pad::GetTasFrame()).S("/").I(pad::GetTasLength());
            if (control::Paused()) title.S("  PAUSED");
            overlay::Put(1, 0, title.b, Yellow);
            int row = 2;
            switch (s_Page) {
                case Page::Main:
                    Item(row++, 0, "Link");
                    Item(row++, 1, "TAS");
                    Item(row++, 2, "Actors");
                    Item(row++, 3, "Spawner");
                    Item(row++, 4, "Flags");
                    Item(row++, 5, "Collision view");
                    Item(row++, 6, freecam::Active() ? "Freecam: ON" : "Freecam", freecam::Active() ? Green : White);
                    Item(row++, 7, "Travel (any map / spawn point)");
                    Item(row++, 8, "Watches");
                    Item(row++, 9, "Settings");
                    Item(row++, 10, "Inventory (give items, upgrades, songs, quest items)");
                    Item(row++, 11, platform::Count() ? "Platform (invisible floor): placed" : "Platform (invisible floor)", platform::Count() ? Green : White);
                    Item(row++, 12, "Close");
                    break;
                case Page::Link: case Page::LinkPos: case Page::LinkMove: case Page::LinkVoid: case Page::LinkStuff: {
                    overlay::Put(1, row++, s_Page == Page::LinkPos ? "Link > Positions" : s_Page == Page::LinkMove ? "Link > Movement"
                                           : s_Page == Page::LinkVoid ? "Link > Void" : s_Page == Page::LinkStuff ? "Link > Items and stats" : "Link", Yellow);
                    DrawLink(row);
                    s32 hp = 0, max = 0;
                    Fmt h; h.S("health ");
                    if (game::ReadHealth(&hp, &max)) h.I(hp).S("/").I(max).S(" quarters"); else h.S("not found");
                    Fmt ph; ph.S("  physics records ").I(game::PhysicsCount());
                    if (game::PhysicsScanPercent() >= 0) ph.S(" (scanning ").I(game::PhysicsScanPercent()).S("%, ZL stops)");
                    h.S(ph.b);
                    overlay::Put(2, row++, h.b, Gray);
                    if (s_Page == Page::Link) {
                        Item(row++, HubPos, "Positions (save / load)...");
                        Item(row++, HubGround, "Ground nearby (where Link can stand, xyz)...");
                        Item(row++, HubMove, "Movement (moon jump, air jump, hover, platform)...");
                        Item(row++, HubVoid, "Void (no void-out, void grid, void anchor)...");
                        Item(row++, HubStuff, "Items and stats (health, magic, arrows, age, enemy HP)...");
                        Item(row++, HubChu, bombchu::Aim() != bombchu::AimOff ? "Bombchu aim line...: on" : "Bombchu aim line...", bombchu::Aim() != bombchu::AimOff ? Green : White);
                        Item(row++, HubRescan, "Rescan physics records");
                        break;
                    }
                    for (int i = 0; i < Slots; i++) {
                        Fmt sv; sv.S("Save position ").I(i + 1);
                        if (s_SlotUsed[i]) sv.S("  (").F(s_Slots[i][0], 1).S(", ").F(s_Slots[i][1], 1).S(", ").F(s_Slots[i][2], 1).S(")");
                        LItem(row, LinkSave0 + i * 2, sv.b);
                        Fmt ld; ld.S("Load position ").I(i + 1);
                        LItem(row, LinkLoad0 + i * 2, ld.b, s_SlotUsed[i] ? Green : Gray);
                    }
                    LItem(row, LinkRefill, "Refill health");
                    LItem(row, LinkMoon, s_MoonJump ? "Moon jump: ON (hold X)" : "Moon jump: off", s_MoonJump ? Green : White);
                    LItem(row, LinkAirJump, s_Air.airJump ? "Air jump (v2): ON  X in the air" : "Air jump (v2): off", s_Air.airJump ? Green : White);
                    LItem(row, LinkSteer, s_Air.steer ? "Air steering: ON" : "Air steering: off", s_Air.steer ? Green : White);
                    LItem(row, LinkHoverBoots, gear::HoverBoots() ? "Hover boots (any age, no time limit): ON" : "Hover boots (any age, no time limit): off", gear::HoverBoots() ? Green : White);
                    LItem(row, LinkPlatform, platform::Count() ? "Platform (invisible floor)...: placed" : "Platform (invisible floor)...", platform::Count() ? Green : White);
                    LItem(row, LinkHover, s_Air.hover ? "Hold height in air: ON" : "Hold height in air: off", s_Air.hover ? Green : White);
                    {
                        Fmt nv; nv.S(params::NoVoid() ? "No void-out (fall timer off): ON" : "No void-out (fall timer off): off");
                        if (params::ScanPercent() >= 0) nv.S("  finding ").I(params::ScanPercent()).S("%");
                        else if (params::NoVoid()) nv.S("  blocks ").I(params::Found());
                        LItem(row, LinkNoVoid, nv.b, params::NoVoid() ? Green : White);
                    }
                    LItem(row, LinkVoidGrid, voidmap::LiveOn() ? "Live void grid around Link (in-air safety): ON" : "Live void grid around Link (in-air safety): off",
                         voidmap::LiveOn() ? Green : White);
                    {
                        Fmt eh; eh.S("Enemy HP above enemies: ");
                        if (enemyhp::Enabled()) eh.S("ON, range ").I(int(enemyhp::Range())).S("  (").I(enemyhp::Count()).S(" near)");
                        else eh.S("off");
                        LItem(row, LinkEnemyHp, eh.b, enemyhp::Enabled() ? Green : White);
                    }
                    {
                        Fmt lr; lr.S("Any hit counts as light arrow (bosses): ").S(lightreact::Force() ? "ON" : "off")
                            .S("  logged ").I(lightreact::Logged()).S(" forced ").I(lightreact::Forced());
                        LItem(row, LinkLightReact, lr.b, lightreact::Force() ? Green : White);
                    }
                    {
                        u32 mp = 0, mx = 0;
                        Fmt mg; mg.S("Refill magic");
                        if (gamedata::Get(gamedata::Int, 0x76b18200, &mp) && gamedata::Get(gamedata::Int, 0x12d63a97, &mx)) mg.S("  (").I(s32(mp)).S("/").I(s32(mx)).S(")");
                        LItem(row, LinkMagic, mg.b, White);
                        LItem(row, LinkArrows, "Give bow, quiver and all arrows (fire, ice, light)", White);
                        u32 child = 1;
                        bool known = gamedata::Get(gamedata::Bool, 0xcea220d3, &child);
                        Fmt ag; ag.S("Switch age (reloads the map): now ").S(!known ? "?" : child ? "child" : "adult");
                        LItem(row, LinkAge, ag.b, White);
                    }
                    {
                        Fmt sl; sl.S("Slingshot fires light arrows (test): ");
                        if (!slingshot::Enabled()) sl.S("off");
                        else if (slingshot::ScanPercent() >= 0) sl.S("scanning ").I(slingshot::ScanPercent()).S("%");
                        else sl.S("ON, paths ").I(slingshot::Paths()).S(", hit ").I(slingshot::Entries());
                        sl.S("  shots ").I(slingshot::ShotCalls());
                        LItem(row, LinkSling, sl.b, slingshot::Enabled() ? Green : White);
                    }
                    if (s_Page == Page::LinkVoid) {
                        abyss::Anchor an;
                        if (abyss::GetAnchor(&an) && an.valid) {
                            Fmt va; va.S("void anchor ").F(an.point[0], 1).S(" ").F(an.point[1], 1).S(" ").F(an.point[2], 1)
                                .S("  sideways ").F(an.sideways, 2).S(" / 8");
                            u32 fz = abyss::FramesFrozen();
                            if (fz <= 1) va.S("  LIVE"); else va.S("  frozen ").I(fz).S("f");
                            overlay::Put(2, row++, va.b, an.sideways >= abyss::VoidRadius ? Red : an.sideways >= 6 ? Yellow : Green);
                            auto fl = terrain::Under(an.point);
                            char desc[80];
                            terrain::Describe(fl, desc, sizeof(desc));
                            Fmt sf; sf.S("  ground at anchor: ").S(desc);
                            overlay::Put(2, row++, sf.b, Gray);
                            {
                                const auto& ap = anchorprobe::Last();
                                Fmt cf; cf.S("  probe: ").S(ap.moved ? "point replaced" : "point kept").S("  3d ").F(ap.distance, 2)
                                    .S("  hit attr ").H(ap.hitAttr).S("  updates ").I(s32(anchorprobe::Moves())).S("/").I(s32(anchorprobe::Calls()));
                                overlay::Put(2, row++, cf.b, Gray);
                            }
                            bool off = an.skip1c54 || an.skip37c || an.state7e8 == 2;
                            Fmt sk; sk.S("  void check: ").S(off ? "OFF" : "on").S("  [1c54 ").I(an.skip1c54).S("] [37c ").I(an.skip37c).S("] [7e8 ").I(an.state7e8).S("]");
                            overlay::Put(2, row++, sk.b, off ? Green : Gray);
                        }
                    }
                    if (s_Page == Page::LinkVoid && abyss::Count()) {
                        const auto& e = abyss::Last();
                        Fmt ab; ab.S("last abyss: type ").I(e.type).S(e.blocked ? " (blocked)" : "").S(" at ").F(e.pos[0], 1).S(" ").F(e.pos[1], 1).S(" ").F(e.pos[2], 1)
                            .S("  fall ").F(e.fallMeasure, 2).S("  f28 ").H(e.flags28).S(" f13e8 ").H(e.flags13e8);
                        overlay::Put(2, row++, ab.b, Gray);
                    }
                    break;
                }
                case Page::Tas: {
                    overlay::Put(1, row++, "TAS  (sd:/oottools/tas)", Yellow);
                    Item(row++, 0, pad::Recording() ? "Stop recording and save" : "Start recording", pad::Recording() ? Red : White);
                    Item(row++, 1, "Stop playback");
                    Item(row++, 2, "Refresh list");
                    Item(row++, 3, s_RetryMode ? "Retry mode: ON (load position 1, then play)" : "Retry mode: off", s_RetryMode ? Green : White);
                    {
                        Fmt rp; rp.S("  repeats (Left/Right): ");
                        if (RepeatChoices[s_RepeatChoice]) rp.I(RepeatChoices[s_RepeatChoice]); else rp.S("until stopped");
                        if (s_RepeatsLeft) { rp.S("  left "); if (s_RepeatsLeft < 0) rp.S("inf"); else rp.I(s_RepeatsLeft); }
                        overlay::Put(2, row++, rp.b, Gray);
                    }
                    if (s_FileCount < 0) overlay::Put(2, row++, "sd card unavailable", Red);
                    for (int i = 0; i < s_FileCount && row < overlay::Rows - 2; i++) {
                        Fmt f; f.S("play ").S(s_Files[i]);
                        Item(row++, 4 + i, f.b, Green);
                    }
                    break;
                }
                case Page::Actors: lists::Draw(lists::Kind::Actors, row); break;
                case Page::Spawner: lists::Draw(lists::Kind::Spawner, row); break;
                case Page::Flags: lists::Draw(lists::Kind::Flags, row); break;
                case Page::Travel: lists::Draw(lists::Kind::Travel, row); break;
                case Page::View: {
                    overlay::Put(1, row++, "Collision view (drawn over the game)", Yellow);
                    {
                        Fmt m; m.S("map ").S(collview::Map()[0] ? collview::Map() : "?");
                        if (collview::Loaded() < 0) m.S("  geom.bin missing");
                        else m.S("  edges ").I(collview::Loaded()).S("  drawn ").I(collview::Drawn()).S("  rects ").I(overlay::WireRects()).S("  ").I(collview::CostUs() / 100).S("/10 ms");
                        overlay::Put(2, row++, m.b, Gray);
                    }
                    {
                        Fmt t; t.S("terrain ");
                        if (terrain::Loaded() < 0) t.S("file missing"); else t.I(terrain::Loaded()).S(" triangles loaded");
                        overlay::Put(2, row++, t.b, Gray);
                        Fmt f; f.S("floor: ").S(collview::FloorText());
                        overlay::Put(2, row++, f.b, 0xFFFF80FF);
                    }
                    Item(row++, ViewOn, collview::Enabled() ? "Show: ON" : "Show: off", collview::Enabled() ? Green : White);
                    Fmt r; r.S("Zone range: ").I(int(collview::Range())).S(" units (camera in freecam)"); Item(row++, ViewRange, r.b);
                    Fmt w; w.S("Line width: ").I(collview::Thickness()); Item(row++, ViewWidth, w.b);
                    Item(row++, ViewFloor, collview::FloorHighlight() ? "Highlight floor under Link: on" : "Highlight floor under Link: off");
                    Item(row++, ViewInactive, collview::ShowInactive() ? "Zones switched off right now: shown grey" : "Zones switched off right now: hidden");
                    {
                        int on, off, unk;
                        collview::ZoneCounts(&on, &off, &unk);
                        if (on + off + unk) {
                            Fmt z; z.S("void tops: ").I(on).S(" on (red grid)  ").I(off).S(" off  ").I(unk).S(" depend on triggers (yellow)");
                            if (const char* st = collview::StepText()) z.S("  step ").S(st);
                            overlay::Put(2, row++, z.b, Gray);
                        }
                    }
                    Item(row++, ViewZonesItem, "Walls and zones (void, loading, ...)...");
                    Item(row++, ViewSurfacesItem, "Surfaces (floor types, hazards, ...)...");
                    Item(row++, ViewPieces, "Collision pieces (switch off / restore)...");
                    break;
                }
                case Page::ViewZones: {
                    overlay::Put(1, row++, "Walls and zones (from the map layouts)", Yellow);
                    static constexpr u32 KindColors[collview::KindCount] = {
                        0xFFFFE000, 0xFFFF40A0, 0xFFC0C0C0, 0xFF2020FF, 0xFF0080FF, 0xFF00FFFF,
                        0xFF40FF40, 0xFFFF6020, 0xFFA0FFA0, 0xFFC080FF, 0xFFC0C000,
                    };
                    for (int k = 0; k < collview::KindCount; k++) {
                        bool on = collview::KindMask() & (1u << k);
                        Fmt f; f.S(on ? "[x] " : "[ ] ").S(collview::KindName(k));
                        Item(row++, k, f.b, on ? KindColors[k] : Gray);
                    }
                    break;
                }
                case Page::ViewSurfaces: {
                    overlay::Put(1, row++, "Surfaces (map terrain, outlines by type)", Yellow);
                    Fmt f; f.S("floor: ").S(collview::FloorText()); overlay::Put(2, row++, f.b, 0xFFFF80FF);
                    Fmt r; r.S("Outline range: ").I(int(terrain::Range())).S(" units"); Item(row++, SurfRange, r.b);
                    Fmt fr; fr.S("Color fill range: ");
                    if (collview::FillRange() > 0) fr.I(int(collview::FillRange())).S(" units"); else fr.S("off");
                    Item(row++, SurfFill, fr.b);
                    Fmt fs; fs.S("Fill density: every ").I(collview::FillStride()).S(" px (lower = more solid)"); Item(row++, SurfStride, fs.b);
                    Item(row++, SurfGrip, terrain::GripView() ? "Colour by grip: ON" : "Colour by grip (slippery or not): off", terrain::GripView() ? Green : White);
                    if (terrain::GripView()) overlay::Put(2, row++, "green: Link stands  red: slides down (over 50 deg or slip floor)  yellow: iron boots hold / ice", Gray);
                    {
                        Fmt pv; pv.S("Colour by void probe: ").S(terrain::ProbeView() ? "ON" : "off");
                        if (terrain::ProbeView()) { u32 t, s; terrain::ProbeCounts(&t, &s); pv.S("  seen ").I(s32(s)).S("/").I(s32(t)); }
                        Item(row++, SurfProbe, pv.b, terrain::ProbeView() ? Green : White);
                        if (terrain::ProbeView()) overlay::Put(2, row++, "green: point follows Link  yellow: 1-2.5 off  red: unseen  grey: testing", Gray);
                    }
                    static constexpr u32 CatColors[terrain::CatCount] = {
                        0xFF3CA06E, 0xFFC8008C, 0xFFC8DC28, 0xFF006EFF, 0xFFE6783C, 0xFFFFEBBE, 0xFF3CFF3C, 0xFF50E6FF, 0xFF909090,
                    };
                    for (int k = 0; k < terrain::CatCount; k++) {
                        bool on = terrain::Mask() & (1u << k);
                        Fmt c; c.S(on ? "[x] " : "[ ] ").S(terrain::CatName(k));
                        Item(row++, SurfCat0 + k, c.b, on ? CatColors[k] : Gray);
                    }
                    overlay::Put(2, row++, "grass green, sand, stone gray, wood brown, metal blue", Gray);
                    break;
                }
                case Page::Ground: {
                    overlay::Put(1, row++, "Ground nearby: where Link can stand (A teleports there)", Yellow);
                    overlay::Put(2, row++, "map collision, slope under 50 deg, not a slip floor; moving objects not included", Gray);
                    auto li = game::ReadLink();
                    char map[64];
                    if (li.valid && gamedata::GetString(gamedata::StrMap, map, sizeof(map))) {
                        terrain::Update(map, li.pos);
                        s_GroundCount = terrain::Standable(li.pos, terrain::Range(), s_Ground, GroundShown);
                    } else s_GroundCount = 0;
                    Fmt r; r.S("Range: ").I(int(terrain::Range())).S(" m");
                    if (terrain::Loaded() < 0) r.S("  (no terrain file for this map)");
                    Item(row++, 0, r.b);
                    float pts[GroundShown][3];
                    for (int i = 0; i < s_GroundCount; i++) {
                        const auto& g = s_Ground[i];
                        memcpy(pts[i], g.pos, sizeof(pts[i]));
                        Fmt f; f.I(i + 1).S(". ").F(g.pos[0], 2).S(", ").F(g.pos[1], 2).S(", ").F(g.pos[2], 2)
                            .S("  ").F(g.dist, 1).S(" m  dy ").F(li.valid ? g.pos[1] - li.pos[1] : 0, 1).S("  ").I(int(g.deg + 0.5f)).S(" deg  ").S(terrain::MaterialName(g.material));
                        Item(row++, i + 1, f.b, i == 0 && g.dist < 0.3f ? Gray : Green);
                    }
                    if (!s_GroundCount) overlay::Put(2, row++, "nothing standable in range", Red);
                    else overlay::Put(2, row++, "in game: green cross + post on each, N bars above = list number", Gray);
                    collview::SetMarkers(pts, s_GroundCount);
                    break;
                }
                case Page::Bombchu: {
                    overlay::Put(1, row++, "Bombchu aim line: where a chu would run and explode", Yellow);
                    overlay::Put(2, row++, "magenta: predicted path (post every second), red cross: fuse ends there", Gray);
                    overlay::Put(2, row++, "uses map collision only: crates, doors, enemies not seen. orange: real chus", Gray);
                    static const char* const AimNames[] = {"off", "while Link holds a chu", "always (Link's facing)"};
                    {
                        Fmt f; f.S("Aim line: ").S(AimNames[bombchu::Aim()]);
                        Item(row++, ChuAim, f.b, bombchu::Aim() != bombchu::AimOff ? Green : White);
                    }
                    Item(row++, ChuTrack, bombchu::Track() ? "Record real chus (and measure them): ON" : "Record real chus (and measure them): off", bombchu::Track() ? Green : White);
                    {
                        Fmt f; f.S("Speed: ").F(bombchu::Speed(), 2).S(" m/s").S(bombchu::Calibrated() ? " (measured)" : " (guess: put a chu down to measure)");
                        Item(row++, ChuSpeed, f.b);
                    }
                    {
                        Fmt f; f.S("Fuse: ").F(bombchu::Fuse(), 2).S(" s");
                        Item(row++, ChuFuse, f.b);
                    }
                    Item(row++, ChuClear, "Clear recorded trails", bombchu::Count() ? White : Gray);
                    {
                        const float (*ap)[3];
                        int end;
                        int an = bombchu::AimPath(&ap, &end);
                        Fmt f;
                        if (an > 0) {
                            const float* e = ap[an - 1];
                            f.S("aim: ").S(bombchu::EndName(end)).S(" at ").F(e[0], 2).S(", ").F(e[1], 2).S(", ").F(e[2], 2);
                        } else if (end == bombchu::EndNoMap) f.S("aim: no terrain file for this map");
                        else f.S(bombchu::Aim() == bombchu::AimHolding ? "aim: hold a chu to see it" : "aim: off");
                        overlay::Put(2, row++, f.b, an > 0 ? Green : Gray);
                    }
                    for (int i = 0; i < bombchu::Count(); i++) {
                        const bombchu::Trail* t = bombchu::Get(i);
                        if (!t) continue;
                        Fmt f; f.I(i + 1).S(". chu ").S(t->live ? "running " : "ended ").F(t->seconds, 1).S(" s");
                        if (t->n) {
                            const float* e = t->pts[t->n - 1];
                            f.S("  end ").F(e[0], 2).S(", ").F(e[1], 2).S(", ").F(e[2], 2);
                        }
                        overlay::Put(2, row++, f.b, t->live ? Green : Gray);
                    }
                    if (bombchu::Status()[0]) overlay::Put(2, row++, bombchu::Status(), Gray);
                    break;
                }
                case Page::Platform: {
                    overlay::Put(1, row++, "Platform: invisible floor Link can stand on", Yellow);
                    overlay::Put(2, row++, "FldObj_AirWall_Player spawned flat under Link's feet, outlined in cyan.", Gray);
                    overlay::Put(2, row++, "Gone after a map change. Up to 8.", Gray);
                    Fmt c; c.S("placed: ").I(platform::Count());
                    overlay::Put(2, row++, c.b, Gray);
                    Item(row++, PlatPlace, "Place under Link");
                    Fmt sz; sz.S("Size: ").I(int(platform::Size())).S(" x ").I(int(platform::Size())).S(" m");
                    Item(row++, PlatSize, sz.b);
                    Item(row++, PlatRemove, "Remove all (runs an actor scan first)", platform::Count() ? White : Gray);
                    break;
                }
                case Page::Collision: {
                    overlay::Put(1, row++, "Pieces  A toggle X off<5m Y restore R scan ZL stop", Yellow);
                    if (collision::ScanPercent() >= 0) { Fmt f; f.S("scanning ").I(collision::ScanPercent()).S("%"); overlay::Put(2, row++, f.b, Gray); }
                    s_CollShown = collision::Nearest(s_CollList, 12);
                    for (int i = 0; i < s_CollShown; i++) {
                        const auto& c = s_CollList[i];
                        Fmt a; a.F(c.dist, 1).S("m  ").F(c.pos[0], 1).S(",").F(c.pos[1], 1).S(",").F(c.pos[2], 1).S(c.disabled ? "  OFF" : "");
                        char clip[27];
                        int k = 0;
                        for (; a.b[k] && k < 26; k++) clip[k] = a.b[k];
                        clip[k] = 0;
                        Item(row++, i, clip, c.disabled ? Red : White);
                    }
                    if (!s_CollShown && collision::ScanPercent() < 0) overlay::Put(2, row++, "nothing found (R to rescan)", Gray);
                    /* radar: top-down, Link in the middle, 1 px = 0.125 m (25 m across) */
                    {
                        auto li = game::ReadLink();
                        int R = 100, cx = 48 * 8 - R - 6, cy = 3 * 16 + R;
                        overlay::Frame(cx - R, cy - R, 2 * R, 2 * R, 0xFF808080);
                        overlay::Circle(cx, cy, 3, 0xFFFFFFFF, true);
                        for (int i = s_CollShown - 1; i >= 0; i--) {
                            const auto& c = s_CollList[i];
                            int x = cx + int((c.pos[0] - li.pos[0]) * 8.0f), y = cy + int((c.pos[2] - li.pos[2]) * 8.0f);
                            if (x < cx - R || x >= cx + R || y < cy - R || y >= cy + R) continue;
                            u32 col = c.disabled ? 0xFF4040FF : (i == s_Cursor ? 0xFF40E0FF : 0xFF40C040);
                            overlay::Circle(x, y, i == s_Cursor ? 4 : 2, col, true);
                        }
                    }
                    break;
                }
                case Page::Inventory:
                    overlay::Put(1, row++, "Inventory  (A gives / takes away; save in game to keep)", Yellow);
                    inventory::Draw(row, s_Cursor, 22);
                    break;
                case Page::Settings: {
                    overlay::Put(1, row++, "Settings  (A toggles, HUD shows when the menu is closed)", Yellow);
                    static const char* corners[] = {"top left", "top right", "bottom left", "bottom right"};
                    static const char* ctrl[] = {"off", "small", "large"};
                    auto onoff = [](bool b) { return b ? "on" : "off"; };
                    Fmt a; a.S("HUD: ").S(onoff(s_Hud)); Item(row++, SetHud, a.b, s_Hud ? Green : White);
                    Fmt b; b.S("  corner: ").S(corners[s_Corner]); Item(row++, SetCorner, b.b);
                    Fmt c; c.S("  pin inputs (text): ").S(onoff(s_Pins & PinInputs)); Item(row++, SetInputs, c.b);
                    Fmt d; d.S("  pin controller: ").S(ctrl[s_Ctrl]); Item(row++, SetCtrl, d.b);
                    Fmt e; e.S("  pin position: ").S(onoff(s_Pins & PinPos)); Item(row++, SetPos, e.b);
                    Fmt f; f.S("  pin velocity + air: ").S(onoff(s_Pins & PinVel)); Item(row++, SetVel, f.b);
                    Fmt h; h.S("  pin health: ").S(onoff(s_Pins & PinHealth)); Item(row++, SetHealth, h.b);
                    Fmt i; i.S("  pin frame + TAS frame: ").S(onoff(s_Pins & PinFrame)); Item(row++, SetFrame, i.b);
                    Fmt fl; fl.S("  pin floor type (needs collision view on): ").S(onoff(s_Pins & PinFloor)); Item(row++, SetFloor, fl.b);
                    Fmt vo; vo.S("  pin void check (distance, live/frozen, off states): ").S(onoff(s_Pins & PinVoid)); Item(row++, SetVoid, vo.b);
                    Fmt pr; pr.S("  pin void probe (replaced/kept, 3d distance, hit attr): ").S(onoff(s_Pins & PinProbe)); Item(row++, SetProbe, pr.b);
                    Fmt pc; pc.S("  pin void probe updates/calls + point: ").S(onoff(s_Pins & PinProbeCount)); Item(row++, SetProbeCount, pc.b);
                    Fmt w; w.S("  pin custom watches: ").I(s_PinWatches); Item(row++, SetWatches, w.b);
                    Fmt cb; cb.S("Combo hold: ").S(Combos[s_Combo].name); Item(row++, SetCombo, cb.b);
                    Item(row++, SetReload, "Reload sd:/oottools/watches.txt");
                    break;
                }
                case Page::Watches: {
                    overlay::Put(1, row++, "Watches", Yellow);
                    DrawLink(row);
                    auto st = pad::LatestReal();
                    Fmt b; b.S("pad ").H(st.buttons).S("  L ").I(st.lx).S(",").I(st.ly).S("  R ").I(st.rx).S(",").I(st.ry);
                    overlay::Put(2, row++, b.b, Gray);
                    Fmt t; t.S("polls ").I(pad::GetPollCount()); overlay::Put(2, row++, t.b, Gray);
                    Fmt sv; sv.S("server port ").I(server::Port()).S(server::HasClient() ? "  client connected" : "  no client");
                    overlay::Put(2, row++, sv.b, Gray);
                    for (int i = 0; i < watches::Count() && row < overlay::Rows - 2; i++) {
                        char line[64];
                        watches::Format(i, line, sizeof(line));
                        overlay::Put(2, row++, line);
                    }
                    break;
                }
            }
            lists::Kind lk;
            overlay::Put(1, overlay::Rows - 2, ListPage(&lk) ? lists::Status() : s_Status, Gray);
            Fmt foot; foot.S("A ok B back  ");
            foot.S(Combos[s_Combo].name).S("+ Dn menu Up pause Rt step Lt load1");
            overlay::Put(1, overlay::Rows - 1, foot.b, Gray);
        }

    }

    namespace {
        constexpr u32 Idle = 0xFF505050, Lit = 0xFF40E0FF, Outline = 0xFF909090;

        /* Controller picture in canvas pixels; k = size in halves (2 small, 3 large). */
        void DrawController(int ox, int oy, int k, const pad::State& e) {
            auto X = [&](int v) { return ox + v * k / 2; };
            auto Y = [&](int v) { return oy + v * k / 2; };
            auto S = [&](int v) { return v * k / 2 > 1 ? v * k / 2 : 1; };
            auto btn = [&](int x, int y, int w, int h, u64 bit) {
                overlay::FillRect(X(x), Y(y), S(w), S(h), (e.buttons & bit) ? Lit : Idle);
            };
            btn(2, 1, 20, 5, pad::ZL); btn(2, 7, 20, 4, pad::L);
            btn(128, 1, 20, 5, pad::ZR); btn(128, 7, 20, 4, pad::R);
            btn(64, 15, 6, 3, pad::Minus); btn(80, 15, 6, 3, pad::Plus);
            /* sticks */
            int r = S(10);
            for (int i = 0; i < 2; i++) {
                int cx = X(i ? 98 : 24), cy = Y(i ? 38 : 28);
                s32 sx = i ? e.rx : e.lx, sy = i ? e.ry : e.ly;
                overlay::Circle(cx, cy, r, Outline, false);
                u64 click = i ? (1ull << 5) : (1ull << 4);
                overlay::Circle(cx + sx * (r - 2) / 32767, cy - sy * (r - 2) / 32767, S(3) > 2 ? S(3) : 2, (e.buttons & click) ? Lit : 0xFFFFFFFF, true);
            }
            /* D-pad */
            btn(49, 25, 6, 6, pad::Up); btn(49, 37, 6, 6, pad::Down);
            btn(43, 31, 6, 6, pad::Left); btn(55, 31, 6, 6, pad::Right);
            /* face buttons */
            btn(127, 19, 7, 7, pad::X); btn(127, 33, 7, 7, pad::B);
            btn(120, 26, 7, 7, pad::Y); btn(134, 26, 7, 7, pad::A);
        }
    }

    void DrawHud() {
        overlay::Clear();
        auto e = pad::Effective();
        int ctrlRows = s_Ctrl == 1 ? 3 : s_Ctrl == 2 ? 4 : 0;
        int ctrlW = s_Ctrl == 1 ? 152 : s_Ctrl == 2 ? 228 : 0;
        int textCols = ctrlRows ? (overlay::HudCols * 8 - ctrlW - 8) / 8 : overlay::HudCols;
        int row = 0;
        auto line = [&](const char* t, u32 color) {
            char buf[64];
            int n = 0;
            for (; t[n] && n < textCols && n < 63; n++) buf[n] = t[n];
            buf[n] = 0;
            overlay::Put(0, row++, buf, color);
        };
        if (s_Pins & PinInputs) {
            Fmt a;
            const char* names[] = {"A", "B", "X", "Y", "LS", "RS", "L", "R", "ZL", "ZR", "+", "-", "<", "^", ">", "v"};
            for (int i = 0; i < 16; i++) if (e.buttons & (1ull << i)) a.S(names[i]).S(" ");
            a.S(" L ").I(e.lx / 328).S(",").I(e.ly / 328);
            line(a.b, Yellow);
        }
        if (freecam::Active()) {
            line(freecam::LinkControl() ? "FREECAM  Link control  ZL+ZR+Y camera" : "FREECAM  A put Link  X to Link  Y Link  B exit", 0xFF40FF40);
        }
        if ((s_Pins & PinFrame) || control::Paused()) {
            Fmt f; f.S("f ").I(GetFrame());
            if (pad::GetTasState() == pad::TasState::Playing) f.S("  TAS ").I(pad::GetTasFrame()).S("/").I(pad::GetTasLength());
            if (pad::Recording()) f.S("  REC ").I(pad::RecordFrames());
            if (control::Paused()) { f.S("  PAUSED"); overlay::Highlight(row, 0xF0202080); }
            line(f.b, White);
        }
        auto li = game::ReadLink();
        if (li.valid && (s_Pins & PinPos)) {
            Fmt b; b.S("pos ").F(li.pos[0], 2).S(" ").F(li.pos[1], 2).S(" ").F(li.pos[2], 2);
            line(b.b, White);
        }
        if (li.valid && (s_Pins & PinVel)) {
            Fmt v; v.S("vel ").F(li.vel[0], 2).S(" ").F(li.vel[1], 2).S(" ").F(li.vel[2], 2).S((li.stateBits & 0x40) ? " air" : " gnd");
            line(v.b, White);
        }
        if (s_Pins & PinVoid) {
            abyss::Anchor an;
            if (abyss::GetAnchor(&an) && an.valid) {
                bool off = an.skip1c54 || an.skip37c || an.state7e8 == 2;
                Fmt va; va.S("void ").F(an.sideways, 1).S("/8 ").S(abyss::FramesFrozen() <= 1 ? "LIVE" : "frozen");
                va.S(off ? "  chk OFF" : "  chk on").S(" ").I(an.skip1c54).I(an.skip37c).S("/").I(an.state7e8);
                if (params::NoVoid()) va.S("  novoid");
                line(va.b, off ? Green : an.sideways >= abyss::VoidRadius ? Red : an.sideways >= 6 ? Yellow : Green);
            } else {
                line("void: no ground point", Gray);
            }
        }
        if (s_Pins & (PinProbe | PinProbeCount)) {
            const auto& ap = anchorprobe::Last();
            if (!anchorprobe::Calls()) line("probe: no update seen yet", Gray);
            else {
                if (s_Pins & PinProbe) {
                    Fmt p; p.S("probe ").S(ap.moved ? "replaced" : "kept");
                    if (!ap.moved) p.S(" ").I(s32(abyss::FramesFrozen())).S("f");
                    p.S(" 3d ").F(ap.distance, 2).S(" attr ").H(ap.hitAttr);
                    if (!ap.valid) p.S(" INVALID");
                    if (ap.reset) p.S(" reset");
                    line(p.b, ap.moved ? Green : Gray);
                }
                if (s_Pins & PinProbeCount) {
                    Fmt c; c.S("upd ").I(s32(anchorprobe::Moves())).S("/").I(s32(anchorprobe::Calls()))
                        .S(" pt ").F(ap.point[0], 1).S(" ").F(ap.point[1], 1).S(" ").F(ap.point[2], 1);
                    line(c.b, Gray);
                }
            }
        }
        if ((s_Pins & PinFloor) && collview::Enabled()) {
            Fmt f; f.S("floor ").S(collview::FloorText());
            line(f.b, 0xFFFF80FF);
        }
        if (s_Pins & PinHealth) {
            s32 hp = 0, max = 0;
            Fmt h; h.S("hp ");
            if (game::ReadHealth(&hp, &max)) h.I(hp).S("/").I(max); else h.S("?");
            line(h.b, White);
        }
        for (int i = 0; i < s_PinWatches && i < watches::Count(); i++) {
            char w[64];
            watches::Format(i, w, sizeof(w));
            line(w, Gray);
        }
        int rows = row > ctrlRows ? row : ctrlRows;
        if (rows == 0) rows = 1;
        if (ctrlRows) DrawController(overlay::HudCols * 8 - ctrlW - 4, 2, s_Ctrl == 1 ? 2 : 3, e);
        overlay::SetHudRows(rows);
        overlay::SetHudCorner(s_Corner);
    }

    void Toggle() {
        s_Open = !s_Open;
        if (s_Open && !settings::Loaded()) LoadSettings();
        pad::SetBlocked(s_Open);
        if (s_Open) pad::RecordPause(true);
        else if (s_PendingRecord) { s_PendingRecord = false; pad::RecordStart(); }
        else pad::RecordPause(false);
        overlay::Show(s_Open);
        s_Prev = pad::LatestReal().buttons;
        if (s_Open) Draw();
        Line l; l << "[oottools] menu " << (s_Open ? "open" : "closed");
    }

    bool IsOpen() { return s_Open; }

    namespace {
        struct TickW { u64 addr; u32 value, frames; };
        TickW s_TickW[8];
    }

    bool TickWrite(u64 addr, u32 value, u32 frames) {
        for (auto& t : s_TickW) if (!t.frames) { t = TickW{addr, value, frames}; return true; }
        return false;
    }

    void SetToggle(int which, bool on) {
        if (which == 0) gear::SetHoverBoots(on);
        else if (which == 1) s_Air.hover = on;
        else if (which == 2) params::SetNoVoid(on);
    }

    void GameTick() {
        abyss::Track();
        voidmap::Tick();
        enemyhp::Tick();
        slingshot::OnFrame();
        inventory::Tick();
        for (auto& t : s_TickW) {
            if (!t.frames) continue;
            if (mem::Accessible(t.addr, 4, Perm_Rw)) *reinterpret_cast<u32*>(t.addr) = t.value;
            t.frames--;
        }
        if (s_Open) { s_AirPrev = 0; return; }
        auto eff = pad::Effective();
        game::MoonJump(s_MoonJump && (eff.buttons & pad::X), 6.0);
        game::AirControl(s_Air, eff.buttons, s_AirPrev, eff.lx, eff.ly);
        s_AirPrev = eff.buttons;
    }

    void SetAir(bool airJump, bool steer, float launch, float gravity, float steerSpeed) {
        bool hover = s_Air.hover;
        s_Air = game::AirSettings{airJump, steer, launch, gravity, steerSpeed};
        s_Air.hover = hover;
    }

    void OnFrame() {
        game::PhysicsScanStep(32ull << 20);
        params::OnFrame();
        gear::OnFrame();
        actors::Step(32ull << 20);
        collision::Step(32ull << 20);
        platform::Tick();
        bombchu::Tick();
        u64 now = pad::LatestReal().buttons;
        static u64 s_ComboPrev;
        static u64 s_ComboPrev2;
        bool combo = (now & OpenCombo()) == OpenCombo() && (s_ComboPrev & OpenCombo()) != OpenCombo();
        s_ComboPrev = now;
        if (!s_Open) {
            control::CheckCombos(now, s_ComboPrev2);
            u64 load = pad::ComboHold() | pad::Left;
            if ((now & load) == load && (s_ComboPrev2 & load) != load) {
                if (!settings::Loaded()) LoadSettings();
                if (s_SlotUsed[0]) game::Teleport(s_Slots[0]);
            }
        }
        s_ComboPrev2 = now;
        if (combo) { Toggle(); return; }
        if (!s_Open) {
            bool playing = pad::GetTasState() == pad::TasState::Playing;
            if (s_WasPlaying && !playing && s_RepeatsLeft && s_LastFile[0]) {
                if (s_RepeatsLeft > 0) s_RepeatsLeft--;
                u32 delay = (s_SlotUsed[0] && game::Teleport(s_Slots[0])) ? 4 : 1;
                if (pad::PlayFile(s_LastFile, delay) <= 0) s_RepeatsLeft = 0;
            }
            s_WasPlaying = playing || pad::StartPending();
            {
                auto real = pad::LatestReal();
                bool block = freecam::OnFrame(real.buttons, s_FcPrev, real.lx, real.ly, real.rx, real.ry);
                s_FcPrev = real.buttons;
                pad::SetBlocked(block);
            }
            bool hud = s_Hud || control::Paused() || freecam::Active();
            overlay::ShowHud(hud);
            if (hud) DrawHud();
            return;
        }
        HandleInput();
        if (s_Open) Draw();
    }

}
