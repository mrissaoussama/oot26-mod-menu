#include "spawn.hpp"
#include "game.hpp"
#include "mem.hpp"
#include "log.hpp"
#include <atomic>
#include <cstring>

namespace oot::spawn {

    namespace {
        constexpr u64 RequestCreateActor = 0x372a70;
        constexpr u64 ActorMgrPtr = 0x4e91888;

        struct CreateArg {
            float pos[3];
            float rot[9];
            float scale[3];
            u32 pad3c;
            const char* link;  /* +0x40, read without a null check */
            u8 flags48[0x10];  /* +0x48..+0x57 */
            u64 ptrs[8];       /* +0x58..+0x97 */
            u8 apply;          /* +0x98: bit0 position, bit1 rotation, bit2 scale */
            u8 pad99[7];
        };
        static_assert(sizeof(CreateArg) == 0xA0);
        static_assert(__builtin_offsetof(CreateArg, link) == 0x40 && __builtin_offsetof(CreateArg, ptrs) == 0x58 &&
                      __builtin_offsetof(CreateArg, apply) == 0x98);

        using CreateFn = bool (*)(void* mgr, const char* const* name, CreateArg* arg, void* outLink, u32 priority, void* res,
                                  void* param, void* unk7, bool sync, u32* outStatus, void** outRes);

        enum Op : u8 { OpSpawn, OpGive, OpRemove, OpCall };
        struct Pending { char name[96]; float pos[3]; float scale[3]; bool scaled; float dir[2]; bool facing; Op op; bool equip; u64 fn, a0, a1; };
        /* sead fixed string as the pouch code takes it: {char* top; s32 size; char buf[0x80]} with buf at +0x10. */
        struct PouchName { char* top; s32 size; u32 pad; char buf[0x80]; };
        constexpr u64 AddPouch = 0x110d570, AddPouchNotify = 0x110d0b0, RemovePouch = 0x33a4fa0;
        constexpr u64 PouchMgrPtr = 0x4c7e0d0, NotifyMgrPtr = 0x4e6b718;
        constexpr int QueueSize = 8;
        Pending s_Queue[QueueSize];
        std::atomic<int> s_Head{0}, s_Tail{0};
        char s_Status[96];

        void SetStatus(const char* a, const char* b = "", s64 n = -1) {
            int k = 0;
            for (const char* p = a; *p && k < 95; p++) s_Status[k++] = *p;
            for (const char* p = b; *p && k < 95; p++) s_Status[k++] = *p;
            if (n >= 0 && k < 90) {
                char d[12]; int m = 0;
                do { d[m++] = char('0' + n % 10); n /= 10; } while (n && m < 11);
                while (m && k < 95) s_Status[k++] = d[--m];
            }
            s_Status[k] = 0;
        }
    }

    namespace {
        bool Push(const char* name, const float* pos, Op op, bool equip, u64 fn = 0, u64 a0 = 0, u64 a1 = 0, const float* scale = nullptr, const float* dir = nullptr) {
            if (!name || !name[0]) return false;
            int t = s_Tail.load();
            if ((t + 1) % QueueSize == s_Head.load()) return false;
            Pending& p = s_Queue[t];
            int i = 0;
            for (; name[i] && i < 95; i++) p.name[i] = name[i];
            p.name[i] = 0;
            if (pos) memcpy(p.pos, pos, sizeof(p.pos));
            p.scaled = scale != nullptr;
            p.facing = dir != nullptr;
            if (dir) { p.dir[0] = dir[0]; p.dir[1] = dir[1]; }
            if (scale) memcpy(p.scale, scale, sizeof(p.scale));
            p.op = op;
            p.equip = equip;
            p.fn = fn; p.a0 = a0; p.a1 = a1;
            s_Tail.store((t + 1) % QueueSize);
            return true;
        }

        void RunPouch(const Pending& p, u64 m) {
            PouchName n{};
            n.top = n.buf;
            n.size = 0x80;
            for (int i = 0; p.name[i] && i < 0x7F; i++) n.buf[i] = p.name[i];
            if (p.op == OpGive) {
                void* mgr = *reinterpret_cast<void* const*>(m + PouchMgrPtr);
                if (!mgr) { SetStatus("pouch manager not ready"); return; }
                using AddFn = u64 (*)(void*, PouchName*, u64, u64, u64, u64, u64, u64, u64);
                u64 ok = reinterpret_cast<AddFn>(m + AddPouch)(mgr, &n, 0, 1, 0, 0, 0, p.equip ? 1 : 0, 0);
                void* nm = *reinterpret_cast<void* const*>(m + NotifyMgrPtr);
                if (nm) reinterpret_cast<void (*)(void*, PouchName*, u64, u64)>(m + AddPouchNotify)(nm, &n, ok & 1, 0);
                SetStatus((ok & 1) ? "given: " : "give failed: ", p.name);
            } else {
                void* mgr = *reinterpret_cast<void* const*>(m + PouchMgrPtr);
                if (!mgr) { SetStatus("pouch manager not ready"); return; }
                reinterpret_cast<u64 (*)(void*, PouchName*, u64, u64, u64, u64)>(m + RemovePouch)(mgr, &n, 1, 0, 0, 0);
                SetStatus("removed: ", p.name);
            }
            Line l; l << "[oottools] pouch " << (p.op == OpGive ? "give " : "remove ") << p.name;
        }
    }

    bool Call(u64 fn, u64 a0, u64 a1) {
        return Push("call", nullptr, OpCall, false, fn, a0, a1);
    }

    bool Give(const char* item, bool equip) { return Push(item, nullptr, OpGive, equip); }
    bool Remove(const char* item) { return Push(item, nullptr, OpRemove, false); }

    bool Request(const char* name, const float pos[3], const float scale[3]) {
        if (!Push(name, pos, OpSpawn, false, 0, 0, 0, scale)) return false;
        SetStatus("queued ", name);
        return true;
    }

    bool RequestFacing(const char* name, const float pos[3], const float dir[2]) {
        if (!Push(name, pos, OpSpawn, false, 0, 0, 0, nullptr, dir)) return false;
        SetStatus("queued ", name);
        return true;
    }

    bool InFrontOfLink(float dist, float up, float out[3]) {
        auto li = game::ReadLink();
        if (!li.valid) return false;
        float right[2], fwd[2];
        if (!game::CameraAxes(right, fwd)) { fwd[0] = 0; fwd[1] = 1; }
        out[0] = li.pos[0] + fwd[0] * dist;
        out[1] = li.pos[1] + up;
        out[2] = li.pos[2] + fwd[1] * dist;
        return true;
    }

    void Service() {
        while (s_Head.load() != s_Tail.load()) {
            int h = s_Head.load();
            Pending& p = s_Queue[h];
            u64 m = mem::MainBase();
            if (p.op == OpCall) {
                reinterpret_cast<u64 (*)(u64, u64)>(m + p.fn)(p.a0, p.a1);
                Line l; l << "[oottools] called main+"; l.Hex(p.fn);
                s_Head.store((h + 1) % QueueSize);
                continue;
            }
            if (p.op != OpSpawn) { RunPouch(p, m); s_Head.store((h + 1) % QueueSize); continue; }
            void* mgr = *reinterpret_cast<void* const*>(m + ActorMgrPtr);
            if (!mgr) { SetStatus("actor manager not ready"); s_Head.store((h + 1) % QueueSize); continue; }
            CreateArg a{};
            memcpy(a.pos, p.pos, sizeof(a.pos));
            a.rot[0] = a.rot[4] = a.rot[8] = 1.0f;
            if (p.facing) {
                /* yaw only, row-major: column 2 (local +Z) = dir, column 0 (local +X) = up x dir */
                const float x = p.dir[0], z = p.dir[1];
                const float r[9] = {z, 0, x, 0, 1, 0, -x, 0, z};
                memcpy(a.rot, r, sizeof(r));
            }
            a.scale[0] = a.scale[1] = a.scale[2] = 1.0f;
            if (p.scaled) memcpy(a.scale, p.scale, sizeof(a.scale));
            a.link = "";
            a.apply = p.scaled ? 7 : 3;
            const char* name = p.name;
            u32 status = 0xFFFFFFFF;
            auto fn = reinterpret_cast<CreateFn>(m + RequestCreateActor);
            bool ok = fn(mgr, &name, &a, nullptr, 1, nullptr, nullptr, nullptr, false, &status, nullptr);
            if (ok) SetStatus("spawn requested: ", p.name);
            else SetStatus("spawn failed, status ", "", status);
            Line l; l << "[oottools] spawn " << p.name << (ok ? " ok" : " failed") << " status "; l.Dec(status);
            s_Head.store((h + 1) % QueueSize);
        }
    }

    const char* Status() { return s_Status; }

}
