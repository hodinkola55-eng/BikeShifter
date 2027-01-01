#pragma once

enum class TrafficMode {
    Normal = 0, // 1.0x cars & peds
    Off    = 1, // 0.0x empty roads!
    Dense  = 2  // 2.6x heavy traffic!
};

enum class CopMode {
    Normal  = 0, // vanilla cops
    NoCops  = 1, // Never Wanted (cops ignore you)
    Chase2  = 2, // 2-star patrol chase
    Chase4  = 3  // 4-star heavy SWAT/cop chase
};

struct WorldControlState {
    TrafficMode traffic = TrafficMode::Normal;
    CopMode     cops    = CopMode::Normal;
    float       bannerTimer = 0.0f;
};

extern WorldControlState g_world;

namespace WorldCtrl {
    void Step(float dt);
}
