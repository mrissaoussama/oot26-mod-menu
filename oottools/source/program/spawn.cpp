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

        struct Pending { char name[96]; float pos[3]; };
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

    bool Request(const char* name, const float pos[3]) {
        if (!name || !name[0]) return false;
        int t = s_Tail.load();
        if ((t + 1) % QueueSize == s_Head.load()) return false;
        Pending& p = s_Queue[t];
        int i = 0;
        for (; name[i] && i < 95; i++) p.name[i] = name[i];
        p.name[i] = 0;
        memcpy(p.pos, pos, sizeof(p.pos));
        s_Tail.store((t + 1) % QueueSize);
        SetStatus("queued ", p.name);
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
            void* mgr = *reinterpret_cast<void* const*>(m + ActorMgrPtr);
            if (!mgr) { SetStatus("actor manager not ready"); s_Head.store((h + 1) % QueueSize); continue; }
            CreateArg a{};
            memcpy(a.pos, p.pos, sizeof(a.pos));
            a.rot[0] = a.rot[4] = a.rot[8] = 1.0f;
            a.scale[0] = a.scale[1] = a.scale[2] = 1.0f;
            a.link = "";
            a.apply = 3;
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
