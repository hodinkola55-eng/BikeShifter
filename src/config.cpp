#include "config.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

Config g_cfg;
char g_dirPath[MAX_PATH] = {0};
char g_iniPath[MAX_PATH] = {0};

float ClampF(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

void InitConfigPaths(HMODULE selfMod) {
    char path[MAX_PATH] = {0};
    DWORD len = GetModuleFileNameA(selfMod, path, MAX_PATH - 1);
    if (len == 0) return;
    char* lastSlash = nullptr;
    for (DWORD i = 0; i < len; ++i) {
        if (path[i] == '\\' || path[i] == '/') lastSlash = &path[i];
    }
    if (lastSlash) {
        size_t dirLen = static_cast<size_t>((lastSlash - path) + 1);
        if (dirLen >= MAX_PATH) dirLen = MAX_PATH - 1;
        memcpy(g_dirPath, path, dirLen);
        g_dirPath[dirLen] = '\0';
    }
    wsprintfA(g_iniPath, "%sBikeShifter.ini", g_dirPath);
}

static int GetIniInt(const char* sec, const char* key, int def) {
    return GetPrivateProfileIntA(sec, key, def, g_iniPath);
}

static float GetIniFloat(const char* sec, const char* key, float def) {
    char buf[64] = {0}, defBuf[64] = {0};
    _snprintf_s(defBuf, sizeof(defBuf), _TRUNCATE, "%.3f", def);
    GetPrivateProfileStringA(sec, key, defBuf, buf, sizeof(buf), g_iniPath);
    return static_cast<float>(atof(buf));
}

static void WriteDefaultIni() {
    const char* content =
        "; ============================================\r\n"
        "; BikeShifter v4.0 Modular — GTA SA 1.0 US\r\n"
        "; ============================================\r\n"
        "[Controls]\r\n"
        "; ЛКМ = вверх (+1), ПКМ = вниз (-1)\r\n"
        "UseMouseButtons=1\r\n"
        "InvertMouseButtons=0\r\n"
        "UseMouseWheel=0\r\n"
        "InvertWheel=0\r\n"
        "; 1 = переключение ТОЛЬКО с зажатым сцеплением (Left Shift)\r\n"
        "RequireClutch=1\r\n"
        "; Виртуальные коды клавиш: E=69 Q=81 LShift=160 R=82 G=71 F7=118 F8=119 F9=120\r\n"
        "KeyShiftUp=69\r\n"
        "KeyShiftDown=81\r\n"
        "KeyClutch=160\r\n"
        "KeyStarter=82\r\n"
        "KeyToggleMode=71\r\n"
        "KeyToggleHud=118\r\n"
        "KeyTrafficMode=119\r\n"
        "KeyCopMode=120\r\n"
        "\r\n"
        "[Gearbox]\r\n"
        "BikesOnly=1\r\n"
        "StartManual=1\r\n"
        "; 1 = автопрофили под каждый байк (Sanchez/NRG/Freeway/Faggio)\r\n"
        "; 0 = использовать ручные цифры Gear1..6MaxKmh ниже\r\n"
        "AutoProfiles=1\r\n"
        "Gear1MaxKmh=28.0\r\n"
        "Gear2MaxKmh=50.0\r\n"
        "Gear3MaxKmh=74.0\r\n"
        "Gear4MaxKmh=98.0\r\n"
        "Gear5MaxKmh=120.0\r\n"
        "Gear6MaxKmh=142.0\r\n"
        "AccelScale=0.40\r\n"
        "IdleRpm=1350.0\r\n"
        "RedlineRpm=11000.0\r\n"
        "LimiterStartPct=0.87\r\n"
        "ShiftCutSeconds=0.080\r\n"
        "EngineBrakeRate=0.160\r\n"
        "\r\n"
        "[Realism]\r\n"
        "; Подрыв на вилли при броске сцепления на 1-2 передаче\r\n"
        "EnableWheeliePop=1\r\n"
        "; Можно заглохнуть (заводить на R)\r\n"
        "EnableStall=1\r\n"
        "; Клевок при понижении без перегазовки\r\n"
        "EnableRevMatch=1\r\n"
        "; Нагрев двигателя при долгой отсечке\r\n"
        "EnableEngineTemp=1\r\n"
        "\r\n"
        "[Audio]\r\n"
        "; Щелчки КПП, прострелы выхлопа и стартер\r\n"
        "EnableSounds=1\r\n"
        "EnableBackfire=1\r\n"
        "\r\n"
        "[HUD]\r\n"
        "ShowHud=1\r\n"
        "OffsetX=32\r\n"
        "OffsetY=96\r\n"
        "Scale=1.0\r\n";

    HANDLE h = CreateFileA(g_iniPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(h, content, static_cast<DWORD>(strlen(content)), &w, nullptr);
        CloseHandle(h);
    }
}

void LoadConfig() {
    if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES) {
        WriteDefaultIni();
        return;
    }

    g_cfg.useMouseButtons = GetIniInt("Controls", "UseMouseButtons", 1) != 0;
    g_cfg.invertButtons   = GetIniInt("Controls", "InvertMouseButtons", 0) != 0;
    g_cfg.useMouseWheel   = GetIniInt("Controls", "UseMouseWheel", 0) != 0;
    g_cfg.invertWheel     = GetIniInt("Controls", "InvertWheel", 0) != 0;
    g_cfg.requireClutch   = GetIniInt("Controls", "RequireClutch", 1) != 0;
    g_cfg.keyShiftUp      = GetIniInt("Controls", "KeyShiftUp", 'E');
    g_cfg.keyShiftDown    = GetIniInt("Controls", "KeyShiftDown", 'Q');
    g_cfg.keyClutch       = GetIniInt("Controls", "KeyClutch", VK_LSHIFT);
    g_cfg.keyStarter      = GetIniInt("Controls", "KeyStarter", 'R');
    g_cfg.keyToggleMode   = GetIniInt("Controls", "KeyToggleMode", 'G');
    g_cfg.keyToggleHud    = GetIniInt("Controls", "KeyToggleHud", VK_F7);
    g_cfg.keyTrafficMode  = GetIniInt("Controls", "KeyTrafficMode", VK_F8);
    g_cfg.keyCopMode      = GetIniInt("Controls", "KeyCopMode", VK_F9);

    g_cfg.bikesOnly       = GetIniInt("Gearbox", "BikesOnly", 1) != 0;
    g_cfg.startManual     = GetIniInt("Gearbox", "StartManual", 1) != 0;
    g_cfg.autoProfiles    = GetIniInt("Gearbox", "AutoProfiles", 1) != 0;
    g_cfg.maxSpeedGear[1] = ClampF(GetIniFloat("Gearbox", "Gear1MaxKmh", 28.0f), 15.0f, 300.0f);
    g_cfg.maxSpeedGear[2] = ClampF(GetIniFloat("Gearbox", "Gear2MaxKmh", 50.0f), 25.0f, 350.0f);
    g_cfg.maxSpeedGear[3] = ClampF(GetIniFloat("Gearbox", "Gear3MaxKmh", 74.0f), 40.0f, 400.0f);
    g_cfg.maxSpeedGear[4] = ClampF(GetIniFloat("Gearbox", "Gear4MaxKmh", 98.0f), 55.0f, 450.0f);
    g_cfg.maxSpeedGear[5] = ClampF(GetIniFloat("Gearbox", "Gear5MaxKmh", 120.0f), 70.0f, 500.0f);
    g_cfg.maxSpeedGear[6] = ClampF(GetIniFloat("Gearbox", "Gear6MaxKmh", 142.0f), 85.0f, 550.0f);
    g_cfg.accelScale      = ClampF(GetIniFloat("Gearbox", "AccelScale", 0.40f), 0.10f, 1.50f);
    g_cfg.idleRpm         = ClampF(GetIniFloat("Gearbox", "IdleRpm", 1350.0f), 600.0f, 3000.0f);
    g_cfg.redlineRpm      = ClampF(GetIniFloat("Gearbox", "RedlineRpm", 11000.0f), 5000.0f, 18000.0f);
    g_cfg.limiterStartPct = ClampF(GetIniFloat("Gearbox", "LimiterStartPct", 0.87f), 0.70f, 0.99f);
    g_cfg.shiftCutSeconds = ClampF(GetIniFloat("Gearbox", "ShiftCutSeconds", 0.080f), 0.0f, 0.35f);
    g_cfg.engineBrakeRate = ClampF(GetIniFloat("Gearbox", "EngineBrakeRate", 0.160f), 0.0f, 0.60f);

    g_cfg.enableWheeliePop = GetIniInt("Realism", "EnableWheeliePop", 1) != 0;
    g_cfg.enableStall      = GetIniInt("Realism", "EnableStall", 1) != 0;
    g_cfg.enableRevMatch   = GetIniInt("Realism", "EnableRevMatch", 1) != 0;
    g_cfg.enableEngineTemp = GetIniInt("Realism", "EnableEngineTemp", 1) != 0;

    g_cfg.enableSounds     = GetIniInt("Audio", "EnableSounds", 1) != 0;
    g_cfg.enableBackfire   = GetIniInt("Audio", "EnableBackfire", 1) != 0;

    g_cfg.showHud          = GetIniInt("HUD", "ShowHud", 1) != 0;
    g_cfg.hudOffsetX       = GetIniInt("HUD", "OffsetX", 32);
    g_cfg.hudOffsetY       = GetIniInt("HUD", "OffsetY", 96);
    g_cfg.hudScale         = ClampF(GetIniFloat("HUD", "Scale", 1.0f), 0.6f, 2.0f);
}
