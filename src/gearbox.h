#pragma once
#include "profiles.h"

struct GearboxState {
    bool active           = false;
    bool manualMode       = true;
    bool stalled          = false;
    int  gear             = 0;        // 0=N, 1..6
    float rpm             = 1350.0f;
    float rpmNorm         = 0.0f;
    float speedKmh        = 0.0f;
    float prevHorizRaw    = 0.0f;
    float clutch          = 0.0f;
    float engineTemp      = 72.0f;    // Celsius (60..125)
    float shiftCut        = 0.0f;
    float shiftFlash      = 0.0f;
    float needClutchFlash = 0.0f;
    float backfireFlash   = 0.0f;
    float wheelieTimer    = 0.0f;
    bool shiftLight       = false;
    int pendingShift      = 0;

    void* lastVeh         = nullptr;
    void* savedVeh        = nullptr;
    int   savedGear       = 0;
    BikeProfile profile   = { "ENDURO", { 0.0f, 28.0f, 50.0f, 74.0f, 98.0f, 120.0f, 142.0f }, 1350.0f, 11000.0f, 0.40f, 0.055f };
};

extern GearboxState g_state;

namespace Gearbox {
    void InitLock();
    void DestroyLock();
    void QueueShift(int delta);
    void Step(float dt);
}
