#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif

#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cwchar>
#include <cstdarg>
#include <algorithm>
#include <string>

// ============================================================================
//  BikeShifter v1.1 for GTA: San Andreas 1.0 US (14,383,616 bytes / 13.7 MB)
//  Windows 7+ compatible, full diagnostic BikeShifter.log
//  Shifting: Mouse Wheel Up/Down (or E/Q), Clutch: Left Shift, Mode: G
// ============================================================================

static std::string g_dirPath;
static std::string g_iniPath;
static std::string g_logPath;
static CRITICAL_SECTION g_logLock;
static bool g_logLockInit = false;

static void LogMsg(const char* fmt, ...) {
    if (g_logPath.empty()) return;
    if (g_logLockInit) EnterCriticalSection(&g_logLock);
    FILE* f = std::fopen(g_logPath.c_str(), "a");
    if (f) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::fprintf(f, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(f, fmt, ap);
        va_end(ap);
        std::fputc('\n', f);
        std::fclose(f);
    }
    if (g_logLockInit) LeaveCriticalSection(&g_logLock);
}

static void InitPaths(HMODULE selfMod) {
    char path[MAX_PATH]{};
    GetModuleFileNameA(selfMod, path, MAX_PATH);
    std::string p(path);
    size_t slash = p.find_last_of("\\/");
    g_dirPath = (slash != std::string::npos) ? p.substr(0, slash + 1) : "";
    g_iniPath = g_dirPath + "BikeShifter.ini";
    g_logPath = g_dirPath + "BikeShifter.log";
}

namespace SA {
    // Verified GTA SA 1.0 US addresses
    static constexpr uintptr_t ADDR_FIND_PLAYER_VEHICLE = 0x56E0D0;

    // Verified CPhysical / CVehicle offsets (1.0 US)
    static constexpr size_t OFF_VEC_MOVE_SPEED    = 0x44;   // float[3]
    static constexpr size_t OFF_GAS_PEDAL         = 0x49C;  // float (0..1)
    static constexpr size_t OFF_BRAKE_PEDAL       = 0x4A0;  // float (0..1)
    static constexpr size_t OFF_CURRENT_GEAR      = 0x4B4;  // uint8_t
    static constexpr size_t OFF_VEHICLE_CLASS     = 0x590;  // int32_t
    static constexpr size_t OFF_VEHICLE_SUBCLASS  = 0x594;  // int32_t

    static constexpr int32_t SUBCLASS_BIKE = 9;
    static constexpr int32_t SUBCLASS_BMX  = 10;
    static constexpr int32_t SUBCLASS_QUAD = 1;

    using FindPlayerVehicle_t = void* (__cdecl*)(int, bool);

    inline void* FindPlayerVehicle(int playerId = -1, bool includeRemote = false) {
        __try {
            return reinterpret_cast<FindPlayerVehicle_t>(ADDR_FIND_PLAYER_VEHICLE)(playerId, includeRemote);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }

    inline int32_t GetSubClass(void* veh) {
        return *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(veh) + OFF_VEHICLE_SUBCLASS);
    }

    inline float GetSpeedKmh(void* veh) {
        const float* v = reinterpret_cast<const float*>(reinterpret_cast<uint8_t*>(veh) + OFF_VEC_MOVE_SPEED);
        float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return len * 180.0f;
    }

    inline float GetGas(void* veh) {
        return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(veh) + OFF_GAS_PEDAL);
    }

    inline void SetGas(void* veh, float val) {
        *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(veh) + OFF_GAS_PEDAL) = std::clamp(val, 0.0f, 1.0f);
    }

    inline float GetBrake(void* veh) {
        return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(veh) + OFF_BRAKE_PEDAL);
    }

    inline void SetGear(void* veh, uint8_t g) {
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(veh) + OFF_CURRENT_GEAR) = g;
    }
}

// ============================================================================
//  Config (BikeShifter.ini)
// ============================================================================
struct Config {
    bool useMouseWheel   = true;
    bool invertWheel     = false;
    bool bikesOnly       = true;
    bool startManual     = true;
    bool showHud         = true;

    int keyShiftUp       = 'E';
    int keyShiftDown     = 'Q';
    int keyClutch        = VK_LSHIFT;
    int keyToggleMode    = 'G';
    int keyToggleHud     = VK_F7;

    float maxSpeedGear[7] = {
        0.0f,   // N
        68.0f,  // 1
        105.0f, // 2
        142.0f, // 3
        178.0f, // 4
        212.0f, // 5
        245.0f  // 6
    };

    float redlineRpm       = 11500.0f;
    float idleRpm          = 1350.0f;
    float limiterStartPct  = 0.90f;
    float shiftCutSeconds  = 0.085f;
    float engineBrakeForce = 0.20f;

    int hudOffsetX = 36;
    int hudOffsetY = 44;
    float hudScale = 1.0f;
};

static Config g_cfg;

static int GetIniInt(const char* sec, const char* key, int def) {
    return GetPrivateProfileIntA(sec, key, def, g_iniPath.c_str());
}

static float GetIniFloat(const char* sec, const char* key, float def) {
    char buf[64]{};
    char defBuf[64]{};
    std::snprintf(defBuf, sizeof(defBuf), "%.3f", def);
    GetPrivateProfileStringA(sec, key, defBuf, buf, sizeof(buf), g_iniPath.c_str());
    return static_cast<float>(std::atof(buf));
}

static void WriteDefaultIni() {
    const char* content =
        "; BikeShifter v1.1 - GTA SA 1.0 US (13.7 MB)\n"
        "[Controls]\n"
        "UseMouseWheel=1\n"
        "InvertWheel=0\n"
        "KeyShiftUp=69\n"
        "KeyShiftDown=81\n"
        "KeyClutch=160\n"
        "KeyToggleMode=71\n"
        "KeyToggleHud=118\n"
        "\n"
        "[Gearbox]\n"
        "BikesOnly=1\n"
        "StartManual=1\n"
        "Gear1MaxKmh=68.0\n"
        "Gear2MaxKmh=105.0\n"
        "Gear3MaxKmh=142.0\n"
        "Gear4MaxKmh=178.0\n"
        "Gear5MaxKmh=212.0\n"
        "Gear6MaxKmh=245.0\n"
        "IdleRpm=1350.0\n"
        "RedlineRpm=11500.0\n"
        "LimiterStartPct=0.90\n"
        "ShiftCutSeconds=0.085\n"
        "EngineBrakeForce=0.20\n"
        "\n"
        "[HUD]\n"
        "ShowHud=1\n"
        "OffsetX=36\n"
        "OffsetY=44\n"
        "Scale=1.0\n";
    FILE* f = std::fopen(g_iniPath.c_str(), "w");
    if (f) {
        std::fputs(content, f);
        std::fclose(f);
    }
}

static void LoadConfig() {
    DWORD attrs = GetFileAttributesA(g_iniPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        WriteDefaultIni();
        LogMsg("Created default BikeShifter.ini");
        return;
    }

    g_cfg.useMouseWheel    = GetIniInt("Controls", "UseMouseWheel", 1) != 0;
    g_cfg.invertWheel      = GetIniInt("Controls", "InvertWheel", 0) != 0;
    g_cfg.keyShiftUp       = GetIniInt("Controls", "KeyShiftUp", 'E');
    g_cfg.keyShiftDown     = GetIniInt("Controls", "KeyShiftDown", 'Q');
    g_cfg.keyClutch        = GetIniInt("Controls", "KeyClutch", VK_LSHIFT);
    g_cfg.keyToggleMode    = GetIniInt("Controls", "KeyToggleMode", 'G');
    g_cfg.keyToggleHud     = GetIniInt("Controls", "KeyToggleHud", VK_F7);

    g_cfg.bikesOnly        = GetIniInt("Gearbox", "BikesOnly", 1) != 0;
    g_cfg.startManual      = GetIniInt("Gearbox", "StartManual", 1) != 0;
    g_cfg.maxSpeedGear[1]  = std::max(25.0f, GetIniFloat("Gearbox", "Gear1MaxKmh", 68.0f));
    g_cfg.maxSpeedGear[2]  = std::max(45.0f, GetIniFloat("Gearbox", "Gear2MaxKmh", 105.0f));
    g_cfg.maxSpeedGear[3]  = std::max(70.0f, GetIniFloat("Gearbox", "Gear3MaxKmh", 142.0f));
    g_cfg.maxSpeedGear[4]  = std::max(95.0f, GetIniFloat("Gearbox", "Gear4MaxKmh", 178.0f));
    g_cfg.maxSpeedGear[5]  = std::max(120.0f, GetIniFloat("Gearbox", "Gear5MaxKmh", 212.0f));
    g_cfg.maxSpeedGear[6]  = std::max(145.0f, GetIniFloat("Gearbox", "Gear6MaxKmh", 245.0f));
    g_cfg.idleRpm          = std::clamp(GetIniFloat("Gearbox", "IdleRpm", 1350.0f), 600.0f, 3000.0f);
    g_cfg.redlineRpm       = std::clamp(GetIniFloat("Gearbox", "RedlineRpm", 11500.0f), 5000.0f, 18000.0f);
    g_cfg.limiterStartPct  = std::clamp(GetIniFloat("Gearbox", "LimiterStartPct", 0.90f), 0.75f, 0.99f);
    g_cfg.shiftCutSeconds  = std::clamp(GetIniFloat("Gearbox", "ShiftCutSeconds", 0.085f), 0.0f, 0.35f);
    g_cfg.engineBrakeForce = std::clamp(GetIniFloat("Gearbox", "EngineBrakeForce", 0.20f), 0.0f, 0.6f);

    g_cfg.showHud          = GetIniInt("HUD", "ShowHud", 1) != 0;
    g_cfg.hudOffsetX       = GetIniInt("HUD", "OffsetX", 36);
    g_cfg.hudOffsetY       = GetIniInt("HUD", "OffsetY", 44);
    g_cfg.hudScale         = std::clamp(GetIniFloat("HUD", "Scale", 1.0f), 0.6f, 2.0f);

    LogMsg("Config loaded: Wheel=%d BikesOnly=%d Manual=%d Hud=%d",
           g_cfg.useMouseWheel ? 1 : 0,
           g_cfg.bikesOnly ? 1 : 0,
           g_cfg.startManual ? 1 : 0,
           g_cfg.showHud ? 1 : 0);
}

// ============================================================================
//  Gearbox State
// ============================================================================
struct GearboxState {
    bool active          = false;
    bool manualMode      = true;
    int gear             = 1;
    float rpm            = 1350.0f;
    float rpmNorm        = 0.0f;
    float speedKmh       = 0.0f;
    float clutch         = 0.0f;
    float shiftCut       = 0.0f;
    float shiftFlash     = 0.0f;
    bool shiftLight      = false;
    bool wheelUpQueued   = false;
    bool wheelDownQueued = false;
    void* lastVeh        = nullptr;
};

static GearboxState g_state;
static volatile bool g_running = true;
static HWND g_gameHwnd = nullptr;
static HWND g_hudHwnd  = nullptr;
static WNDPROC g_origWndProc = nullptr;
static HANDLE g_workerThread = nullptr;
static CRITICAL_SECTION g_lock;

static float SmoothStepDesc(float x, float edge0, float edge1) {
    if (x <= edge0) return 1.0f;
    if (x >= edge1) return 0.0f;
    float t = (x - edge0) / (edge1 - edge0);
    return 1.0f - (t * t * (3.0f - 2.0f * t));
}

static void RequestShift(int delta) {
    EnterCriticalSection(&g_lock);
    if (delta > 0) g_state.wheelUpQueued = true;
    if (delta < 0) g_state.wheelDownQueued = true;
    LeaveCriticalSection(&g_lock);
}

// Find largest visible window belonging to our own process (100% reliable)
struct FindWndCtx {
    DWORD pid;
    HWND best;
    LONG bestArea;
};

static BOOL CALLBACK EnumOwnWindows(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindWndCtx*>(lp);
    if (hwnd == g_hudHwnd) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    RECT r{};
    if (!GetClientRect(hwnd, &r)) return TRUE;
    LONG w = r.right - r.left;
    LONG h = r.bottom - r.top;
    if (w >= 320 && h >= 240) {
        LONG area = w * h;
        if (area > ctx->bestArea) {
            ctx->bestArea = area;
            ctx->best = hwnd;
        }
    }
    return TRUE;
}

static HWND FindGameWindow() {
    FindWndCtx ctx{ GetCurrentProcessId(), nullptr, 0 };
    EnumWindows(EnumOwnWindows, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

static LRESULT CALLBACK GameWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEWHEEL && g_cfg.useMouseWheel && g_state.active && g_state.manualMode) {
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (delta != 0) {
            int dir = (delta > 0) ? 1 : -1;
            if (g_cfg.invertWheel) dir = -dir;
            RequestShift(dir);
            return 0;
        }
    }
    return CallWindowProcW(g_origWndProc, hwnd, msg, wp, lp);
}

static bool IsKeyJustPressed(int vk, bool& prevState) {
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool just = down && !prevState;
    prevState = down;
    return just;
}

// ============================================================================
//  Compact Glass HUD Overlay
// ============================================================================
static void RenderHudBitmap(HDC memDc, int W, int H) {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = W;
    bmi.bmiHeader.biHeight      = -H;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) return;
    HGDIOBJ oldBmp = SelectObject(memDc, dib);

    auto px = reinterpret_cast<uint32_t*>(bits);
    std::memset(px, 0, static_cast<size_t>(W) * H * 4);

    auto fillRoundRect = [&](int x0, int y0, int x1, int y1, int r, uint8_t A, uint8_t R, uint8_t G, uint8_t B) {
        int pr = (R * A) / 255;
        int pg = (G * A) / 255;
        int pb = (B * A) / 255;
        uint32_t color = (uint32_t(A) << 24) | (uint32_t(pr) << 16) | (uint32_t(pg) << 8) | uint32_t(pb);
        for (int y = std::max(0, y0); y < std::min(H, y1); ++y) {
            for (int x = std::max(0, x0); x < std::min(W, x1); ++x) {
                int cx = (x < x0 + r) ? (x0 + r) : (x >= x1 - r ? x1 - r - 1 : x);
                int cy = (y < y0 + r) ? (y0 + r) : (y >= y1 - r ? y1 - r - 1 : y);
                int dx = x - cx, dy = y - cy;
                if (dx * dx + dy * dy <= r * r) px[y * W + x] = color;
            }
        }
    };

    uint8_t borderR = g_state.shiftLight ? 255 : (g_state.shiftFlash > 0.2f ? 255 : 70);
    uint8_t borderG = g_state.shiftLight ? 70  : (g_state.shiftFlash > 0.2f ? 190 : 85);
    uint8_t borderB = g_state.shiftLight ? 60  : (g_state.shiftFlash > 0.2f ? 60  : 110);

    fillRoundRect(0, 0, W, H, 14, 210, borderR, borderG, borderB);
    fillRoundRect(2, 2, W - 2, H - 2, 12, 220, 16, 18, 24);

    int barX = 76;
    int barY = H - 28;
    int barW = W - barX - 16;
    int barH = 12;
    fillRoundRect(barX, barY, barX + barW, barY + barH, 4, 220, 38, 42, 54);

    int filled = static_cast<int>(std::clamp(g_state.rpmNorm, 0.0f, 1.0f) * barW);
    for (int i = 0; i < filled; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(std::max(1, barW));
        uint8_t r, g, b;
        if (t < 0.65f) {
            r = static_cast<uint8_t>(45 + t * 180);
            g = 225; b = 115;
        } else if (t < 0.88f) {
            float k = (t - 0.65f) / 0.23f;
            r = 255; g = static_cast<uint8_t>(215 - k * 90); b = 45;
        } else {
            r = 255; g = 52; b = 52;
        }
        int pr = (r * 240) / 255, pg = (g * 240) / 255, pb = (b * 240) / 255;
        uint32_t col = (240u << 24) | (uint32_t(pr) << 16) | (uint32_t(pg) << 8) | uint32_t(pb);
        for (int y = barY + 1; y < barY + barH - 1; ++y) px[y * W + barX + i] = col;
    }

    if (g_state.clutch > 0.02f) {
        int cw = static_cast<int>(g_state.clutch * barW);
        fillRoundRect(barX, barY + barH + 3, barX + cw, barY + barH + 7, 2, 235, 90, 185, 255);
    }

    if (g_state.shiftLight) fillRoundRect(W - 22, 11, W - 10, 23, 6, 255, 255, 55, 55);
    else fillRoundRect(W - 22, 11, W - 10, 23, 6, 120, 48, 52, 66);

    SetBkMode(memDc, TRANSPARENT);
    HFONT fGear  = CreateFontW(48, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT fSmall = CreateFontW(18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT fMode  = CreateFontW(14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    wchar_t gearStr[4]{};
    if (g_state.gear == 0) wcscpy_s(gearStr, L"N");
    else swprintf_s(gearStr, L"%d", g_state.gear);

    HGDIOBJ oldFont = SelectObject(memDc, fGear);
    SetTextColor(memDc, g_state.shiftLight ? RGB(255, 85, 75) : RGB(245, 248, 255));
    RECT rGear{ 10, 8, 70, H - 8 };
    DrawTextW(memDc, gearStr, -1, &rGear, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    wchar_t spdStr[32]{};
    swprintf_s(spdStr, L"%.0f KM/H", g_state.speedKmh);
    SelectObject(memDc, fSmall);
    SetTextColor(memDc, RGB(220, 228, 240));
    RECT rSpd{ 76, 12, W - 30, 34 };
    DrawTextW(memDc, spdStr, -1, &rSpd, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    wchar_t modeStr[32]{};
    swprintf_s(modeStr, L"%s  %d RPM", g_state.manualMode ? L"MANUAL" : L"AUTO", static_cast<int>(g_state.rpm));
    SelectObject(memDc, fMode);
    SetTextColor(memDc, g_state.manualMode ? RGB(115, 210, 255) : RGB(150, 235, 165));
    RECT rMode{ 76, 31, W - 16, 48 };
    DrawTextW(memDc, modeStr, -1, &rMode, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(memDc, oldFont);
    DeleteObject(fGear);
    DeleteObject(fSmall);
    DeleteObject(fMode);

    for (int i = 0; i < W * H; ++i) {
        uint32_t c = px[i];
        uint8_t a = static_cast<uint8_t>((c >> 24) & 0xFF);
        uint8_t r = static_cast<uint8_t>((c >> 16) & 0xFF);
        uint8_t g = static_cast<uint8_t>((c >> 8) & 0xFF);
        uint8_t b = static_cast<uint8_t>(c & 0xFF);
        if (a == 0 && (r | g | b) != 0) {
            px[i] = (255u << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
        }
    }

    if (g_gameHwnd && IsWindow(g_gameHwnd)) {
        RECT gr{};
        GetClientRect(g_gameHwnd, &gr);
        POINT br{ gr.right, gr.bottom };
        ClientToScreen(g_gameHwnd, &br);

        POINT dstPos{ br.x - W - g_cfg.hudOffsetX, br.y - H - g_cfg.hudOffsetY };
        POINT srcPos{ 0, 0 };
        SIZE wndSize{ W, H };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(g_hudHwnd, nullptr, &dstPos, &wndSize, memDc, &srcPos, 0, &bf, ULW_ALPHA);
    }

    SelectObject(memDc, oldBmp);
    DeleteObject(dib);
}

static LRESULT CALLBACK HudWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void EnsureHudWindow(HINSTANCE hInst) {
    if (g_hudHwnd) return;
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = HudWndProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = L"BikeShifterHudWnd";
    RegisterClassExW(&wc);

    int W = static_cast<int>(250 * g_cfg.hudScale);
    int H = static_cast<int>(82 * g_cfg.hudScale);
    g_hudHwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP,
        0, 0, W, H, nullptr, nullptr, hInst, nullptr);
    LogMsg("HUD window created: %p (%dx%d)", g_hudHwnd, W, H);
}

// ============================================================================
//  Worker Thread
// ============================================================================
static DWORD WINAPI WorkerThread(LPVOID) {
    LogMsg("WorkerThread started (PID=%lu)", GetCurrentProcessId());
    LoadConfig();
    g_state.manualMode = g_cfg.startManual;

    bool prevUpKey   = false;
    bool prevDownKey = false;
    bool prevModeKey = false;
    bool prevHudKey  = false;

    DWORD lastTick = GetTickCount();
    DWORD lastDiagLog = GetTickCount();
    DWORD lastWndSearch = 0;

    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);
    ReleaseDC(nullptr, screenDc);

    int hudTick = 0;

    while (g_running) {
        Sleep(10);

        DWORD now = GetTickCount();
        float dt = std::clamp((now - lastTick) / 1000.0f, 0.001f, 0.05f);
        lastTick = now;

        // Reliably locate game window by PID
        if ((!g_gameHwnd || !IsWindow(g_gameHwnd)) && (now - lastWndSearch > 1000)) {
            lastWndSearch = now;
            HWND found = FindGameWindow();
            if (found) {
                g_gameHwnd = found;
                char title[128]{};
                GetWindowTextA(found, title, sizeof(title));
                g_origWndProc = reinterpret_cast<WNDPROC>(
                    SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(GameWndProc)));
                LogMsg("Attached to game HWND=%p title=\"%s\" origWndProc=%p", g_gameHwnd, title, g_origWndProc);
                EnsureHudWindow(GetModuleHandleW(nullptr));
            }
        }

        if (IsKeyJustPressed(g_cfg.keyToggleHud, prevHudKey)) {
            g_cfg.showHud = !g_cfg.showHud;
            LogMsg("HUD toggled: %d", g_cfg.showHud ? 1 : 0);
        }

        void* veh = SA::FindPlayerVehicle(-1, false);
        bool validVeh = false;
        int32_t sub = -1;
        if (veh) {
            sub = SA::GetSubClass(veh);
            validVeh = g_cfg.bikesOnly ? (sub == SA::SUBCLASS_BIKE) : true;
        }

        if (!validVeh) {
            if (g_state.active) LogMsg("Left bike");
            g_state.active = false;
            g_state.lastVeh = nullptr;
            if (g_hudHwnd) ShowWindow(g_hudHwnd, SW_HIDE);
            continue;
        }

        if (veh != g_state.lastVeh) {
            g_state.lastVeh = veh;
            g_state.gear = 1;
            g_state.rpm = g_cfg.idleRpm;
            g_state.shiftCut = 0.0f;
            g_state.shiftFlash = 0.0f;
            LogMsg("Entered vehicle %p (subClass=%d) -> gear=1", veh, sub);
        }
        g_state.active = true;

        if (IsKeyJustPressed(g_cfg.keyToggleMode, prevModeKey)) {
            g_state.manualMode = !g_state.manualMode;
            g_state.shiftFlash = 0.5f;
            LogMsg("Mode switched -> %s", g_state.manualMode ? "MANUAL" : "AUTO");
        }

        float speedKmh = SA::GetSpeedKmh(veh);
        g_state.speedKmh = speedKmh;

        bool upPressed   = IsKeyJustPressed(g_cfg.keyShiftUp, prevUpKey);
        bool downPressed = IsKeyJustPressed(g_cfg.keyShiftDown, prevDownKey);
        bool clutchHeld  = g_state.manualMode && ((GetAsyncKeyState(g_cfg.keyClutch) & 0x8000) != 0);

        bool wheelUp = false, wheelDown = false;
        EnterCriticalSection(&g_lock);
        wheelUp   = g_state.wheelUpQueued;
        wheelDown = g_state.wheelDownQueued;
        g_state.wheelUpQueued   = false;
        g_state.wheelDownQueued = false;
        LeaveCriticalSection(&g_lock);

        float clutchTarget = clutchHeld ? 1.0f : 0.0f;
        float clutchSpeed  = clutchHeld ? 14.0f : 8.5f;
        g_state.clutch += (clutchTarget - g_state.clutch) * std::min(1.0f, dt * clutchSpeed);

        if (g_state.manualMode) {
            if ((wheelUp || upPressed) && g_state.gear < 6) {
                g_state.gear++;
                g_state.shiftCut = g_cfg.shiftCutSeconds;
                g_state.shiftFlash = 1.0f;
                LogMsg("SHIFT UP -> gear %d (%.1f km/h, via %s)", g_state.gear, speedKmh, wheelUp ? "WHEEL" : "KEY");
            } else if ((wheelDown || downPressed) && g_state.gear > 0) {
                g_state.gear--;
                g_state.shiftCut = g_cfg.shiftCutSeconds * 0.6f;
                g_state.shiftFlash = 0.85f;
                LogMsg("SHIFT DOWN -> gear %d (%.1f km/h, via %s)", g_state.gear, speedKmh, wheelDown ? "WHEEL" : "KEY");
            }
        } else {
            if (g_state.gear == 0) g_state.gear = 1;
            if (g_state.rpmNorm > 0.89f && g_state.gear < 6 && g_state.shiftCut <= 0.0f) {
                g_state.gear++;
                g_state.shiftCut = g_cfg.shiftCutSeconds;
                g_state.shiftFlash = 0.7f;
            } else if (g_state.rpmNorm < 0.36f && g_state.gear > 1 && speedKmh < g_cfg.maxSpeedGear[g_state.gear - 1] * 0.72f) {
                g_state.gear--;
                g_state.shiftCut = g_cfg.shiftCutSeconds * 0.5f;
            }
        }

        SA::SetGear(veh, static_cast<uint8_t>(std::clamp(g_state.gear, 1, 6)));

        float rawGas = SA::GetGas(veh);
        float rawBrake = SA::GetBrake(veh);

        float gearMaxKmh = (g_state.gear > 0) ? g_cfg.maxSpeedGear[g_state.gear] : g_cfg.maxSpeedGear[1];
        float wheelRpmNorm = (g_state.gear > 0) ? (speedKmh / gearMaxKmh) : 0.0f;
        float targetRpm = g_cfg.idleRpm + wheelRpmNorm * (g_cfg.redlineRpm - g_cfg.idleRpm);

        if (g_state.gear == 0 || g_state.clutch > 0.55f) {
            targetRpm = g_cfg.idleRpm + rawGas * (g_cfg.redlineRpm - g_cfg.idleRpm);
        }

        targetRpm = std::clamp(targetRpm, g_cfg.idleRpm * 0.9f, g_cfg.redlineRpm * 1.02f);
        float rpmRate = (g_state.gear == 0 || g_state.clutch > 0.5f) ? 9.5f : 11.0f;
        g_state.rpm += (targetRpm - g_state.rpm) * std::min(1.0f, dt * rpmRate);
        g_state.rpmNorm = std::clamp((g_state.rpm - g_cfg.idleRpm) / (g_cfg.redlineRpm - g_cfg.idleRpm), 0.0f, 1.0f);

        if (g_state.shiftCut > 0.0f) g_state.shiftCut = std::max(0.0f, g_state.shiftCut - dt);
        if (g_state.shiftFlash > 0.0f) g_state.shiftFlash = std::max(0.0f, g_state.shiftFlash - dt * 3.8f);
        g_state.shiftLight = (g_state.rpmNorm >= 0.87f);

        // Smooth cubic soft rev-limiter (NEVER touches velocity or brakes!)
        float gasFactor = 1.0f;
        if (g_state.gear == 0) {
            gasFactor = 0.0f;
        } else {
            gasFactor *= (1.0f - g_state.clutch * 0.95f);
        }
        if (g_state.shiftCut > 0.0f) gasFactor *= 0.10f;
        if (g_state.gear > 0) {
            gasFactor *= SmoothStepDesc(wheelRpmNorm, g_cfg.limiterStartPct, 1.015f);
            if (g_state.gear >= 3 && speedKmh < 35.0f) {
                gasFactor *= (0.42f + 0.58f * std::clamp(speedKmh / 35.0f, 0.0f, 1.0f));
            }
        }

        if (rawGas > 0.01f && rawBrake < 0.05f) {
            SA::SetGas(veh, rawGas * gasFactor);
        }

        if (now - lastDiagLog >= 3000) {
            lastDiagLog = now;
            LogMsg("STATUS: gear=%d speed=%.1f km/h rpm=%.0f gas=%.2f->%.2f",
                   g_state.gear, speedKmh, g_state.rpm, rawGas, rawGas * gasFactor);
        }

        if (g_cfg.showHud && g_hudHwnd && (++hudTick >= 2)) {
            hudTick = 0;
            ShowWindow(g_hudHwnd, SW_SHOWNOACTIVATE);
            int W = static_cast<int>(250 * g_cfg.hudScale);
            int H = static_cast<int>(82 * g_cfg.hudScale);
            RenderHudBitmap(memDc, W, H);
        } else if (!g_cfg.showHud && g_hudHwnd) {
            ShowWindow(g_hudHwnd, SW_HIDE);
        }
    }

    if (memDc) DeleteDC(memDc);
    if (g_hudHwnd) { DestroyWindow(g_hudHwnd); g_hudHwnd = nullptr; }
    if (g_gameHwnd && g_origWndProc && IsWindow(g_gameHwnd)) {
        SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
    }
    LogMsg("WorkerThread stopped");
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        InitializeCriticalSection(&g_lock);
        InitializeCriticalSection(&g_logLock);
        g_logLockInit = true;
        InitPaths(hModule);
        // Reset log file on each game launch
        FILE* f = std::fopen(g_logPath.c_str(), "w");
        if (f) std::fclose(f);
        LogMsg("=== BikeShifter v1.1 loaded! ===");
        g_running = true;
        g_workerThread = CreateThread(nullptr, 0, WorkerThread, hModule, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running = false;
        if (g_workerThread) {
            WaitForSingleObject(g_workerThread, 500);
            CloseHandle(g_workerThread);
            g_workerThread = nullptr;
        }
        g_logLockInit = false;
        DeleteCriticalSection(&g_logLock);
        DeleteCriticalSection(&g_lock);
    }
    return TRUE;
}
