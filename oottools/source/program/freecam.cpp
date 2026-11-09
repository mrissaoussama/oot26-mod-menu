#include "freecam.hpp"
#include "game.hpp"
#include "mem.hpp"
#include "pad.hpp"
#include "log.hpp"
#include "spawn.hpp"

namespace oot::freecam {

    namespace {
        constexpr u64 DoUpdateMatrix = 0x7139c0;

        bool s_Active;
        bool s_LinkCtrl;
        double s_Eye[3];
        float s_Fwd[3] = {0, 0, 1};
        float s_Speed = 0.15f;
        char s_Status[64];
        u32 s_Calls, s_Matches;

        u64 GameCamera() {
            u64 p = *reinterpret_cast<const u64*>(mem::MainBase() + game::CameraPtr);
            if (p < 0x1000000) return 0;
            if (!mem::Accessible(p + 0x68, 8, Perm_R)) return 0;
            u64 c = *reinterpret_cast<const u64*>(p + 0x68);
            if (c < 0x1000000 || !mem::Accessible(c, 0x148, Perm_Rw)) return 0;
            return c;
        }

        float Sqrt(float v) { return __builtin_sqrtf(v); }

        void Normalize(float v[3]) {
            float n = Sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (n < 1e-6f) { v[0] = 0; v[1] = 0; v[2] = 1; return; }
            for (int i = 0; i < 3; i++) v[i] /= n;
        }

        /* Small-angle sine/cosine (per-frame turn steps are well under 0.2 rad). */
        void SinCos(float a, float& s, float& c) {
            float a2 = a * a;
            s = a * (1 - a2 / 6 * (1 - a2 / 20));
            c = 1 - a2 / 2 * (1 - a2 / 12);
        }

        void Turn(float yaw, float pitch) {
            float s, c;
            if (yaw != 0) {
                SinCos(yaw, s, c);
                float x = s_Fwd[0] * c + s_Fwd[2] * s, z = -s_Fwd[0] * s + s_Fwd[2] * c;
                s_Fwd[0] = x; s_Fwd[2] = z;
            }
            if (pitch != 0) {
                float h = Sqrt(s_Fwd[0] * s_Fwd[0] + s_Fwd[2] * s_Fwd[2]);
                SinCos(pitch, s, c);
                float nh = h * c - s_Fwd[1] * s, ny = h * s + s_Fwd[1] * c;
                if (nh > 0.05f && h > 1e-5f) {
                    s_Fwd[0] *= nh / h; s_Fwd[2] *= nh / h; s_Fwd[1] = ny;
                }
            }
            Normalize(s_Fwd);
        }

        void SetStatus(const char* s) {
            int i = 0;
            for (; s[i] && i < 63; i++) s_Status[i] = s[i];
            s_Status[i] = 0;
        }

        bool Pressed(u64 now, u64 prev, u64 bit) { return (now & bit) && !(prev & bit); }

        float Axis(s32 v) {
            constexpr s32 Dead = 4000;
            if (v > -Dead && v < Dead) return 0;
            return float(v > 0 ? v - Dead : v + Dead) / float(32767 - Dead);
        }
    }

    HOOK_DEFINE_TRAMPOLINE(UpdateMatrixHook) {
        static void Callback(void* cam, void* dst) {
            s_Calls++;
            if (reinterpret_cast<u64>(cam) == GameCamera()) { s_Matches++; spawn::Service(); }
            if (s_Active && reinterpret_cast<u64>(cam) == GameCamera()) {
                u8* c = static_cast<u8*>(cam);
                double at[3] = {s_Eye[0] + s_Fwd[0], s_Eye[1] + s_Fwd[1], s_Eye[2] + s_Fwd[2]};
                auto d = reinterpret_cast<double*>(c + 0x60);
                for (int i = 0; i < 3; i++) { d[i] = s_Eye[i]; d[3 + i] = at[i]; }
                auto f = reinterpret_cast<float*>(c + 0x38);
                for (int i = 0; i < 3; i++) { f[i] = float(s_Eye[i]); f[3 + i] = float(at[i]); }
            }
            Orig(cam, dst);
        }
    };

    void InstallHooks() {
        UpdateMatrixHook::InstallAtOffset(DoUpdateMatrix);
    }

    void SetActive(bool on) {
        if (on == s_Active) return;
        if (on) {
            u64 c = GameCamera();
            if (!c) { SetStatus("camera not found"); return; }
            auto d = reinterpret_cast<const double*>(c + 0x60);
            for (int i = 0; i < 3; i++) { s_Eye[i] = d[i]; s_Fwd[i] = float(d[3 + i] - d[i]); }
            Normalize(s_Fwd);
            s_LinkCtrl = false;
            SetStatus("freecam: LS move RS look ZL/ZR down/up R fast L slow A put Link here X to Link Y Link control B exit");
        } else {
            SetStatus("freecam off");
        }
        s_Active = on;
        Line l; l << "[oottools] freecam " << (on ? "on" : "off");
    }

    bool Active() { return s_Active; }
    bool LinkControl() { return s_LinkCtrl; }
    const char* Status() { return s_Status; }
    void SetSpeed(float s) { s_Speed = s < 0.01f ? 0.01f : s > 5.0f ? 5.0f : s; }
    float Speed() { return s_Speed; }

    bool Eye(float out[3]) {
        if (!s_Active) return false;
        for (int i = 0; i < 3; i++) out[i] = float(s_Eye[i]);
        return true;
    }

    bool OnFrame(u64 b, u64 prev, s32 lx, s32 ly, s32 rx, s32 ry) {
        if (!s_Active) return false;
        if (Pressed(b, prev, pad::B) && !s_LinkCtrl) { SetActive(false); return true; }
        if (Pressed(b, prev, pad::Y) && !(b & (pad::ZL | pad::ZR))) {
            s_LinkCtrl = !s_LinkCtrl;
            SetStatus(s_LinkCtrl ? "freecam: Link control (ZL+ZR+Y back to camera)" : "freecam: camera control");
            return !s_LinkCtrl;
        }
        if (s_LinkCtrl) {
            if ((b & (pad::ZL | pad::ZR | pad::Y)) == (pad::ZL | pad::ZR | pad::Y) && (prev & pad::Y) == 0) {
                s_LinkCtrl = false;
                SetStatus("freecam: camera control");
                return true;
            }
            return false;
        }
        float speed = s_Speed * ((b & pad::R) ? 4.0f : 1.0f) * ((b & pad::L) ? 0.25f : 1.0f);
        Turn(-Axis(rx) * 0.05f, Axis(ry) * 0.04f);
        float right[3] = {-s_Fwd[2], 0, s_Fwd[0]};
        Normalize(right);
        float fwd = Axis(ly), side = Axis(lx), up = ((b & pad::ZR) ? 1.0f : 0.0f) - ((b & pad::ZL) ? 1.0f : 0.0f);
        for (int i = 0; i < 3; i++) s_Eye[i] += double((s_Fwd[i] * fwd + right[i] * side) * speed);
        s_Eye[1] += double(up * speed);
        if (Pressed(b, prev, pad::A)) {
            float p[3] = {float(s_Eye[0]), float(s_Eye[1]), float(s_Eye[2])};
            SetStatus(game::Teleport(p) ? "Link moved to the camera" : "physics records not found yet, try again");
        }
        if (Pressed(b, prev, pad::X)) {
            auto li = game::ReadLink();
            if (li.valid) {
                s_Eye[0] = li.pos[0] - s_Fwd[0] * 4; s_Eye[1] = li.pos[1] + 1.5 - s_Fwd[1] * 4; s_Eye[2] = li.pos[2] - s_Fwd[2] * 4;
            }
        }
        return true;
    }

    void Move(const float d[3], float yaw, float pitch) {
        for (int i = 0; i < 3; i++) s_Eye[i] += d[i];
        Turn(yaw, pitch);
    }

    Debug GetDebug() {
        Debug d{};
        d.active = s_Active;
        d.linkControl = s_LinkCtrl;
        d.calls = s_Calls;
        d.matches = s_Matches;
        for (int i = 0; i < 3; i++) { d.eye[i] = float(s_Eye[i]); d.fwd[i] = s_Fwd[i]; }
        d.camera = GameCamera();
        return d;
    }

    bool ReadView(View* v) {
        u64 c = GameCamera();
        if (!c) return false;
        auto f = reinterpret_cast<const float*>(c + 8);
        for (int i = 0; i < 12; i++) v->m[i] = f[i];
        v->fovy = *reinterpret_cast<const float*>(c + 0x130);
        v->aspect = *reinterpret_cast<const float*>(c + 0x140);
        if (!(v->fovy > 0.1f && v->fovy < 3.0f)) return false;
        if (!(v->aspect > 0.5f && v->aspect < 4.0f)) v->aspect = 16.0f / 9.0f;
        return true;
    }

}
