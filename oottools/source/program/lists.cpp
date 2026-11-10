#include "lists.hpp"
#include "spawn.hpp"
#include "travel.hpp"
#include "overlay.hpp"
#include "pad.hpp"
#include "game.hpp"
#include "actors.hpp"
#include "gamedata.hpp"
#include "sdfs.hpp"
#include "settings.hpp"
#include <cstring>

namespace oot::lists {

    namespace {

        constexpr u32 White = 0xFFFFFFFF, Gray = 0xFFA0A0A0, Yellow = 0xFF40E0FF, Green = 0xFF60FF60, Red = 0xFF6060FF;
        constexpr u32 CursorBg = 0xF0704020, PickerBg = 0xF0303060;
        constexpr int PageRows = overlay::Rows - 9;

        struct Fmt {
            char b[96];
            int n = 0;
            Fmt& S(const char* s) { while (*s && n < 95) b[n++] = *s++; b[n] = 0; return *this; }
            Fmt& I(s64 v) {
                char d[24]; int k = 0; bool neg = v < 0; u64 u = neg ? -v : v;
                do { d[k++] = '0' + u % 10; u /= 10; } while (u);
                if (neg) S("-");
                while (k && n < 95) b[n++] = d[--k];
                b[n] = 0;
                return *this;
            }
            Fmt& F(float f) { char t[32]; settings::FormatFloat(t, sizeof(t), f); return S(t); }
            Fmt& H(u64 v) {
                S("0x");
                for (int i = 7; i >= 0; i--) { char c[2] = {"0123456789abcdef"[(v >> (i * 4)) & 0xF], 0}; S(c); }
                return *this;
            }
        };

        char s_Status[128];
        void SetStatus(const char* s) {
            int i = 0;
            for (; s[i] && i < 127; i++) s_Status[i] = s[i];
            s_Status[i] = 0;
        }

        char Lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

        bool Contains(const char* hay, int hayLen, const char* needle) {
            if (!*needle) return true;
            for (int i = 0; i < hayLen && hay[i]; i++) {
                int k = 0;
                while (needle[k] && i + k < hayLen && hay[i + k] && Lower(hay[i + k]) == Lower(needle[k])) k++;
                if (!needle[k]) return true;
            }
            return false;
        }

        bool StartsWith(const char* s, const char* p) {
            while (*p) if (*s++ != *p++) return false;
            return true;
        }

        bool Pressed(u64 now, u64 prev, u64 bit) { return (now & bit) && !(prev & bit); }

        /* On-screen character picker for the text filter. */
        struct Picker {
            bool active;
            int pos;
        };
        constexpr const char Charset[] = "abcdefghijklmnopqrstuvwxyz0123456789_.";
        constexpr int CharsetLen = sizeof(Charset) - 1;

        /* Per-list state. */
        struct ListState {
            int cursor;
            char filter[32];
            int category;
            Picker picker;
            bool dirty = true;
            int repeat;
        };
        ListState s_State[4];

        /* Filtered indices (shared buffer per list). */
        constexpr int MaxItems = 14000;
        u32 s_Filtered[4][MaxItems];
        int s_FilteredCount[4];

        /* Where A spawns: 0 three units in front of Link, 1 three above him, 2 three below him (right stick click). */
        int s_SpawnPlace;
        constexpr const char* SpawnPlaces[] = {"front", "3 above", "3 below"};

        /* Spawner data: sd:/oottools/actors.txt "name|english|category". */
        constexpr u64 SpawnFileSize = 512 << 10;
        char s_SpawnFile[SpawnFileSize];
        u32 s_SpawnLine[MaxItems];
        int s_SpawnCount = -1;
        const char* SpawnCategories[] = {"all", "Boss", "Enemy", "Npc", "Obj", "Item", "Dm", "Animal", "Weapon", "Armor", "FldObj", "Land", "other"};
        constexpr int SpawnCategoryCount = sizeof(SpawnCategories) / sizeof(SpawnCategories[0]);

        /* Flags data: sd:/oottools/flags.txt "hash|type|name". */
        constexpr u64 FlagFileSize = 768 << 10;
        char s_FlagFile[FlagFileSize];
        u32 s_FlagHash[MaxItems];
        u8 s_FlagKind[MaxItems];
        u32 s_FlagName[MaxItems];
        int s_FlagCount = -1;
        u32 s_Snapshot[MaxItems];
        bool s_SnapshotTaken;
        bool s_ChangedOnly;
        bool s_NamedOnly;
        const char* FlagCategories[] = {"all", "Bool", "Int", "Float", "Enum"};

        /* Actors. */
        constexpr int MaxShownActors = 1024;
        actors::Actor s_ActorAll[MaxShownActors];
        int s_ActorAllCount;
        int s_ActorRefresh;
        bool s_ShowSystem;

        int Idx(Kind k) { return static_cast<int>(k); }

        void Field(const char* line, int k, char* out, int size) {
            const char* p = line;
            for (int f = 0; f < k && *p; f++) { while (*p && *p != '|') p++; if (*p) p++; }
            int n = 0;
            while (p[n] && p[n] != '|' && p[n] != '\r' && n < size - 1) { out[n] = p[n]; n++; }
            out[n] = 0;
        }

        int SplitLines(char* buf, s64 n, u32* starts, int max) {
            int count = 0;
            s64 i = 0;
            while (i < n && count < max) {
                starts[count++] = u32(i);
                while (i < n && buf[i] != '\n') i++;
                if (i < n) buf[i++] = 0;
            }
            return count;
        }

        /* Travel: sd:/oottools/travel.txt, "S|map|spawn|event|label" and "E|map|x|y|z" lines. */
        constexpr u64 TravelFileSize = 96 << 10;
        char s_TravelFile[TravelFileSize];
        constexpr int MaxTravel = 1024;
        u32 s_TravelLine[MaxTravel];
        int s_TravelCount = -1;

        void LoadTravel() {
            s64 n = sdfs::ReadAll("sd:/oottools/travel.txt", s_TravelFile, TravelFileSize - 1);
            s_TravelCount = 0;
            if (n <= 0) return;
            s_TravelFile[n] = 0;
            travel::LoadExits(s_TravelFile);
            static u32 lines[MaxTravel * 2];
            int all = SplitLines(s_TravelFile, n, lines, MaxTravel * 2);
            for (int i = 0; i < all && s_TravelCount < MaxTravel; i++)
                if (s_TravelFile[lines[i]] == 'S') s_TravelLine[s_TravelCount++] = lines[i];
        }

        void LoadSpawn() {
            s64 n = sdfs::ReadAll("sd:/oottools/actors.txt", s_SpawnFile, SpawnFileSize - 1);
            s_SpawnCount = 0;
            if (n <= 0) return;
            s_SpawnFile[n] = 0;
            s_SpawnCount = SplitLines(s_SpawnFile, n, s_SpawnLine, MaxItems);
        }

        u32 ParseHex(const char* p) {
            u32 v = 0;
            for (int i = 0; i < 8 && *p; i++, p++) {
                char c = *p;
                v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c - 'A' + 10);
            }
            return v;
        }

        void LoadFlags() {
            s64 n = sdfs::ReadAll("sd:/oottools/flags.txt", s_FlagFile, FlagFileSize - 1);
            s_FlagCount = 0;
            if (n <= 0) return;
            s_FlagFile[n] = 0;
            static u32 starts[MaxItems];
            int c = SplitLines(s_FlagFile, n, starts, MaxItems);
            for (int i = 0; i < c; i++) {
                const char* line = s_FlagFile + starts[i];
                char type[8];
                Field(line, 1, type, sizeof(type));
                s_FlagHash[i] = ParseHex(line);
                s_FlagKind[i] = u8(gamedata::KindFromName(type));
                const char* p = line;
                for (int f = 0; f < 2 && *p; f++) { while (*p && *p != '|') p++; if (*p) p++; }
                s_FlagName[i] = u32(p - s_FlagFile);
            }
            s_FlagCount = c;
        }

        bool FlagValue(int i, u32* v) {
            if (s_FlagKind[i] >= gamedata::KindCount) return false;
            return gamedata::Get(gamedata::Kind(s_FlagKind[i]), s_FlagHash[i], v);
        }

        bool HiddenActor(const actors::Actor& a) {
            if (s_ShowSystem) return false;
            static const char* sys[] = {"Land_", "EftLoc", "PlayerCamera", "EventCamera", "CameraXLinkControl", "Area", "SoundLocator",
                                        "BGM", "Env", "DestinationAnchor", "AirWall", "3DUICamera", "LookAttention", "GroundControl"};
            for (auto p : sys) if (StartsWith(a.name, p)) return true;
            /* Link's own gear sits on him. */
            if (a.dist < 1.5f && (StartsWith(a.name, "Weapon_") || StartsWith(a.name, "Armor_") || StartsWith(a.name, "Item_Ocarina"))) return true;
            return false;
        }

        void Rebuild(Kind k) {
            int ki = Idx(k);
            ListState& st = s_State[ki];
            int n = 0;
            if (k == Kind::Spawner) {
                for (int i = 0; i < s_SpawnCount && n < MaxItems; i++) {
                    const char* line = s_SpawnFile + s_SpawnLine[i];
                    if (st.category) {
                        char cat[24];
                        Field(line, 2, cat, sizeof(cat));
                        bool other = st.category == SpawnCategoryCount - 1;
                        bool match = false;
                        if (st.category == 1) {
                            char name[64];
                            Field(line, 0, name, sizeof(name));
                            match = (Contains(name, 64, "DungeonBoss") || Contains(name, 64, "MiddleBoss")) && !Contains(name, 64, "Dictionary") &&
                                    !Contains(name, 64, "Bullet") && !Contains(name, 64, "EftLoc");
                        } else if (other) {
                            match = true;
                            for (int c = 2; c < SpawnCategoryCount - 1; c++) if (!strcmp(cat, SpawnCategories[c])) match = false;
                        } else match = !strcmp(cat, SpawnCategories[st.category]);
                        if (!match) continue;
                    }
                    if (!Contains(line, 200, st.filter)) continue;
                    s_Filtered[ki][n++] = u32(i);
                }
            } else if (k == Kind::Flags) {
                for (int i = 0; i < s_FlagCount && n < MaxItems; i++) {
                    if (st.category && s_FlagKind[i] != st.category - 1) continue;
                    const char* name = s_FlagFile + s_FlagName[i];
                    if (s_NamedOnly && !name[0]) continue;
                    if (st.filter[0] && !Contains(name, 200, st.filter)) continue;
                    if (s_ChangedOnly) {
                        u32 v;
                        if (!s_SnapshotTaken || !FlagValue(i, &v) || v == s_Snapshot[i]) continue;
                    }
                    s_Filtered[ki][n++] = u32(i);
                }
            } else if (k == Kind::Travel) {
                for (int i = 0; i < s_TravelCount && n < MaxItems; i++) {
                    if (!Contains(s_TravelFile + s_TravelLine[i], 200, st.filter)) continue;
                    s_Filtered[ki][n++] = u32(i);
                }
            } else {
                for (int i = 0; i < s_ActorAllCount && n < MaxItems; i++) {
                    if (HiddenActor(s_ActorAll[i])) continue;
                    if (!Contains(s_ActorAll[i].name, 48, st.filter)) continue;
                    s_Filtered[ki][n++] = u32(i);
                }
            }
            s_FilteredCount[ki] = n;
            if (st.cursor >= n) st.cursor = n ? n - 1 : 0;
            st.dirty = false;
        }

        void TakeSnapshot() {
            for (int i = 0; i < s_FlagCount; i++) {
                u32 v = 0;
                FlagValue(i, &v);
                s_Snapshot[i] = v;
            }
            s_SnapshotTaken = true;
        }

        void PickerInput(ListState& st, u64 now, u64 prev) {
            Picker& p = st.picker;
            int len = 0;
            while (st.filter[len]) len++;
            if (Pressed(now, prev, pad::Right)) p.pos = (p.pos + 1) % CharsetLen;
            if (Pressed(now, prev, pad::Left)) p.pos = (p.pos + CharsetLen - 1) % CharsetLen;
            if (Pressed(now, prev, pad::Down)) p.pos = (p.pos + 10) % CharsetLen;
            if (Pressed(now, prev, pad::Up)) p.pos = (p.pos + CharsetLen - 10) % CharsetLen;
            if (Pressed(now, prev, pad::A) && len < 31) { st.filter[len] = Charset[p.pos]; st.filter[len + 1] = 0; st.dirty = true; }
            if (Pressed(now, prev, pad::B)) {
                if (len) { st.filter[len - 1] = 0; st.dirty = true; }
                else p.active = false;
            }
            if (Pressed(now, prev, pad::Y)) { st.filter[0] = 0; st.dirty = true; }
            if (Pressed(now, prev, pad::Plus) || Pressed(now, prev, pad::X)) p.active = false;
        }

        void DrawPicker(const ListState& st) {
            int r = overlay::Rows - 4;
            overlay::Highlight(r, PickerBg);
            overlay::Highlight(r + 1, PickerBg);
            Fmt t; t.S("search: ").S(st.filter).S("_   A add  B del  Y clear  + done");
            overlay::Put(1, r, t.b, Yellow);
            char line[overlay::Cols + 1];
            int start = st.picker.pos - 20;
            if (start < 0) start = 0;
            if (start > CharsetLen - 40) start = CharsetLen - 40 > 0 ? CharsetLen - 40 : 0;
            int n = 0;
            for (int i = start; i < CharsetLen && n < overlay::Cols - 2; i++) line[n++] = Charset[i];
            line[n] = 0;
            overlay::Put(1, r + 1, line, White);
            char cur[2] = {Charset[st.picker.pos], 0};
            overlay::Put(1 + st.picker.pos - start, r + 1, cur, Green);
        }

        void Navigate(ListState& st, int count, u64 now, u64 prev) {
            bool up = Pressed(now, prev, pad::Up), down = Pressed(now, prev, pad::Down);
            if (now & (pad::Up | pad::Down)) {
                if (++st.repeat > 12 && (st.repeat & 1)) { up = now & pad::Up; down = now & pad::Down; }
            } else st.repeat = 0;
            if (!count) return;
            if (up) st.cursor = st.cursor > 0 ? st.cursor - 1 : count - 1;
            if (down) st.cursor = st.cursor + 1 < count ? st.cursor + 1 : 0;
            if (Pressed(now, prev, pad::Right)) st.cursor = st.cursor + PageRows < count ? st.cursor + PageRows : count - 1;
            if (Pressed(now, prev, pad::Left)) st.cursor = st.cursor - PageRows > 0 ? st.cursor - PageRows : 0;
            if (Pressed(now, prev, pad::ZL)) st.cursor = 0;
            if (Pressed(now, prev, pad::ZR)) st.cursor = count - 1;
        }

        void RefreshActors() {
            if (--s_ActorRefresh > 0) return;
            s_ActorRefresh = 20;
            s_ActorAllCount = actors::Nearest(s_ActorAll, MaxShownActors);
            s_State[Idx(Kind::Actors)].dirty = true;
        }

    }

    const char* Status() { return s_Status; }

    void Enter(Kind k) {
        if (k == Kind::Spawner && s_SpawnCount < 0) LoadSpawn();
        if (k == Kind::Flags && s_FlagCount < 0) LoadFlags();
        if (k == Kind::Travel && s_TravelCount < 0) LoadTravel();
        if (k == Kind::Actors) {
            if (actors::ScanPercent() < 0) actors::StartScan();
            s_ActorRefresh = 0;
        }
        if (k == Kind::Flags) gamedata::Ready();
        s_State[Idx(k)].dirty = true;
    }

    bool Input(Kind k, u64 now, u64 prev) {
        ListState& st = s_State[Idx(k)];
        if (st.picker.active) { PickerInput(st, now, prev); return true; }
        if (Pressed(now, prev, pad::B)) return false;
        if (Pressed(now, prev, pad::Plus)) { st.picker.active = true; return true; }
        int count = s_FilteredCount[Idx(k)];
        Navigate(st, count, now, prev);
        int item = count ? int(s_Filtered[Idx(k)][st.cursor]) : -1;
        switch (k) {
            case Kind::Actors:
                if (Pressed(now, prev, pad::Minus)) { s_ShowSystem = !s_ShowSystem; st.dirty = true; SetStatus(s_ShowSystem ? "showing all actors" : "hiding system actors and Link's gear"); }
                if (Pressed(now, prev, pad::R)) { actors::StartScan(); SetStatus("rescanning actors"); }
                if (item >= 0) {
                    const auto& a = s_ActorAll[item];
                    if (Pressed(now, prev, pad::A)) {
                        float pos[3];
                        if (actors::Position(a.addr, pos)) { pos[1] += 0.5f; SetStatus(game::Teleport(pos) ? "teleported to actor" : "physics scan running, try again"); }
                    }
                    if (Pressed(now, prev, pad::X)) SetStatus(actors::Delete(a.addr) ? "actor deleted" : "delete failed");
                    if (Pressed(now, prev, pad::Y)) {
                        static bool s_FreezeNext = true;
                        SetStatus(actors::Freeze(a.addr, s_FreezeNext) ? (s_FreezeNext ? "actor frozen" : "actor unfrozen") : "freeze failed");
                        s_FreezeNext = !s_FreezeNext;
                    }
                }
                break;
            case Kind::Spawner:
                if (Pressed(now, prev, pad::Minus)) { st.category = (st.category + 1) % SpawnCategoryCount; st.dirty = true; }
                if (Pressed(now, prev, pad::Y)) { Fmt f; f.S("restored ").I(actors::RestoreDrops()).S(" drop slots"); SetStatus(f.b); }
                if (Pressed(now, prev, pad::RS)) { s_SpawnPlace = (s_SpawnPlace + 1) % 3; Fmt f; f.S("spawn ").S(SpawnPlaces[s_SpawnPlace]); SetStatus(f.b); }
                if (item >= 0 && Pressed(now, prev, pad::A)) {
                    char name[64];
                    Field(s_SpawnFile + s_SpawnLine[item], 0, name, sizeof(name));
                    float pos[3];
                    bool ok = s_SpawnPlace == 0 ? spawn::InFrontOfLink(3.0f, 0.5f, pos)
                                                : spawn::InFrontOfLink(0.0f, s_SpawnPlace == 1 ? 3.0f : -3.0f, pos);
                    if (!ok) SetStatus("Link not found");
                    else { Fmt f; f.S(spawn::Request(name, pos) ? "spawning " : "spawn queue full: ").S(name); SetStatus(f.b); }
                }
                if (item >= 0 && (Pressed(now, prev, pad::R) || Pressed(now, prev, pad::L))) {
                    char name[64];
                    Field(s_SpawnFile + s_SpawnLine[item], 0, name, sizeof(name));
                    bool give = Pressed(now, prev, pad::R);
                    bool ok = give ? spawn::Give(name, false) : spawn::Remove(name);
                    Fmt f; f.S(ok ? (give ? "giving " : "removing ") : "queue full: ").S(name).S(" (inventory)"); SetStatus(f.b);
                }
                if (item >= 0 && Pressed(now, prev, pad::X)) {
                    char name[64];
                    Field(s_SpawnFile + s_SpawnLine[item], 0, name, sizeof(name));
                    if (actors::ScanPercent() < 0 && actors::DropCount() == 0) { actors::StartScan(); SetStatus("scanning drop slots, press A again when done"); }
                    else { Fmt f; f.S(name).S(" in ").I(actors::SetDrops(name)).S(" drops: break a pot"); SetStatus(f.b); }
                }
                break;
            case Kind::Travel:
                if (Pressed(now, prev, pad::Y)) travel::Cancel();
                if (item >= 0 && Pressed(now, prev, pad::A)) {
                    const char* l = s_TravelFile + s_TravelLine[item];
                    char map[64], spawn[64], event[64];
                    Field(l, 1, map, sizeof(map));
                    Field(l, 2, spawn, sizeof(spawn));
                    Field(l, 3, event, sizeof(event));
                    travel::Arm(map, spawn, event);
                    SetStatus(travel::Status());
                    return false;
                }
                break;
            case Kind::Flags:
                if (Pressed(now, prev, pad::Minus)) { st.category = (st.category + 1) % 5; st.dirty = true; }
                if (Pressed(now, prev, pad::R)) { s_NamedOnly = !s_NamedOnly; st.dirty = true; }
                if (Pressed(now, prev, pad::X)) {
                    if (!s_ChangedOnly) { TakeSnapshot(); s_ChangedOnly = true; SetStatus("snapshot taken: list shows fields that change"); }
                    else { s_ChangedOnly = false; SetStatus("showing all fields"); }
                    st.dirty = true;
                }
                if (item >= 0 && (Pressed(now, prev, pad::A) || Pressed(now, prev, pad::Y))) {
                    u32 v = 0;
                    auto kind = gamedata::Kind(s_FlagKind[item]);
                    if (kind == gamedata::Bool || kind == gamedata::Int) {
                        if (FlagValue(item, &v)) {
                            u32 nv = kind == gamedata::Bool ? !v : (Pressed(now, prev, pad::A) ? v + 1 : v - 1);
                            SetStatus(gamedata::Set(kind, s_FlagHash[item], nv) ? "field written" : "write failed");
                        }
                    } else SetStatus("only Bool and Int can be changed here");
                }
                break;
        }
        return true;
    }

    void Draw(Kind k, int row) {
        int ki = Idx(k);
        ListState& st = s_State[ki];
        if (k == Kind::Actors) RefreshActors();
        if (k == Kind::Flags && s_ChangedOnly) {
            static int s_Tick;
            if (++s_Tick % 30 == 0) st.dirty = true;
        }
        if (st.dirty) Rebuild(k);
        int count = s_FilteredCount[ki];
        int page = count ? st.cursor / PageRows : 0;
        int pages = count ? (count + PageRows - 1) / PageRows : 1;
        Fmt title;
        switch (k) {
            case Kind::Actors: title.S("Actors"); if (actors::ScanPercent() >= 0) title.S(" (scan ").I(actors::ScanPercent()).S("%)"); if (s_ShowSystem) title.S(" all"); break;
            case Kind::Spawner: title.S("Spawner [").S(SpawnCategories[st.category]).S("] at ").S(SpawnPlaces[s_SpawnPlace]).S("  drops ").I(actors::DropCount()); break;
            case Kind::Flags:
                title.S("Flags [").S(FlagCategories[st.category]).S("]");
                if (s_ChangedOnly) title.S(" changed");
                if (s_NamedOnly) title.S(" named");
                if (!gamedata::Ready()) title.S(" (GameData not found)");
                break;
            case Kind::Travel: title.S("Travel"); if (travel::Armed()) title.S(" (armed)"); break;
        }
        title.S("  ").I(page + 1).S("/").I(pages).S("  n=").I(count);
        if (st.filter[0]) title.S("  \"").S(st.filter).S("\"");
        overlay::Put(1, row++, title.b, Yellow);
        int first = page * PageRows;
        for (int i = first; i < first + PageRows && i < count; i++) {
            int item = int(s_Filtered[ki][i]);
            Fmt line;
            u32 color = White;
            if (k == Kind::Actors) {
                const auto& a = s_ActorAll[item];
                line.F(a.dist).S("m  ").S(a.name);
            } else if (k == Kind::Travel) {
                char map[48], spawn[48], label[48];
                const char* l = s_TravelFile + s_TravelLine[item];
                Field(l, 1, map, sizeof(map));
                Field(l, 2, spawn, sizeof(spawn));
                Field(l, 4, label, sizeof(label));
                line.S(map).S("  ").S(spawn);
                if (label[0] && label[0] != 'o') line.S("  (").S(label).S(")");
            } else if (k == Kind::Spawner) {
                char name[40], eng[32];
                const char* l = s_SpawnFile + s_SpawnLine[item];
                Field(l, 0, name, sizeof(name));
                Field(l, 1, eng, sizeof(eng));
                line.S(name);
                if (eng[0]) line.S(" (").S(eng).S(")");
            } else {
                u32 v = 0;
                bool ok = FlagValue(item, &v);
                auto kind = s_FlagKind[item];
                if (!ok) line.S("?  ");
                else if (kind == gamedata::Bool) { line.S(v ? "1  " : "0  "); color = v ? Green : White; }
                else if (kind == gamedata::Float) { float f; memcpy(&f, &v, 4); line.F(f).S("  "); }
                else if (kind == gamedata::Enum) line.H(v).S("  ");
                else line.I(s32(v)).S("  ");
                const char* name = s_FlagFile + s_FlagName[item];
                if (name[0]) line.S(name); else line.H(s_FlagHash[item]);
            }
            if (i == st.cursor) overlay::Highlight(row, CursorBg);
            overlay::Put(2, row++, line.b, color);
        }
        Fmt help;
        switch (k) {
            case Kind::Actors: help.S("A go X del Y frz R scan - sys + find"); break;
            case Kind::Spawner: help.S("A spawn  RS front/above/below  X pot drops  Y restore  R give  L remove  - category  + find"); break;
            case Kind::Flags: help.S("A toggle/+1 Y -1 X changes - type R named + find"); break;
            case Kind::Travel: help.S("A travel (menu closes, Link enters the nearest exit)  Y cancel  + find"); break;
        }
        overlay::Put(1, overlay::Rows - 3, help.b, Gray);
        overlay::Put(1, overlay::Rows - 4, "Lt/Rt page  ZL first  ZR last", Gray);
        if (st.picker.active) DrawPicker(st);
    }

}
