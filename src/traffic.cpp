#include "traffic.h"
#include "config.h"
#include "sa_memory.h"
#include "sound.h"

WorldControlState g_world;

namespace {
    static bool IsKeyJust(int vk, bool& prev) {
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool just = down && !prev;
        prev = down;
        return just;
    }

    static void ApplyTraffic() {
        switch (g_world.traffic) {
            case TrafficMode::Normal: SA::SetTrafficMultipliers(1.0f, 1.0f); break;
            case TrafficMode::Off:    SA::SetTrafficMultipliers(0.0f, 0.0f); break;
            case TrafficMode::Dense:  SA::SetTrafficMultipliers(2.6f, 2.0f); break;
        }
    }

    static void ApplyCops() {
        switch (g_world.cops) {
            case CopMode::Normal:
                SA::SetNeverWantedCheat(false);
                break;
            case CopMode::NoCops:
                SA::SetNeverWantedCheat(true);
                SA::SetWantedStars(0);
                break;
            case CopMode::Chase2:
                SA::SetNeverWantedCheat(false);
                SA::SetWantedStars(2);
                break;
            case CopMode::Chase4:
                SA::SetNeverWantedCheat(false);
                SA::SetWantedStars(4);
                break;
        }
    }
}

namespace WorldCtrl {
    void Step(float dt) {
        static bool prevTrafficKey = false;
        static bool prevCopKey = false;
        static DWORD lastReapply = 0;

        if (IsKeyJust(g_cfg.keyTrafficMode, prevTrafficKey)) {
            int next = (static_cast<int>(g_world.traffic) + 1) % 3;
            g_world.traffic = static_cast<TrafficMode>(next);
            ApplyTraffic();
            g_world.bannerTimer = 2.8f;
            SoundFX::PlayShiftClick();
        }

        if (IsKeyJust(g_cfg.keyCopMode, prevCopKey)) {
            int next = (static_cast<int>(g_world.cops) + 1) % 4;
            g_world.cops = static_cast<CopMode>(next);
            ApplyCops();
            g_world.bannerTimer = 2.8f;
            SoundFX::PlayShiftClick();
        }

        // Keep density & never-wanted sticky if game scripts try to reset them
        DWORD now = GetTickCount();
        if (now - lastReapply >= 500) {
            lastReapply = now;
            if (g_world.traffic != TrafficMode::Normal) ApplyTraffic();
            if (g_world.cops == CopMode::NoCops) SA::SetNeverWantedCheat(true);
        }

        if (g_world.bannerTimer > 0.0f) {
            g_world.bannerTimer = (g_world.bannerTimer > dt) ? (g_world.bannerTimer - dt) : 0.0f;
        }
    }
}
