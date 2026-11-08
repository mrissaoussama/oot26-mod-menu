#include "watches.hpp"
#include "mem.hpp"
#include "sdfs.hpp"
#include "settings.hpp"

namespace oot::watches {

    namespace {
        constexpr const char* Path = "sd:/oottools/watches.txt";

        struct Watch {
            char name[24];
            char type[8];
            char expr[96];
        };
        Watch s_Watches[Max];
        int s_Count;
        char s_File[Max * 160 + 64];

        bool Eq(const char* a, const char* b) {
            while (*a && *a == *b) { a++; b++; }
            return *a == *b;
        }

        int HexDigit(char c) {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        }

        bool Expr(const char*& p, u64& out);

        bool Term(const char*& p, u64& out) {
            while (*p == ' ') p++;
            if (*p == '[') {
                p++;
                u64 a;
                if (!Expr(p, a)) return false;
                while (*p == ' ') p++;
                if (*p != ']') return false;
                p++;
                return mem::Read(a, out);
            }
            if (p[0] == 'm' && p[1] == 'a' && p[2] == 'i' && p[3] == 'n') { p += 4; out = mem::MainBase(); return true; }
            if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
            if (HexDigit(*p) < 0) return false;
            out = 0;
            while (HexDigit(*p) >= 0) out = out * 16 + HexDigit(*p++);
            return true;
        }

        bool Expr(const char*& p, u64& out) {
            if (!Term(p, out)) return false;
            for (;;) {
                while (*p == ' ') p++;
                if (*p != '+' && *p != '-') return true;
                bool minus = *p == '-';
                p++;
                u64 t;
                if (!Term(p, t)) return false;
                out = minus ? out - t : out + t;
            }
        }

        void CopyWord(char* dst, int size, const char*& p, const char* end) {
            while (p < end && (*p == ' ' || *p == '\t')) p++;
            int n = 0;
            while (p < end && *p != ' ' && *p != '\t' && *p != '\r') { if (n < size - 1) dst[n++] = *p; p++; }
            dst[n] = 0;
        }

        int Append(char* out, int n, int size, const char* s) {
            while (*s && n < size - 1) out[n++] = *s++;
            out[n] = 0;
            return n;
        }

        int AppendHex(char* out, int n, int size, u64 v) {
            n = Append(out, n, size, "0x");
            bool started = false;
            for (int i = 15; i >= 0; i--) {
                int x = (v >> (i * 4)) & 0xF;
                if (!x && !started && i) continue;
                started = true;
                if (n < size - 1) out[n++] = "0123456789abcdef"[x];
            }
            out[n] = 0;
            return n;
        }

        int AppendDec(char* out, int n, int size, s64 v) {
            char d[24];
            int k = 0;
            u64 u = v < 0 ? -v : v;
            do { d[k++] = '0' + u % 10; u /= 10; } while (u);
            if (v < 0 && n < size - 1) out[n++] = '-';
            while (k && n < size - 1) out[n++] = d[--k];
            out[n] = 0;
            return n;
        }
    }

    int Reload() {
        s_Count = 0;
        s64 n = sdfs::ReadAll(Path, s_File, sizeof(s_File) - 1);
        if (n < 0) return -1;
        s_File[n] = 0;
        const char* p = s_File;
        while (*p && s_Count < Max) {
            const char* eol = p;
            while (*eol && *eol != '\n') eol++;
            const char* q = p;
            while (q < eol && (*q == ' ' || *q == '\t')) q++;
            if (q < eol && *q != '#') {
                Watch& w = s_Watches[s_Count];
                CopyWord(w.name, sizeof(w.name), q, eol);
                CopyWord(w.type, sizeof(w.type), q, eol);
                while (q < eol && (*q == ' ' || *q == '\t')) q++;
                int k = 0;
                while (q < eol && *q != '\r' && k < int(sizeof(w.expr)) - 1) w.expr[k++] = *q++;
                w.expr[k] = 0;
                if (w.name[0] && w.type[0] && w.expr[0]) s_Count++;
            }
            p = *eol ? eol + 1 : eol;
        }
        return s_Count;
    }

    int Count() { return s_Count; }

    void Format(int i, char* out, int size) {
        out[0] = 0;
        if (i < 0 || i >= s_Count) return;
        const Watch& w = s_Watches[i];
        int n = Append(out, 0, size, w.name);
        n = Append(out, n, size, "  ");
        const char* p = w.expr;
        u64 a = 0;
        if (!Expr(p, a)) { Append(out, n, size, "bad expression"); return; }
        if (Eq(w.type, "u8")) { u8 v; if (mem::Read(a, v)) AppendDec(out, n, size, v); else Append(out, n, size, "??"); }
        else if (Eq(w.type, "u16")) { u16 v; if (mem::Read(a, v)) AppendDec(out, n, size, v); else Append(out, n, size, "??"); }
        else if (Eq(w.type, "u32")) { u32 v; if (mem::Read(a, v)) AppendDec(out, n, size, v); else Append(out, n, size, "??"); }
        else if (Eq(w.type, "s32")) { s32 v; if (mem::Read(a, v)) AppendDec(out, n, size, v); else Append(out, n, size, "??"); }
        else if (Eq(w.type, "u64") || Eq(w.type, "hex")) { u64 v; if (mem::Read(a, v)) AppendHex(out, n, size, v); else Append(out, n, size, "??"); }
        else if (Eq(w.type, "f32")) {
            float v;
            if (mem::Read(a, v)) { char b[32]; settings::FormatFloat(b, sizeof(b), v); Append(out, n, size, b); }
            else Append(out, n, size, "??");
        } else if (Eq(w.type, "f64")) {
            double v;
            if (mem::Read(a, v)) { char b[32]; settings::FormatFloat(b, sizeof(b), static_cast<float>(v)); Append(out, n, size, b); }
            else Append(out, n, size, "??");
        } else Append(out, n, size, "unknown type");
    }

}
