#include "pad.hpp"
#include "log.hpp"
#include "sdfs.hpp"
#include "mem.hpp"
#include <atomic>

namespace nn::hid {
    struct NpadFullKeyState;
    int GetNpadStates(NpadFullKeyState*, int, const unsigned int&);
}

namespace oot::pad {

    namespace {

        constexpr u32 MaxEntries = 1 << 16;
        constexpr int MaxStates = 16;

        Entry s_Entries[MaxEntries];
        u32 s_Count;
        u32 s_LastFrame;
        u32 s_Cursor;

        std::atomic<u32> s_State{static_cast<u32>(TasState::Idle)};
        std::atomic<u32> s_Frame{0};

        /* Double buffer for the input of the current TAS frame, read by the hid thread. */
        Entry s_Current[2];
        std::atomic<u32> s_CurrentIndex{0};

        State s_LastReal[MaxStates];
        std::atomic<int> s_LastRealCount{0};
        std::atomic<u64> s_Polls{0};
        std::atomic<bool> s_LayoutOk{false};
        bool s_LayoutLogged;
        std::atomic<bool> s_Blocked{false};
        std::atomic<u32> s_Nudge{0};
        std::atomic<u32> s_StartDelay{0};

        /* TAS frames are game logic frames: the game's frame counter (main+0x4E84BA0, PracticeROM frame_counter)
           counts its updates, so lag, dropped or repeated presents and pauses don't shift the inputs. A TAS frame
           is chosen when the game reads the controller. Without the counter, presented frames are counted. */
        constexpr u64 GameFrameCounter = 0x4E84BA0;
        std::atomic<bool> s_GameClock{false};
        std::atomic<u32> s_StartGF{0};
        std::atomic<bool> s_RecGameClock{false};
        u32 s_RecStartGF, s_RecLastGF;

        bool ReadGameFrame(u32* out) {
            u64 a = mem::MainBase() + GameFrameCounter;
            if (!mem::Accessible(a, 4, Perm_R)) return false;
            *out = *reinterpret_cast<const volatile u32*>(a);
            return true;
        }

        std::atomic<u64> s_ComboHold{0};
        constexpr u64 Dpad = (1 << 12) | (1 << 13) | (1 << 14) | (1 << 15);

        /* L+R+D-pad are tool combos: the game must not see them. */
        bool ToolCombo(const State* s, int n) {
            u64 hold = s_ComboHold.load();
            if (!hold) return false;
            for (int i = 0; i < n; i++) {
                if ((s[i].buttons & hold) != hold) continue;
                if (hold == LS || (s[i].buttons & Dpad)) return true;
            }
            return false;
        }

        /* Recording. */
        Entry s_Rec[MaxEntries];
        u32 s_RecCount;
        u32 s_RecFrame;
        std::atomic<bool> s_Recording{false};
        std::atomic<bool> s_RecPaused{false};
        /* One buffer for script files read from the SD card and for the text of a finished recording
           (a recording is written out before anything else is loaded). */
        constexpr u64 FileBufSize = 2 << 20;
        char s_FileBuf[FileBufSize];
        constexpr u64 RecTextSize = FileBufSize;
        char* const s_RecText = s_FileBuf;

        struct KeyName { const char* name; u32 bit; };
        constexpr KeyName Keys[] = {
            {"KEY_A", 0}, {"KEY_B", 1}, {"KEY_X", 2}, {"KEY_Y", 3},
            {"KEY_LSTICK", 4}, {"KEY_RSTICK", 5}, {"KEY_L", 6}, {"KEY_R", 7},
            {"KEY_ZL", 8}, {"KEY_ZR", 9}, {"KEY_PLUS", 10}, {"KEY_MINUS", 11},
            {"KEY_DLEFT", 12}, {"KEY_DUP", 13}, {"KEY_DRIGHT", 14}, {"KEY_DDOWN", 15},
            {"KEY_SL", 24}, {"KEY_SR", 25},
        };

        /* hid also reports stick directions as buttons (bits 16-23). */
        u64 StickBits(s32 lx, s32 ly, s32 rx, s32 ry) {
            constexpr s32 T = 0x4000;
            u64 b = 0;
            if (lx < -T) b |= 1ull << 16;
            if (ly > T) b |= 1ull << 17;
            if (lx > T) b |= 1ull << 18;
            if (ly < -T) b |= 1ull << 19;
            if (rx < -T) b |= 1ull << 20;
            if (ry > T) b |= 1ull << 21;
            if (rx > T) b |= 1ull << 22;
            if (ry < -T) b |= 1ull << 23;
            return b;
        }

        void CheckLayout(const State* s, int n) {
            if (s_LayoutOk.load() || n < 2) return;
            s64 d = s[0].sampling - s[1].sampling;
            bool ok = (d == 1 || d == -1) && s[0].sampling > 0;
            if (!s_LayoutLogged) {
                s_LayoutLogged = true;
                Line l; l << "[oottools] pad layout check n="; l.Dec(n) << " s0="; l.Dec(s[0].sampling) << " s1="; l.Dec(s[1].sampling);
                l << (ok ? " ok " : " MISMATCH ");
                l.Bytes(s, 0x50);
            }
            if (ok) s_LayoutOk.store(true);
        }

        void Override(State* s, int n) {
            const Entry& e = s_Current[s_CurrentIndex.load(std::memory_order_acquire)];
            u64 buttons = e.buttons | StickBits(e.lx, e.ly, e.rx, e.ry);
            for (int i = 0; i < n; i++) {
                s[i].buttons = buttons;
                s[i].lx = e.lx; s[i].ly = e.ly;
                s[i].rx = e.rx; s[i].ry = e.ry;
                s[i].attributes |= 1; /* connected */
            }
        }

        void Neutral(State* s, int n) {
            for (int i = 0; i < n; i++) {
                s[i].buttons = 0;
                s[i].lx = s[i].ly = s[i].rx = s[i].ry = 0;
            }
        }

        void SetCurrent(const Entry& e) {
            u32 next = s_CurrentIndex.load() ^ 1;
            s_Current[next] = e;
            s_CurrentIndex.store(next, std::memory_order_release);
        }

        /* The input for TAS frame f (neutral when the script has no line for it). */
        void Select(u32 f) {
            while (s_Cursor < s_Count && s_Entries[s_Cursor].frame < f) s_Cursor++;
            Entry e{f, 0, 0, 0, 0, 0};
            if (s_Cursor < s_Count && s_Entries[s_Cursor].frame == f) e = s_Entries[s_Cursor];
            s_Frame.store(f);
            SetCurrent(e);
        }

        /* Parsing helpers. */
        bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

        bool ParseInt(const char*& p, const char* end, s32& out) {
            bool neg = false;
            if (p < end && (*p == '-' || *p == '+')) { neg = *p == '-'; p++; }
            if (p >= end || *p < '0' || *p > '9') return false;
            s64 v = 0;
            while (p < end && *p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
            out = static_cast<s32>(neg ? -v : v);
            return true;
        }

        bool TokenEq(const char* a, u64 len, const char* b) {
            u64 i = 0;
            for (; i < len; i++) if (!b[i] || a[i] != b[i]) return false;
            return b[i] == 0;
        }

        s32 Clamp(s32 v) { return v < -32767 ? -32767 : v > 32767 ? 32767 : v; }

    }

    HOOK_DEFINE_TRAMPOLINE(FullKeyHook) {
        static int Callback(nn::hid::NpadFullKeyState* out, int count, const unsigned int& id) {
            int n = Orig(out, count, id);
            auto states = reinterpret_cast<State*>(out);
            s_Polls.fetch_add(1);
            if (id == 0 && n > 0) {
                int keep = n < MaxStates ? n : MaxStates;
                for (int i = 0; i < keep; i++) s_LastReal[i] = states[i];
                s_LastRealCount.store(keep);
                u32 gf = 0;
                bool haveGF = ReadGameFrame(&gf);
                /* Recording: one line per game frame, the real input of its first read. */
                if (s_Recording.load() && !s_RecPaused.load() && s_RecGameClock.load() && haveGF && gf != s_RecLastGF) {
                    s_RecLastGF = gf;
                    State st = LatestReal();
                    u32 f = gf - s_RecStartGF;
                    s_RecFrame = f;
                    u32 buttons = static_cast<u32>(st.buttons & 0x0300FFFF);
                    if ((buttons || st.lx || st.ly || st.rx || st.ry) && s_RecCount < MaxEntries)
                        s_Rec[s_RecCount++] = Entry{f, buttons, st.lx, st.ly, st.rx, st.ry};
                }
                /* Playback: the line of the current game frame. */
                if (s_State.load() == static_cast<u32>(TasState::Playing) && s_GameClock.load() && haveGF) {
                    u32 f = gf - s_StartGF.load();
                    if (f > s_LastFrame) Stop();
                    else if (f != s_Frame.load() || f == 0) Select(f);
                }
                CheckLayout(states, n);
                bool combo = ToolCombo(states, n);
                if (s_Nudge.load() && s_LayoutOk.load()) {
                    if (s_Blocked.load()) Neutral(states, n);
                    for (int i = 0; i < n; i++) { states[i].lx = 0; states[i].ly = 4000; }
                }
                else if ((s_Blocked.load() || combo) && s_LayoutOk.load()) Neutral(states, n);
                else if (s_State.load() == static_cast<u32>(TasState::Playing) && s_LayoutOk.load()) Override(states, n);
            }
            return n;
        }
    };

    void PollNow() {
        static State buf[MaxStates];
        unsigned int id = 0;
        nn::hid::GetNpadStates(reinterpret_cast<nn::hid::NpadFullKeyState*>(buf), MaxStates, id);
    }

    void InstallHooks() {
        FullKeyHook::InstallAtFuncPtr(static_cast<int (*)(nn::hid::NpadFullKeyState*, int, const unsigned int&)>(nn::hid::GetNpadStates));
    }

    void SetComboHold(u64 mask) { s_ComboHold.store(mask); }
    u64 ComboHold() { return s_ComboHold.load(); }

    bool StartPending() { return s_StartDelay.load() != 0; }

    void Nudge(u32 frames) { s_Nudge.store(frames + 1); }

    void OnFrame() {
        if (u32 nf = s_Nudge.load()) s_Nudge.store(nf - 1);
        if (u32 d = s_StartDelay.load()) { s_StartDelay.store(d - 1); if (d == 1) Play(); }
        if (s_Recording.load() && !s_RecPaused.load() && !s_RecGameClock.load()) {
            State st = LatestReal();
            u32 f = ++s_RecFrame;
            u32 buttons = static_cast<u32>(st.buttons & 0x0300FFFF);
            if ((buttons || st.lx || st.ly || st.rx || st.ry) && s_RecCount < MaxEntries)
                s_Rec[s_RecCount++] = Entry{f, buttons, st.lx, st.ly, st.rx, st.ry};
        }
        if (s_State.load() != static_cast<u32>(TasState::Playing) || s_GameClock.load()) return;
        /* Fallback without the game's frame counter: one TAS frame per presented frame. */
        u32 f = s_Frame.load() + 1;
        if (f > s_LastFrame) { Stop(); return; }
        Select(f);
    }

    s32 LoadScript(const char* text, u64 size) {
        Stop();
        const char* p = text;
        const char* end = text + size;
        u32 count = 0;
        u32 last = 0;
        while (p < end && count < MaxEntries) {
            const char* eol = p;
            while (eol < end && *eol != '\n') eol++;
            const char* q = p;
            while (q < eol && IsSpace(*q)) q++;
            Entry e{};
            s32 frame;
            if (q < eol && ParseInt(q, eol, frame) && frame >= 0) {
                e.frame = static_cast<u32>(frame);
                while (q < eol && IsSpace(*q)) q++;
                /* Keys separated by ';' up to the next space. */
                const char* ks = q;
                while (q < eol && !IsSpace(*q)) q++;
                const char* ke = q;
                while (ks < ke) {
                    const char* t = ks;
                    while (t < ke && *t != ';') t++;
                    for (auto& k : Keys) if (TokenEq(ks, t - ks, k.name)) e.buttons |= 1u << k.bit;
                    ks = t < ke ? t + 1 : t;
                }
                while (q < eol && IsSpace(*q)) q++;
                s32 v;
                if (ParseInt(q, eol, v)) { e.lx = Clamp(v); if (q < eol && *q == ';') { q++; if (ParseInt(q, eol, v)) e.ly = Clamp(v); } }
                while (q < eol && IsSpace(*q)) q++;
                if (ParseInt(q, eol, v)) { e.rx = Clamp(v); if (q < eol && *q == ';') { q++; if (ParseInt(q, eol, v)) e.ry = Clamp(v); } }
                if (count && e.frame <= s_Entries[count - 1].frame) {
                    /* Scripts are sorted; a repeated frame replaces the previous line. */
                    if (e.frame == s_Entries[count - 1].frame) s_Entries[count - 1] = e;
                } else {
                    s_Entries[count++] = e;
                }
                if (e.frame > last) last = e.frame;
            }
            p = eol < end ? eol + 1 : eol;
        }
        s_Count = count;
        s_LastFrame = last;
        s_State.store(static_cast<u32>(count ? TasState::Loaded : TasState::Idle));
        Line l; l << "[oottools] tas loaded entries="; l.Dec(count) << " last frame="; l.Dec(last);
        return static_cast<s32>(count);
    }

    void Play() {
        if (!s_Count) return;
        s_Cursor = 0;
        s_Frame.store(0);
        Entry e{0, 0, 0, 0, 0, 0};
        if (s_Entries[0].frame == 0) e = s_Entries[0];
        SetCurrent(e);
        u32 gf = 0;
        bool clock = ReadGameFrame(&gf);
        s_StartGF.store(gf);
        s_GameClock.store(clock);
        s_State.store(static_cast<u32>(TasState::Playing));
        Line l; l << "[oottools] tas play, layout "; l << (s_LayoutOk.load() ? "ok" : "NOT CONFIRMED (no override)");
        l << (clock ? ", game frames" : ", presented frames (game frame counter not found)");
    }

    void Stop() {
        if (s_State.load() == static_cast<u32>(TasState::Playing)) {
            Line l; l << "[oottools] tas stop at frame "; l.Dec(s_Frame.load());
        }
        s_State.store(static_cast<u32>(s_Count ? TasState::Loaded : TasState::Idle));
    }

    TasState GetTasState() { return static_cast<TasState>(s_State.load()); }
    u32 GetTasFrame() { return s_Frame.load(); }
    u32 GetTasLength() { return s_LastFrame; }
    u64 GetPollCount() { return s_Polls.load(); }
    bool LayoutConfirmed() { return s_LayoutOk.load(); }

    State LatestReal() {
        State best{};
        int n = s_LastRealCount.load();
        for (int i = 0; i < n; i++) if (i == 0 || s_LastReal[i].sampling > best.sampling) best = s_LastReal[i];
        return best;
    }

    State Effective() {
        State st = LatestReal();
        if (s_State.load() == static_cast<u32>(TasState::Playing) && s_LayoutOk.load()) {
            const Entry& e = s_Current[s_CurrentIndex.load(std::memory_order_acquire)];
            st.buttons = e.buttons;
            st.lx = e.lx; st.ly = e.ly; st.rx = e.rx; st.ry = e.ry;
        }
        return st;
    }

    void SetBlocked(bool blocked) { s_Blocked.store(blocked); }

    void RecordStart() {
        s_RecCount = 0;
        s_RecFrame = 0;
        u32 gf = 0;
        bool clock = ReadGameFrame(&gf);
        s_RecStartGF = gf;
        s_RecLastGF = gf - 1;
        s_RecGameClock.store(clock);
        s_RecPaused.store(false);
        s_Recording.store(true);
        Line l; l << "[oottools] recording";
    }

    bool Recording() { return s_Recording.load(); }
    void RecordPause(bool paused) { s_RecPaused.store(paused); }
    u32 RecordFrames() { return s_RecFrame; }

    const char* RecordStop(u64* size) {
        s_Recording.store(false);
        u64 n = 0;
        auto put = [&](const char* t) { while (*t && n < RecTextSize - 1) s_RecText[n++] = *t++; };
        auto num = [&](s64 v) {
            char d[24]; int k = 0; bool neg = v < 0; u64 u = neg ? -v : v;
            do { d[k++] = '0' + u % 10; u /= 10; } while (u);
            if (neg) put("-");
            while (k && n < RecTextSize - 1) s_RecText[n++] = d[--k];
        };
        for (u32 i = 0; i < s_RecCount && n < RecTextSize - 128; i++) {
            const Entry& e = s_Rec[i];
            num(e.frame); put(" ");
            bool any = false;
            for (auto& k : Keys) if (e.buttons & (1u << k.bit)) { if (any) put(";"); put(k.name); any = true; }
            if (!any) put("NONE");
            put(" "); num(e.lx); put(";"); num(e.ly); put(" "); num(e.rx); put(";"); num(e.ry); put("\n");
        }
        /* End marker so the script keeps the full length. */
        num(s_RecFrame); put(" NONE 0;0 0;0\n");
        s_RecText[n] = 0;
        *size = n;
        Line l; l << "[oottools] recorded frames="; l.Dec(s_RecFrame) << " lines="; l.Dec(s_RecCount);
        return s_RecText;
    }

    s32 PlayFile(const char* path, u32 delayFrames) {
        s64 n = sdfs::ReadAll(path, s_FileBuf, FileBufSize);
        if (n < 0) return -1;
        s32 count = LoadScript(s_FileBuf, static_cast<u64>(n));
        if (count > 0) {
            if (delayFrames) s_StartDelay.store(delayFrames);
            else Play();
        }
        return count;
    }

    void CopyLastReal(State* out, int max, int* count) {
        int n = s_LastRealCount.load();
        if (n > max) n = max;
        for (int i = 0; i < n; i++) out[i] = s_LastReal[i];
        *count = n;
    }

}
