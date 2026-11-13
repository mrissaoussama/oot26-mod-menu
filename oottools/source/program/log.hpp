#pragma once

#include "lib.hpp"

namespace oot {

    /* Text line built on the stack, written to the emulator log with svcOutputDebugString. */
    struct Line {
        char buf[240];
        u64 n = 0;

        Line& operator<<(const char* s) {
            while (*s && n < sizeof(buf) - 1) buf[n++] = *s++;
            return *this;
        }

        Line& Dec(s64 v) {
            if (v < 0) { *this << "-"; v = -v; }
            char d[24];
            int k = 0;
            u64 u = static_cast<u64>(v);
            do { d[k++] = '0' + u % 10; u /= 10; } while (u && k < 20);
            while (k && n < sizeof(buf) - 1) buf[n++] = d[--k];
            return *this;
        }

        /* Two decimals. */
        Line& F(float v) {
            if (v != v) return *this << "nan";
            if (v < 0) { *this << "-"; v = -v; }
            s64 c = s64(v * 100 + 0.5f);
            Dec(c / 100) << ".";
            if (c % 100 < 10) *this << "0";
            return Dec(c % 100);
        }

        Line& Hex(u64 v) {
            *this << "0x";
            bool started = false;
            for (int i = 15; i >= 0; i--) {
                int x = (v >> (i * 4)) & 0xF;
                if (!x && !started && i) continue;
                started = true;
                if (n < sizeof(buf) - 1) buf[n++] = "0123456789abcdef"[x];
            }
            return *this;
        }

        Line& Bytes(const void* p, u64 size) {
            auto b = static_cast<const u8*>(p);
            for (u64 i = 0; i < size && n + 3 < sizeof(buf); i++) {
                buf[n++] = "0123456789abcdef"[b[i] >> 4];
                buf[n++] = "0123456789abcdef"[b[i] & 0xF];
                if ((i & 7) == 7) buf[n++] = ' ';
            }
            return *this;
        }

        ~Line() { svcOutputDebugString(buf, n); }
    };

}
