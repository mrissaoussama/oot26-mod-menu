#include "menu.hpp"
#include "overlay.hpp"
#include "pad.hpp"
#include "game.hpp"
#include "sdfs.hpp"
#include "server.hpp"
#include "log.hpp"
#include <cstring>

namespace oot::menu {

    namespace {

        constexpr u32 White = 0xFFFFFFFF, Gray = 0xFFA0A0A0, Yellow = 0xFF40E0FF, Green = 0xFF60FF60, Red = 0xFF6060FF;
        constexpr u32 CursorBg = 0xF0704020;
        constexpr u64 OpenCombo = pad::L | pad::R | pad::Down;

        enum class Page { Main, Link, Tas, Watches };

        bool s_Open;
        bool s_PendingRecord;
        Page s_Page = Page::Main;
        int s_Cursor;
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
                case Page::Main: return 4;
                case Page::Tas: return 3 + (s_FileCount > 0 ? s_FileCount : 0);
                default: return 0;
            }
        }

        void Enter(Page p) {
            s_Page = p;
            s_Cursor = 0;
            if (p == Page::Tas) ListFiles();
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
                    else if (s_Cursor == 2) Enter(Page::Watches);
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
                    } else {
                        int i = s_Cursor - 3;
                        Fmt path; path.S(sdfs::TasDir).S("/").S(s_Files[i]);
                        s32 n = pad::PlayFile(path.b);
                        Fmt s;
                        if (n > 0) { s.S("playing ").S(s_Files[i]); Toggle(); }
                        else s.S("load failed: ").S(s_Files[i]);
                        SetStatus(s.b);
                    }
                    break;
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
            overlay::Put(1, 0, title.b, Yellow);
            int row = 2;
            switch (s_Page) {
                case Page::Main:
                    Item(row++, 0, "Link");
                    Item(row++, 1, "TAS");
                    Item(row++, 2, "Watches");
                    Item(row++, 3, "Close");
                    break;
                case Page::Link:
                    overlay::Put(1, row++, "Link", Yellow);
                    DrawLink(row);
                    break;
                case Page::Tas: {
                    overlay::Put(1, row++, "TAS  (sd:/oottools/tas)", Yellow);
                    Item(row++, 0, pad::Recording() ? "Stop recording and save" : "Start recording", pad::Recording() ? Red : White);
                    Item(row++, 1, "Stop playback");
                    Item(row++, 2, "Refresh list");
                    if (s_FileCount < 0) overlay::Put(2, row++, "sd card unavailable", Red);
                    for (int i = 0; i < s_FileCount && row < overlay::Rows - 2; i++) {
                        Fmt f; f.S("play ").S(s_Files[i]);
                        Item(row++, 3 + i, f.b, Green);
                    }
                    break;
                }
                case Page::Watches: {
                    overlay::Put(1, row++, "Watches", Yellow);
                    DrawLink(row);
                    auto st = pad::LatestReal();
                    Fmt b; b.S("pad ").H(st.buttons).S("  L ").I(st.lx).S(",").I(st.ly).S("  R ").I(st.rx).S(",").I(st.ry);
                    overlay::Put(2, row++, b.b, Gray);
                    Fmt t; t.S("polls ").I(pad::GetPollCount()); overlay::Put(2, row++, t.b, Gray);
                    break;
                }
            }
            overlay::Put(1, overlay::Rows - 2, s_Status, Gray);
            overlay::Put(1, overlay::Rows - 1, "A select  B back  L+R+Down close", Gray);
        }

    }

    void Toggle() {
        s_Open = !s_Open;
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

    void OnFrame() {
        u64 now = pad::LatestReal().buttons;
        static u64 s_ComboPrev;
        bool combo = (now & OpenCombo) == OpenCombo && (s_ComboPrev & OpenCombo) != OpenCombo;
        s_ComboPrev = now;
        if (combo) { Toggle(); return; }
        if (!s_Open) return;
        HandleInput();
        if (s_Open) Draw();
    }

}
