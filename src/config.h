#pragma once
#include <windows.h>

struct Config {
    // [Controls]
    bool useMouseButtons = true;
    bool invertButtons   = false;
    bool useMouseWheel   = false;
    bool invertWheel     = false;
    bool requireClutch   = true;

    int keyShiftUp       = 'E';
    int keyShiftDown     = 'Q';
    int keyClutch        = VK_LSHIFT;
    int keyStarter       = 'R';
    int keyToggleMode    = 'G';
    int keyToggleHud     = VK_F7;
    int keyTrafficMode   = VK_F8;
    int keyCopMode       = VK_F9;

    // [Gearbox]
    bool bikesOnly       = true;
    bool startManual     = true;
    bool autoProfiles    = true;
    float maxSpeedGear[7] = { 0.0f, 28.0f, 50.0f, 74.0f, 98.0f, 120.0f, 142.0f };
    float accelScale       = 0.40f;
    float idleRpm          = 1350.0f;
    float redlineRpm       = 11000.0f;
    float limiterStartPct  = 0.87f;
    float shiftCutSeconds  = 0.080f;
    float engineBrakeRate  = 0.160f;

    // [Realism]
    bool enableWheeliePop  = true;
    bool enableStall       = true;
    bool enableRevMatch    = true;
    bool enableEngineTemp  = true;

    // [Audio]
    bool enableSounds      = true;
    bool enableBackfire    = true;

    // [HUD]
    bool showHud           = true;
    int hudOffsetX         = 32;
    int hudOffsetY         = 96;
    float hudScale         = 1.0f;
};

extern Config g_cfg;
extern char g_dirPath[MAX_PATH];
extern char g_iniPath[MAX_PATH];

void InitConfigPaths(HMODULE selfMod);
void LoadConfig();
float ClampF(float v, float lo, float hi);
