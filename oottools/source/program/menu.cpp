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
#include <cstring>

namespace oot::menu {

    namespace {

        constexpr u32 White = 0xFFFFFFFF, Gray = 0xFFA0A0A0, Yellow = 0xFF40E0FF, Green = 0xFF60FF60, Red = 0xFF6060FF;
        constexpr u32 CursorBg = 0xF0704020;
        struct ComboChoice { u64 hold; const char* name; };
        constexpr ComboChoice Combos[] = {{0, "D-pad"}, {pad::L | pad::R, "L+R"}, {pad::ZL | pad::ZR, "ZL+ZR"}, {pad::Minus, "Minus"}};
        int s_Combo;
        u64 OpenCombo() { return Combos[s_Combo].hold | pad::Down; }

        enum class Page { Main, Link, Tas, Watches, Settings, Actors, Spawner, Collision };

        bool s_Open;
        bool s_PendingRecord;
        bool s_MoonJump;
        game::AirSettings s_Air{false, false, 4.5f, 0.93f, 4.0f};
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

        /* Actors page. */
        actors::Actor s_ActorList[14];
        int s_ActorShown;

        /* Spawner page: sd:/oottools/actors.txt, one "name|english|category" per line. */
        constexpr u64 SpawnFileSize = 512 << 10;
        constexpr int MaxSpawn = 12000;
        char s_SpawnFile[SpawnFileSize];
        u32 s_SpawnLine[MaxSpawn];
        int s_SpawnCount = -1;
        char s_SpawnChosen[64];

        void LoadSpawnList() {
            s64 n = sdfs::ReadAll("sd:/oottools/actors.txt", s_SpawnFile, SpawnFileSize - 1);
            s_SpawnCount = 0;
            if (n <= 0) return;
            s_SpawnFile[n] = 0;
            u32 i = 0;
            while (i < u32(n) && s_SpawnCount < MaxSpawn) {
                s_SpawnLine[s_SpawnCount++] = i;
                while (i < u32(n) && s_SpawnFile[i] != '\n') i++;
                if (i < u32(n)) s_SpawnFile[i++] = 0;
            }
        }

        /* Field k (0 name, 1 english, 2 category) of spawn line i. */
        void SpawnField(int i, int k, char* out, int size) {
            const char* p = s_SpawnFile + s_SpawnLine[i];
            for (int f = 0; f < k && *p; f++) { while (*p && *p != '|') p++; if (*p) p++; }
            int n = 0;
            while (p[n] && p[n] != '|' && p[n] != '\r' && n < size - 1) { out[n] = p[n]; n++; }
            out[n] = 0;
        }
        /* HUD pins. */
        enum Pin : u32 { PinInputs = 1, PinPos = 2, PinVel = 4, PinHealth = 8, PinFrame = 16 };
        u32 s_Pins = PinInputs | PinPos | PinVel | PinFrame;
        int s_Ctrl;          /* controller display: 0 off, 1 small, 2 large */
        int s_Corner;        /* 0 TL, 1 TR, 2 BL, 3 BR */
        int s_PinWatches;    /* first N custom watches */
        enum SettingItem { SetHud, SetCorner, SetInputs, SetCtrl, SetPos, SetVel, SetHealth, SetFrame, SetWatches, SetCombo, SetReload, SetItems };

        constexpr int Slots = 3;
        float s_Slots[Slots][3];
        bool s_SlotUsed[Slots];

        /* Link page items. */
        enum LinkItem { LinkSave0, LinkLoad0, LinkSave1, LinkLoad1, LinkSave2, LinkLoad2, LinkRefill, LinkMoon, LinkAirJump, LinkSteer, LinkRescan, LinkItems };
        Page s_Page = Page::Main;
        int s_Cursor;
        int s_PageCursor[8];
        u64 s_Prev;
        int s_RepeatFrames;
        char s_Status[64];

        char s_Files[32][64];
        int s_FileCount = -2; /* -2 not listed yet, -1 sd unavailable */

        /* Small formatting helpers into a fixed buffer. */
        struct Fmt {
            char b[64];
            int n = 0;
            Fmt& S(const char* s) { while (*s && n < 63) b[n++] = *s++; b[n] = 0; return *this; }
            Fmt& I(s64 v) {
                char d[24]; int k = 0; bool neg = v < 0; u64 u = neg ? -v : v;
                do { d[k++] = '0' + u % 10; u /= 10; } while (u);
                if (neg) S("-");
                while (k && n < 63) b[n++] = d[--k];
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

        int ItemCount() {
            switch (s_Page) {
                case Page::Main: return 8;
                case Page::Collision: return s_CollShown > 0 ? s_CollShown : 1;
                case Page::Actors: return s_ActorShown > 0 ? s_ActorShown : 1;
                case Page::Spawner: return s_SpawnCount + 1;
                case Page::Settings: return SetItems;
                case Page::Tas: return 4 + (s_FileCount > 0 ? s_FileCount : 0);
                case Page::Link: return LinkItems;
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
            settings::SetFloat("air_launch", s_Air.launchSpeed);
            settings::SetFloat("air_gravity", s_Air.gravityPerFrame);
            settings::SetFloat("air_steer_speed", s_Air.steerSpeed);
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
            s_Air.launchSpeed = settings::GetFloat("air_launch", 4.5f);
            s_Air.gravityPerFrame = settings::GetFloat("air_gravity", 0.93f);
            s_Air.steerSpeed = settings::GetFloat("air_steer_speed", 4.0f);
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
            if (p == Page::Actors && actors::ScanPercent() < 0) actors::StartScan();
            if (p == Page::Spawner && s_SpawnCount < 0) LoadSpawnList();
            if (p == Page::Collision && collision::ScanPercent() < 0) collision::StartScan(40.0f);
        }

        void SaveRecording() {
            u64 size = 0;
            const char* text = pad::RecordStop(&size);
            char path[96];
            for (int i = 1; i < 1000; i++) {
                Fmt f; f.S(sdfs::TasDir).S("/rec").I(i).S(".txt");
                strncpy(path, f.b, sizeof(path));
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
                    else if (s_Cursor == 4) Enter(Page::Collision);
                    else if (s_Cursor == 5) Enter(Page::Watches);
                    else if (s_Cursor == 6) Enter(Page::Settings);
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
                case Page::Actors:
                    if (s_Cursor < s_ActorShown) {
                        float pos[3];
                        if (actors::Position(s_ActorList[s_Cursor].addr, pos)) {
                            pos[1] += 0.5f;
                            SetStatus(game::Teleport(pos) ? "teleported to actor" : "physics scan running, try again");
                        }
                    }
                    break;
                case Page::Collision:
                    if (s_Cursor < s_CollShown) SetStatus(collision::Toggle(s_CollList[s_Cursor].rec) ? "toggled (move Link to wake physics)" : "toggle failed");
                    break;
                case Page::Spawner:
                    if (s_Cursor == 0) {
                        Fmt f; f.S("restored ").I(actors::RestoreDrops()).S(" drop slots");
                        SetStatus(f.b);
                    } else if (s_Cursor - 1 < s_SpawnCount) {
                        SpawnField(s_Cursor - 1, 0, s_SpawnChosen, sizeof(s_SpawnChosen));
                        if (actors::ScanPercent() < 0 && actors::DropCount() == 0) {
                            actors::StartScan();
                            SetStatus("scanning drop slots, press A again when done");
                        } else {
                            int n = actors::SetDrops(s_SpawnChosen);
                            Fmt f; f.S(s_SpawnChosen).S(" in ").I(n).S(" drops: break a pot");
                            SetStatus(f.b);
                        }
                    }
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
                case Page::Link: {
                    if (s_Cursor <= LinkLoad2) {
                        int slot = s_Cursor / 2;
                        if ((s_Cursor & 1) == 0) {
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
                    } else if (s_Cursor == LinkRefill) {
                        SetStatus(game::RefillHealth() ? "health refilled" : "health not found");
                    } else if (s_Cursor == LinkMoon) {
                        s_MoonJump = !s_MoonJump;
                        SetStatus(s_MoonJump ? "moon jump on: hold X" : "moon jump off");
                        SaveSettings();
                    } else if (s_Cursor == LinkAirJump) {
                        s_Air.airJump = !s_Air.airJump;
                        SetStatus(s_Air.airJump ? "air jump on: press X in the air" : "air jump off");
                        SaveSettings();
                    } else if (s_Cursor == LinkSteer) {
                        s_Air.steer = !s_Air.steer;
                        SetStatus(s_Air.steer ? "air steering on" : "air steering off");
                        SaveSettings();
                    } else if (s_Cursor == LinkRescan) {
                        game::FindPhysics(true);
                        SetStatus("physics scan started");
                    }
                    break;
                }
                default: break;
            }
        }

        void Back() {
            if (s_Page == Page::Main) Toggle();
            else Enter(Page::Main);
        }

        bool Pressed(u64 now, u64 bit) { return (now & bit) && !(s_Prev & bit); }

        void HandleInput() {
            u64 now = pad::LatestReal().buttons;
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
            if (s_Page == Page::Actors) {
                if (Pressed(now, pad::R)) { actors::StartScan(); SetStatus("rescanning actors"); }
                if (s_Cursor < s_ActorShown) {
                    if (Pressed(now, pad::X)) SetStatus(actors::Delete(s_ActorList[s_Cursor].addr) ? "actor deleted" : "delete failed");
                    if (Pressed(now, pad::Y)) {
                        static bool s_FreezeNext = true;
                        SetStatus(actors::Freeze(s_ActorList[s_Cursor].addr, s_FreezeNext) ? (s_FreezeNext ? "actor frozen" : "actor unfrozen") : "freeze failed");
                        s_FreezeNext = !s_FreezeNext;
                    }
                }
            }
            if (s_Page == Page::Collision) {
                if (Pressed(now, pad::X)) { Fmt f; f.S("disabled ").I(collision::DisableWithin(5.0f)).S(" pieces within 5 m"); SetStatus(f.b); }
                if (Pressed(now, pad::Y)) { Fmt f; f.S("restored ").I(collision::RestoreAll()).S(" pieces"); SetStatus(f.b); }
                if (Pressed(now, pad::R)) { collision::StartScan(40.0f); SetStatus("rescanning collision"); }
            }
            if (s_Page == Page::Spawner && count) {
                if (Pressed(now, pad::Right)) s_Cursor = (s_Cursor + 14) % count;
                if (Pressed(now, pad::Left)) s_Cursor = (s_Cursor + count - 14 % count) % count;
            }
            if (s_Page == Page::Tas) {
                int nChoices = sizeof(RepeatChoices) / sizeof(RepeatChoices[0]);
                if (Pressed(now, pad::Right)) { s_RepeatChoice = (s_RepeatChoice + 1) % nChoices; SaveSettings(); }
                if (Pressed(now, pad::Left)) { s_RepeatChoice = (s_RepeatChoice + nChoices - 1) % nChoices; SaveSettings(); }
            }
            if (Pressed(now, pad::A)) Activate();
            else if (Pressed(now, pad::B)) Back();
            s_Prev = now;
        }

        void Item(int row, int index, const char* text, u32 color = White) {
            if (s_Cursor == index) overlay::Highlight(row, CursorBg);
            overlay::Put(2, row, text, color);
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
                    Item(row++, 4, "Collision");
                    Item(row++, 5, "Watches");
                    Item(row++, 6, "Settings");
                    Item(row++, 7, "Close");
                    break;
                case Page::Link: {
                    overlay::Put(1, row++, "Link", Yellow);
                    DrawLink(row);
                    s32 hp = 0, max = 0;
                    Fmt h; h.S("health ");
                    if (game::ReadHealth(&hp, &max)) h.I(hp).S("/").I(max).S(" quarters"); else h.S("not found");
                    Fmt ph; ph.S("  physics records ").I(game::PhysicsCount());
                    if (game::PhysicsScanPercent() >= 0) ph.S(" (scanning ").I(game::PhysicsScanPercent()).S("%)");
                    h.S(ph.b);
                    overlay::Put(2, row++, h.b, Gray);
                    for (int i = 0; i < Slots; i++) {
                        Fmt sv; sv.S("Save position ").I(i + 1);
                        if (s_SlotUsed[i]) sv.S("  (").F(s_Slots[i][0], 1).S(", ").F(s_Slots[i][1], 1).S(", ").F(s_Slots[i][2], 1).S(")");
                        Item(row++, LinkSave0 + i * 2, sv.b);
                        Fmt ld; ld.S("Load position ").I(i + 1);
                        Item(row++, LinkLoad0 + i * 2, ld.b, s_SlotUsed[i] ? Green : Gray);
                    }
                    Item(row++, LinkRefill, "Refill health");
                    Item(row++, LinkMoon, s_MoonJump ? "Moon jump: ON (hold X)" : "Moon jump: off", s_MoonJump ? Green : White);
                    Item(row++, LinkAirJump, s_Air.airJump ? "Air jump (v2): ON  X in the air" : "Air jump (v2): off", s_Air.airJump ? Green : White);
                    Item(row++, LinkSteer, s_Air.steer ? "Air steering: ON" : "Air steering: off", s_Air.steer ? Green : White);
                    Item(row++, LinkRescan, "Rescan physics records");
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
                case Page::Actors: {
                    Fmt t; t.S("Actors  A go to  X delete  Y freeze  R rescan");
                    overlay::Put(1, row++, t.b, Yellow);
                    if (actors::ScanPercent() >= 0) { Fmt f; f.S("scanning ").I(actors::ScanPercent()).S("%"); overlay::Put(2, row++, f.b, Gray); }
                    s_ActorShown = actors::Nearest(s_ActorList, 14);
                    for (int i = 0; i < s_ActorShown; i++) {
                        Fmt a; a.F(s_ActorList[i].dist, 1).S("m  ").S(s_ActorList[i].name);
                        Item(row++, i, a.b);
                    }
                    if (!s_ActorShown && actors::ScanPercent() < 0) overlay::Put(2, row++, "no actors found (R to rescan)", Gray);
                    break;
                }
                case Page::Collision: {
                    overlay::Put(1, row++, "Collision  A toggle  X off <5m  Y restore  R scan", Yellow);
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
                        int R = 100, cx = overlay::Cols * 8 - R - 6, cy = 3 * 16 + R;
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
                case Page::Spawner: {
                    Fmt t; t.S("Spawner  A set drops  Left/Right page  drops ").I(actors::DropCount());
                    overlay::Put(1, row++, t.b, Yellow);
                    if (s_SpawnCount <= 0) { overlay::Put(2, row++, "sd:/oottools/actors.txt missing", Red); Item(row++, 0, "Restore original drops"); break; }
                    int first = s_Cursor - 6;
                    if (first < 0) first = 0;
                    if (first > s_SpawnCount + 1 - 14) first = s_SpawnCount + 1 - 14;
                    if (first < 0) first = 0;
                    for (int i = first; i < first + 14 && i <= s_SpawnCount; i++) {
                        if (i == 0) { Item(row++, 0, "Restore original drops"); continue; }
                        char name[40], eng[40];
                        SpawnField(i - 1, 0, name, sizeof(name));
                        SpawnField(i - 1, 1, eng, sizeof(eng));
                        Fmt a; a.S(name);
                        if (eng[0]) a.S("  (").S(eng).S(")");
                        Item(row++, i, a.b);
                    }
                    break;
                }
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
            overlay::Put(1, overlay::Rows - 2, s_Status, Gray);
            Fmt foot; foot.S("A ok B back  ");
            if (Combos[s_Combo].hold) foot.S(Combos[s_Combo].name).S("+");
            foot.S("Dn menu Up pause Rt step Lt load1");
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
        int textCols = ctrlRows ? (overlay::Cols * 8 - ctrlW - 8) / 8 : overlay::Cols;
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
        if (ctrlRows) DrawController(overlay::Cols * 8 - ctrlW - 4, 2, s_Ctrl == 1 ? 2 : 3, e);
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

    void SetAir(bool airJump, bool steer, float launch, float gravity, float steerSpeed) {
        s_Air = game::AirSettings{airJump, steer, launch, gravity, steerSpeed};
    }

    void OnFrame() {
        game::PhysicsScanStep(32ull << 20);
        actors::Step(32ull << 20);
        collision::Step(32ull << 20);
        u64 now = pad::LatestReal().buttons;
        static u64 s_ComboPrev;
        static u64 s_ComboPrev2;
        bool combo = (now & OpenCombo()) == OpenCombo() && (s_ComboPrev & OpenCombo()) != OpenCombo();
        /* With the D-pad-only combo, Down navigates inside the menu; B on the main page closes it. */
        if (s_Open && Combos[s_Combo].hold == 0) combo = false;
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
            bool hud = s_Hud || control::Paused();
            overlay::ShowHud(hud);
            if (hud) DrawHud();
            auto eff = pad::Effective();
            game::MoonJump(s_MoonJump && (eff.buttons & pad::X), 6.0);
            game::AirControl(s_Air, eff.buttons, s_AirPrev, eff.lx, eff.ly);
            s_AirPrev = eff.buttons;
            return;
        }
        HandleInput();
        if (s_Open) Draw();
    }

}
