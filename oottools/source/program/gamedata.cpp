#include "gamedata.hpp"
#include "mem.hpp"
#include "log.hpp"

namespace oot::gamedata {

    namespace {
        constexpr u64 RangeLo = 0x2180000000, RangeHi = 0x2190000000;
        constexpr u64 VtBoolType = 0x4C1F140, VtFloatType = 0x4C1F3C0, VtEnumType = 0x4C1F500;
        constexpr u64 VtIntObject = 0x4C20718, VtBoolObject = 0x4C20658;

        struct Table {
            u64 objs, tbl;
            u32 count, cap;
            u32 stride, value;
            u64 firstVt;
            bool ok;
        };
        Table s_Tables[KindCount];
        u64 s_LastTry;

        bool Valid(const Table& t) {
            u64 vt = 0;
            return t.ok && mem::Read(t.objs, vt) && vt == t.firstVt;
        }

        void Parse(u64 around) {
            u64 m = mem::MainBase();
            for (s64 off = -0x400; off < 0x400; off += 8) {
                u64 e = around + off;
                if (!mem::Accessible(e, 32, Perm_R)) continue;
                auto q = reinterpret_cast<const u64*>(e);
                u64 vt = q[0], count = q[1], objs = q[2], tbl = q[3];
                if (!(vt >= m && vt < m + 0x6000000) || !count || count >= 0x10000 || tbl >= objs || objs - tbl > 0x100000) continue;
                u64 firstVt = 0;
                if (!mem::Read(objs, firstVt)) continue;
                Kind k = KindCount;
                u32 stride = 0, value = 0x1C;
                if (vt == m + VtBoolType) { k = Bool; stride = 0x18; value = 0x16; }
                else if (vt == m + VtFloatType) { k = Float; stride = 0x28; }
                else if (vt == m + VtEnumType) { k = Enum; stride = 0x38; }
                else if (firstVt == m + VtIntObject) { k = Int; stride = 0x28; }
                if (k == KindCount || s_Tables[k].ok) continue;
                s_Tables[k] = Table{objs, tbl, u32(count), u32((objs - tbl) / 8), stride, value, firstVt, true};
            }
        }

        bool Find() {
            for (auto& t : s_Tables) t = {};
            u64 target = mem::MainBase() + VtBoolType;
            for (u64 a = RangeLo; a < RangeHi;) {
                MemoryInfo info{};
                u32 page = 0;
                if (R_FAILED(svcQueryMemory(&info, &page, a)) || info.addr + info.size <= a) break;
                u64 end = info.addr + info.size < RangeHi ? info.addr + info.size : RangeHi;
                if (info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw) {
                    for (u64 p = (a + 7) & ~7ull; p + 8 <= end; p += 8) {
                        if (*reinterpret_cast<const u64*>(p) == target) {
                            Parse(p);
                            if (s_Tables[Bool].ok) break;
                        }
                    }
                }
                if (s_Tables[Bool].ok) break;
                a = info.addr + info.size;
            }
            Line l; l << "[oottools] gamedata tables:";
            const char* names[] = {" bool", " int", " float", " enum"};
            for (int k = 0; k < KindCount; k++) if (s_Tables[k].ok) { l << names[k] << "="; l.Dec(s_Tables[k].count); }
            return s_Tables[Bool].ok;
        }

        /* Same open addressing as the game: slot = hash % capacity, linear probing, empty slot = hash 0. */
        bool Index(const Table& t, u32 hash, u32* index) {
            if (!t.cap) return false;
            u32 slot = hash % t.cap;
            for (u32 i = 0; i < t.cap; i++) {
                auto e = reinterpret_cast<const u32*>(t.tbl + u64(slot) * 8);
                if (e[0] == 0) break;
                if (e[0] == hash) { *index = e[1]; return e[1] < t.count; }
                if (++slot == t.cap) slot = 0;
            }
            /* Fallback: linear search (capacity may not be what the probe assumes). */
            for (u32 i = 0; i < t.cap; i++) {
                auto e = reinterpret_cast<const u32*>(t.tbl + u64(i) * 8);
                if (e[0] == hash && e[1] < t.count) { *index = e[1]; return true; }
            }
            return false;
        }

        u64 Address(Kind k, u32 hash) {
            if (!Ready() || !Valid(s_Tables[k])) return 0;
            u32 idx;
            if (!Index(s_Tables[k], hash, &idx)) return 0;
            return s_Tables[k].objs + u64(idx) * s_Tables[k].stride + s_Tables[k].value;
        }
    }

    bool Ready() {
        if (Valid(s_Tables[Bool])) return true;
        u64 now = svcGetSystemTick();
        if (s_LastTry && now - s_LastTry < 19200000ull * 3) return false;
        s_LastTry = now;
        return Find() && Valid(s_Tables[Bool]);
    }

    bool Get(Kind k, u32 hash, u32* value) {
        u64 a = Address(k, hash);
        if (!a) return false;
        *value = k == Bool ? *reinterpret_cast<const u8*>(a) : *reinterpret_cast<const u32*>(a);
        return true;
    }

    bool Set(Kind k, u32 hash, u32 value) {
        u64 a = Address(k, hash);
        if (!a) return false;
        if (k == Bool) {
            auto p = reinterpret_cast<u8*>(a);
            p[0] = p[1] = value ? 1 : 0;
        } else {
            auto p = reinterpret_cast<u32*>(a);
            p[0] = p[1] = value;
        }
        return true;
    }

    namespace {
        constexpr u64 StrAnchor = 0x0000001F1D6189DAull;
        constexpr u64 StrFirst = 0x207C, StrStride = 0x108;
        u64 s_StrAnchor;
        u64 s_StrLastTry;

        u64 StrBase() {
            u64 v = 0;
            if (s_StrAnchor && mem::Read(s_StrAnchor, v) && v == StrAnchor) return s_StrAnchor + StrFirst - StrMap * StrStride;
            s_StrAnchor = 0;
            u64 now = svcGetSystemTick();
            if (s_StrLastTry && now - s_StrLastTry < 19200000ull * 3) return 0;
            s_StrLastTry = now;
            for (u64 a = RangeLo; a < RangeHi && !s_StrAnchor;) {
                MemoryInfo info{};
                u32 page = 0;
                if (R_FAILED(svcQueryMemory(&info, &page, a)) || info.addr + info.size <= a) break;
                u64 end = info.addr + info.size < RangeHi ? info.addr + info.size : RangeHi;
                if (info.type != 0 && (info.perm & Perm_Rw) == Perm_Rw) {
                    for (u64 p = (a + 7) & ~7ull; p + 8 <= end; p += 8) {
                        if (*reinterpret_cast<const u64*>(p) != StrAnchor) continue;
                        const char* name = reinterpret_cast<const char*>(p + StrFirst);
                        if (!mem::Accessible(p + StrFirst, 64, Perm_R)) continue;
                        int n = 0;
                        while (n < 64 && name[n] >= 0x20 && name[n] < 0x7F) n++;
                        if (n >= 3 && n < 64 && name[n] == 0) { s_StrAnchor = p; break; }
                    }
                }
                a = info.addr + info.size;
            }
            Line l; l << "[oottools] gamedata strings at "; l.Hex(s_StrAnchor);
            return s_StrAnchor ? s_StrAnchor + StrFirst - StrMap * StrStride : 0;
        }
    }

    bool GetString(int index, char* out, int max) {
        u64 base = StrBase();
        if (!base || max <= 0) return false;
        const char* s = reinterpret_cast<const char*>(base + u64(index) * StrStride);
        int n = 0;
        for (; n < max - 1 && n < 63 && s[n]; n++) out[n] = s[n];
        out[n] = 0;
        return true;
    }

    bool SetString(int index, const char* value) {
        u64 base = StrBase();
        if (!base) return false;
        char* s = reinterpret_cast<char*>(base + u64(index) * StrStride);
        int n = 0;
        for (; n < 63 && value[n]; n++) s[n] = value[n];
        for (int i = n; i < 64; i++) s[i] = 0;
        return true;
    }

    Kind KindFromName(const char* n) {
        auto eq = [](const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return *a == *b; };
        if (eq(n, "Bool")) return Bool;
        if (eq(n, "Int")) return Int;
        if (eq(n, "Float")) return Float;
        if (eq(n, "Enum")) return Enum;
        return KindCount;
    }

}
