#include "settings.hpp"
#include "sdfs.hpp"

namespace oot::settings {

    namespace {
        constexpr const char* Path = "sd:/oottools/settings.txt";
        constexpr int MaxKeys = 48;
        constexpr int KeySize = 32;
        constexpr int ValueSize = 64;

        char s_Keys[MaxKeys][KeySize];
        char s_Values[MaxKeys][ValueSize];
        int s_Count;
        bool s_Loaded;
        char s_File[MaxKeys * (KeySize + ValueSize + 2) + 16];

        bool Eq(const char* a, const char* b) {
            while (*a && *a == *b) { a++; b++; }
            return *a == *b;
        }

        void Copy(char* dst, int size, const char* src, int len) {
            int n = len < size - 1 ? len : size - 1;
            for (int i = 0; i < n; i++) dst[i] = src[i];
            dst[n] = 0;
        }

        int Find(const char* key) {
            for (int i = 0; i < s_Count; i++) if (Eq(s_Keys[i], key)) return i;
            return -1;
        }
    }

    bool Loaded() { return s_Loaded; }

    void Load() {
        s_Loaded = true;
        s64 n = sdfs::ReadAll(Path, s_File, sizeof(s_File) - 1);
        if (n <= 0) return;
        s_File[n] = 0;
        const char* p = s_File;
        while (*p && s_Count < MaxKeys) {
            const char* eol = p;
            while (*eol && *eol != '\n') eol++;
            const char* eq = p;
            while (eq < eol && *eq != '=') eq++;
            if (eq < eol && eq > p && *p != '#') {
                const char* ve = eol;
                if (ve > eq + 1 && ve[-1] == '\r') ve--;
                Copy(s_Keys[s_Count], KeySize, p, eq - p);
                Copy(s_Values[s_Count], ValueSize, eq + 1, ve - eq - 1);
                s_Count++;
            }
            p = *eol ? eol + 1 : eol;
        }
    }

    void Save() {
        int n = 0;
        auto put = [&](const char* s) { while (*s && n < int(sizeof(s_File)) - 2) s_File[n++] = *s++; };
        for (int i = 0; i < s_Count; i++) { put(s_Keys[i]); put("="); put(s_Values[i]); put("\n"); }
        sdfs::WriteAll(Path, s_File, n);
    }

    const char* Get(const char* key) {
        int i = Find(key);
        return i < 0 ? nullptr : s_Values[i];
    }

    void Set(const char* key, const char* value) {
        int i = Find(key);
        if (i < 0) {
            if (s_Count == MaxKeys) return;
            i = s_Count++;
            int k = 0;
            while (key[k]) k++;
            Copy(s_Keys[i], KeySize, key, k);
        }
        int v = 0;
        while (value[v]) v++;
        Copy(s_Values[i], ValueSize, value, v);
    }

    int GetInt(const char* key, int fallback) {
        const char* v = Get(key);
        if (!v || !*v) return fallback;
        bool neg = *v == '-';
        if (neg) v++;
        int r = 0;
        while (*v >= '0' && *v <= '9') r = r * 10 + (*v++ - '0');
        return neg ? -r : r;
    }

    void SetInt(const char* key, int value) {
        char b[16];
        int n = 0;
        unsigned u = value < 0 ? -value : value;
        char d[12];
        int k = 0;
        do { d[k++] = '0' + u % 10; u /= 10; } while (u);
        if (value < 0) b[n++] = '-';
        while (k) b[n++] = d[--k];
        b[n] = 0;
        Set(key, b);
    }

    bool ParseFloat(const char*& p, float& out) {
        bool neg = false;
        while (*p == ' ') p++;
        if (*p == '-' || *p == '+') { neg = *p == '-'; p++; }
        if ((*p < '0' || *p > '9') && *p != '.') return false;
        double v = 0;
        while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
        if (*p == '.') {
            p++;
            double scale = 0.1;
            while (*p >= '0' && *p <= '9') { v += (*p++ - '0') * scale; scale *= 0.1; }
        }
        out = static_cast<float>(neg ? -v : v);
        return true;
    }

    int FormatFloat(char* out, int size, float v) {
        int n = 0;
        auto put = [&](char c) { if (n < size - 1) out[n++] = c; };
        if (v != v) { put('0'); out[n] = 0; return n; }
        if (v < 0) { put('-'); v = -v; }
        long long whole = static_cast<long long>(v);
        double frac = v - whole;
        char d[24];
        int k = 0;
        do { d[k++] = '0' + whole % 10; whole /= 10; } while (whole && k < 20);
        while (k) put(d[--k]);
        put('.');
        for (int i = 0; i < 4; i++) { frac *= 10; int x = static_cast<int>(frac); put('0' + x); frac -= x; }
        out[n] = 0;
        return n;
    }

    float GetFloat(const char* key, float fallback) {
        const char* v = Get(key);
        float f;
        return v && ParseFloat(v, f) ? f : fallback;
    }

    void SetFloat(const char* key, float value) {
        char b[32];
        FormatFloat(b, sizeof(b), value);
        Set(key, b);
    }

}
