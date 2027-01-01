#include "gearbox.h"
#include "config.h"
#include "sa_memory.h"
#include "sound.h"

GearboxState g_state;

namespace {
    static CRITICAL_SECTION g_shiftLock;
    static DWORD g_lastInputTick = 0;

    static bool IsKeyJust(int vk, bool& prev) {
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool just = down && !prev;
        prev = down;
        return just;
    }

    static void LoadBikeProfile(void* veh) {
        if (g_cfg.autoProfiles) {
            g_state.profile = GetBikeProfileByModel(SA::GetModelId(veh));
        } else {
            g_state.profile.name = "CUSTOM";
            for (int i = 0; i < 7; ++i) g_state.profile.maxKmh[i] = g_cfg.maxSpeedGear[i];
            g_state.profile.idleRpm         = g_cfg.idleRpm;
            g_state.profile.redlineRpm      = g_cfg.redlineRpm;
            g_state.profile.accelScale      = g_cfg.accelScale;
            g_state.profile.wheelieStrength = 0.050f;
        }
    }
}

namespace Gearbox {
    void InitLock()    { InitializeCriticalSection(&g_shiftLock); }
    void DestroyLock() { DeleteCriticalSection(&g_shiftLock); }

    void QueueShift(int delta) {
        DWORD now = GetTickCount();
        EnterCriticalSection(&g_shiftLock);
        if (now - g_lastInputTick >= 100) {
            g_state.pendingShift = delta;
            g_lastInputTick = now;
        }
        LeaveCriticalSection(&g_shiftLock);
    }

    void Step(float dt) {
        static bool prevUpKey = false, prevDownKey = false, prevModeKey = false;
        static bool prevHudKey = false, prevStarterKey = false;
        static bool prevClutchHeld = false, prevWHeld = false;
        static DWORD lastPopTick = 0, lastWheelieTick = 0;

        DWORD now = GetTickCount();

        if (IsKeyJust(g_cfg.keyToggleHud, prevHudKey)) g_cfg.showHud = !g_cfg.showHud;

        void* veh = SA::FindPlayerVehicle();
        bool validVeh = false;
        if (veh) validVeh = g_cfg.bikesOnly ? (SA::GetSubClass(veh) == SA::SUBCLASS_BIKE) : true;

        if (!validVeh) {
            if (g_state.active) {
                g_state.savedVeh  = g_state.lastVeh;
                g_state.savedGear = g_state.gear;
            }
            g_state.active = false;
            g_state.lastVeh = nullptr;
            g_state.prevHorizRaw = 0.0f;
            return;
        }

        if (veh != g_state.lastVeh) {
            g_state.lastVeh = veh;
            LoadBikeProfile(veh);
            if (veh == g_state.savedVeh) {
                g_state.gear = g_state.savedGear;
            } else {
                g_state.gear = g_state.manualMode ? 0 : 1;
                g_state.savedVeh = veh;
                g_state.savedGear = g_state.gear;
                g_state.stalled = false;
                g_state.engineTemp = 72.0f;
            }
            g_state.rpm = g_state.profile.idleRpm;
            g_state.shiftCut = 0.0f;
            g_state.shiftFlash = 0.0f;
            g_state.needClutchFlash = 0.0f;
            g_state.backfireFlash = 0.0f;
            g_state.prevHorizRaw = SA::GetHorizSpeedRaw(veh);
        }
        g_state.active = true;

        if (IsKeyJust(g_cfg.keyToggleMode, prevModeKey)) {
            g_state.manualMode = !g_state.manualMode;
            g_state.shiftFlash = 0.6f;
            g_state.stalled = false;
            if (!g_state.manualMode && g_state.gear == 0) g_state.gear = 1;
            SoundFX::PlayShiftClick();
        }

        bool wHeld = (GetAsyncKeyState('W') & 0x8000) != 0 || (GetAsyncKeyState(VK_UP) & 0x8000) != 0;
        bool clutchHeld = g_state.manualMode && ((GetAsyncKeyState(g_cfg.keyClutch) & 0x8000) != 0);

        // Starter button (R) to restart stalled engine
        if (IsKeyJust(g_cfg.keyStarter, prevStarterKey) && g_state.stalled) {
            g_state.stalled = false;
            g_state.rpm = g_state.profile.idleRpm * 1.4f;
            g_state.shiftFlash = 0.8f;
            SoundFX::PlayStarter();
        }

        // Read queued mouse shift strictly once
        int shiftReq = 0;
        EnterCriticalSection(&g_shiftLock);
        shiftReq = g_state.pendingShift;
        g_state.pendingShift = 0;
        LeaveCriticalSection(&g_shiftLock);

        if (shiftReq == 0) {
            if (IsKeyJust(g_cfg.keyShiftUp, prevUpKey)) shiftReq = 1;
            else if (IsKeyJust(g_cfg.keyShiftDown, prevDownKey)) shiftReq = -1;
        }

        // Clutch release events: Wheelie Clutch-Kick OR Stall!
        if (prevClutchHeld && !clutchHeld && g_state.manualMode && !g_state.stalled) {
            if (g_cfg.enableWheeliePop && g_state.gear >= 1 && g_state.gear <= 2 &&
                g_state.rpmNorm > 0.62f && (now - lastWheelieTick > 550)) {
                // Real pitch wheelie pop!
                float strength = g_state.profile.wheelieStrength * (g_state.gear == 1 ? 1.0f : 0.72f) * g_state.rpmNorm;
                SA::AddBikePitchImpulse(veh, strength);
                g_state.wheelieTimer = 0.14f;
                lastWheelieTick = now;
            } else if (g_cfg.enableStall && g_state.gear >= 1 && g_state.speedKmh < 7.0f && !wHeld) {
                // Dumped clutch at standstill without gas -> STALL!
                g_state.stalled = true;
                SoundFX::PlayStallThud();
            }
        }
        prevClutchHeld = clutchHeld;

        float clutchTarget = clutchHeld ? 1.0f : 0.0f;
        g_state.clutch += (clutchTarget - g_state.clutch) * ClampF(dt * (clutchHeld ? 18.0f : 11.0f), 0.0f, 1.0f);

        // Shifting logic
        if (g_state.manualMode) {
            if (shiftReq != 0) {
                if (g_cfg.requireClutch && !clutchHeld) {
                    g_state.needClutchFlash = 0.85f;
                } else if (shiftReq > 0 && g_state.gear < 6) {
                    g_state.gear++;
                    g_state.savedGear = g_state.gear;
                    g_state.shiftCut = g_cfg.shiftCutSeconds;
                    g_state.shiftFlash = 1.0f;
                    SoundFX::PlayShiftClick();
                } else if (shiftReq < 0 && g_state.gear > 0) {
                    g_state.gear--;
                    g_state.savedGear = g_state.gear;
                    g_state.shiftCut = g_cfg.shiftCutSeconds * 0.5f;
                    g_state.shiftFlash = 0.85f;
                    SoundFX::PlayShiftClick();

                    // Rev-Match check: harsh downshift without blipping W causes nose-dive!
                    if (g_cfg.enableRevMatch && !wHeld && g_state.gear >= 1) {
                        float newMax = g_state.profile.maxKmh[g_state.gear];
                        if (g_state.speedKmh > newMax * 0.92f) {
                            SA::AddBikePitchImpulse(veh, -0.022f);
                        }
                    }
                }
            }
        } else {
            if (g_state.gear == 0) g_state.gear = 1;
            if (g_state.rpmNorm > 0.89f && g_state.gear < 6 && g_state.shiftCut <= 0.0f) {
                g_state.gear++;
                g_state.shiftCut = g_cfg.shiftCutSeconds;
                SoundFX::PlayShiftClick();
            } else if (g_state.rpmNorm < 0.36f && g_state.gear > 1 &&
                       g_state.speedKmh < g_state.profile.maxKmh[g_state.gear - 1] * 0.72f) {
                g_state.gear--;
                SoundFX::PlayShiftClick();
            }
        }

        // CRITICAL: Never write 6 into CVehicle::m_nCurrentGear (max 5 in GTA SA!)
        SA::SetEngineGearSafe(veh, g_state.gear);

        // Stall if trying to launch from standstill in 4th-6th gear
        if (g_cfg.enableStall && g_state.manualMode && !g_state.stalled &&
            g_state.gear >= 4 && !clutchHeld && g_state.speedKmh < 10.0f && wHeld) {
            g_state.stalled = true;
            SoundFX::PlayStallThud();
        }

        // ====================================================================
        //  VELOCITY-DELTA PHYSICS (Dead-still N/Stall, Smooth Limiter, Temp)
        // ====================================================================
        float curRaw   = SA::GetHorizSpeedRaw(veh);
        float prevRaw  = g_state.prevHorizRaw;
        float deltaRaw = curRaw - prevRaw;

        bool driveCut = g_state.stalled || (g_state.gear == 0) || (g_state.clutch > 0.55f) || (g_state.shiftCut > 0.0f);

        if (driveCut) {
            if (prevRaw < 0.020f) {
                curRaw = 0.0f;
                SA::SetHorizSpeedRaw(veh, 0.0f);
            } else if (deltaRaw > 0.0f) {
                curRaw = prevRaw;
                SA::SetHorizSpeedRaw(veh, curRaw);
            }
        } else if (g_state.gear >= 1) {
            float gearMaxKmh = g_state.profile.maxKmh[g_state.gear];
            float gearMaxRaw = gearMaxKmh / SA::SPEED_SCALE;
            float ratio = curRaw / gearMaxRaw;

            // Overheat penalty above 112C
            float tempPenalty = (g_cfg.enableEngineTemp && g_state.engineTemp > 112.0f) ? 0.68f : 1.0f;

            if (deltaRaw > 0.0f) {
                static const float gearTorque[7] = { 0.0f, 0.90f, 0.80f, 0.68f, 0.56f, 0.45f, 0.36f };
                float scaledDelta = deltaRaw * g_state.profile.accelScale * gearTorque[g_state.gear] * tempPenalty;
                if (ratio >= 1.0f) {
                    curRaw = prevRaw;
                    SA::SetHorizSpeedRaw(veh, curRaw);
                } else if (ratio > g_cfg.limiterStartPct) {
                    float t = (ratio - g_cfg.limiterStartPct) / (1.0f - g_cfg.limiterStartPct);
                    float allow = 1.0f - t * t * (3.0f - 2.0f * t);
                    curRaw = prevRaw + scaledDelta * allow;
                    SA::SetHorizSpeedRaw(veh, curRaw);
                } else {
                    curRaw = prevRaw + scaledDelta;
                    SA::SetHorizSpeedRaw(veh, curRaw);
                }
            }

            if (g_state.wheelieTimer > 0.0f && curRaw < gearMaxRaw * 0.90f) {
                curRaw += dt * (0.015f * g_state.rpmNorm);
                if (curRaw > gearMaxRaw) curRaw = gearMaxRaw;
                SA::SetHorizSpeedRaw(veh, curRaw);
            }

            if (curRaw > gearMaxRaw * 1.03f) {
                float eb = g_cfg.engineBrakeRate * (g_cfg.enableRevMatch && !wHeld ? 5.2f : 4.0f);
                curRaw -= (curRaw - gearMaxRaw) * dt * eb;
                SA::SetHorizSpeedRaw(veh, curRaw);
            }
        }

        g_state.prevHorizRaw = curRaw;
        g_state.speedKmh     = curRaw * SA::SPEED_SCALE;

        // RPM calculation
        float idle = g_state.profile.idleRpm;
        float red  = g_state.profile.redlineRpm;
        float gearMaxKmh = (g_state.gear > 0) ? g_state.profile.maxKmh[g_state.gear] : g_state.profile.maxKmh[1];
        float wheelRpmNorm = (g_state.gear > 0) ? (g_state.speedKmh / gearMaxKmh) : 0.0f;
        float targetRpm = idle + wheelRpmNorm * (red - idle);

        if (g_state.stalled) {
            targetRpm = 0.0f;
        } else if (g_state.gear == 0 || g_state.clutch > 0.55f) {
            targetRpm = wHeld ? (red * 0.96f) : idle;
        }
        targetRpm = ClampF(targetRpm, 0.0f, red * 1.02f);
        g_state.rpm += (targetRpm - g_state.rpm) * ClampF(dt * 11.5f, 0.0f, 1.0f);
        g_state.rpmNorm = g_state.stalled ? 0.0f : ClampF((g_state.rpm - idle) / (red - idle), 0.0f, 1.0f);

        // Exhaust Pops & Bangs on sudden off-throttle at high RPM!
        if (!g_state.stalled && prevWHeld && !wHeld && g_state.rpmNorm > 0.72f && (now - lastPopTick > 420)) {
            SoundFX::PlayBackfirePop();
            g_state.backfireFlash = 0.9f;
            lastPopTick = now;
        }
        prevWHeld = wHeld;

        // Engine temperature simulation (60..125 C)
        if (g_cfg.enableEngineTemp) {
            float heat = (g_state.rpmNorm > 0.85f) ? (9.5f * dt) : ((g_state.rpmNorm > 0.55f) ? (1.8f * dt) : 0.0f);
            float cool = (1.5f + g_state.speedKmh * 0.055f) * dt;
            if (g_state.stalled) { heat = 0.0f; cool = 4.0f * dt; }
            g_state.engineTemp = ClampF(g_state.engineTemp + heat - cool, 62.0f, 124.0f);
        } else {
            g_state.engineTemp = 78.0f;
        }

        // Timers
        g_state.shiftCut        = (g_state.shiftCut > dt) ? (g_state.shiftCut - dt) : 0.0f;
        g_state.shiftFlash      = (g_state.shiftFlash > dt * 3.8f) ? (g_state.shiftFlash - dt * 3.8f) : 0.0f;
        g_state.needClutchFlash = (g_state.needClutchFlash > dt * 3.2f) ? (g_state.needClutchFlash - dt * 3.2f) : 0.0f;
        g_state.backfireFlash   = (g_state.backfireFlash > dt * 5.0f) ? (g_state.backfireFlash - dt * 5.0f) : 0.0f;
        g_state.wheelieTimer    = (g_state.wheelieTimer > dt) ? (g_state.wheelieTimer - dt) : 0.0f;
        g_state.shiftLight      = (!g_state.stalled && g_state.rpmNorm >= 0.87f);
    }
}
