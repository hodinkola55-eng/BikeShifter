#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cwchar>
#include <algorithm>
#include <string>

// ============================================================================
//  BikeShifter v1.0 for GTA: San Andreas 1.0 US (14,383,616 bytes / 13.7 MB)
//  Realistic, silky-smooth motorcycle gearbox with ZERO jerky redline braking.
//  Shifting: Mouse Wheel Up / Down (plus optional keyboard fallback in .ini)
// ============================================================================

namespace SA {
    // Verified GTA SA 1.0 US addresses
    static constexpr uintptr_t ADDR_FIND_PLAYER_VEHICLE = 0x56E0D0;
    static constexpr uintptr_t ADDR_TIMER_TIMESTEP      = 0xB7CB5C;

    // Verified CPhysical / CVehicle offsets (1.0 US)
    static constexpr size_t OFF_VEC_MOVE_SPEED    = 0x44;   // float[3]
    static constexpr size_t OFF_STEER_ANGLE       = 0x494;  // float
    static constexpr size_t OFF_GAS_PEDAL         = 0x49C;  // float (0..1)
    static constexpr size_t OFF_BRAKE_PEDAL       = 0x4A0;  // float (0..1)
    static constexpr size_t OFF_CURRENT_GEAR      = 0x4B4;  // uint8_t
    static constexpr size_t OFF_VEHICLE_CLASS     = 0x590;  // int32_t
    static constexpr size_t OFF_VEHICLE_SUBCLASS  = 0x594;  // int32_t

    static constexpr int32_t SUBCLASS_BIKE = 9;

    using FindPlayerVehicle_t = void* (__cdecl*)(int, bool);

    inline void* FindPlayerVehicle(int playerId = -1, bool includeRemote = false) {
        return reinterpret_cast<FindPlayerVehicle_t>(ADDR_FIND_PLAYER_VEHICLE)(playerId, includeRemote);
    }

    inline float GetTimeStep() {
        return *reinterpret_cast<float*>(ADDR_TIMER_TIMESTEP);
    }

    inline int32_t GetSubClass(void* veh) {
        return *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(veh) + OFF_VEHICLE_SUBCLASS);
    }

    inline float GetSpeedKmh(void* veh) {
        const float* v = reinterpret_cast<const float*>(reinterpret_cast<uint8_t*>(veh) + OFF_VEC_MOVE_SPEED);
        float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return len * 180.0f; // GTA SA units -> approx km/h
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
    bool autoCreateIni   = true;

    int keyShiftUp       = 'E';       // Fallback / optional keyboard
    int keyShiftDown     = 'Q';
    int keyClutch        = VK_LSHIFT; // Clutch hold
    int keyToggleMode    = 'G';       // Manual <-> Auto
    int keyToggleHud     = VK_F7;     // Show/hide HUD

    float maxSpeedGear[7] = {
        0.0f,   // N (Neutral)
        68.0f,  // 1st
        105.0f, // 2nd
        142.0f, // 3rd
        178.0f, // 4th
        212.0f, // 5th
        245.0f  // 6th
    };

    float redlineRpm       = 11500.0f;
    float idleRpm          = 1350.0f;
    float limiterStartPct  = 0.90f;   // Soft torque taper starts at 90% RPM (smooth!)
    float shiftCutSeconds  = 0.085f;  // Crisp quickshifter cut
    float engineBrakeForce = 0.20f;   // Gentle progressive off-throttle drag (no jerks)

    // HUD offset from bottom-right corner
    int hudOffsetX = 36;
    int hudOffsetY = 44;
    float hudScale = 1.0f;
};

static Config g_cfg;
static std::string g_iniPath;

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
        "; ============================================\n"
        "; BikeShifter v1.0 - GTA SA 1.0 US (13.7 MB)\n"
        "; Smooth realistic motorcycle gearbox\n"
        "; ============================================\n"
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

static void LoadConfig(HMODULE selfMod) {
    char path[MAX_PATH]{};
    GetModuleFileNameA(selfMod, path, MAX_PATH);
    std::string p(path);
    size_t slash = p.find_last_of("\\/");
    std::string dir = (slash != std::string::npos) ? p.substr(0, slash + 1) : "";
    g_iniPath = dir + "BikeShifter.ini";

    DWORD attrs = GetFileAttributesA(g_iniPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        WriteDefaultIni();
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
}

// ============================================================================
//  Gearbox State
// ============================================================================
struct GearboxState {
    bool active       = false;
    bool manualMode   = true;
    int gear          = 1;        // 0 = N, 1..6 = forward gears
    float rpm         = 1350.0f;
    float rpmNorm     = 0.0f;     // 0..1 relative to redline
    float speedKmh    = 0.0f;
    float clutch      = 0.0f;     // 0 = engaged, 1 = fully pulled
    float shiftCut    = 0.0f;     // remaining ignition cut time
    float shiftFlash  = 0.0f;     // visual pulse on shift
    bool shiftLight   = false;
    bool onLimiter    = false;
    bool wheelUpQueued   = false;
    bool wheelDownQueued = false;
    float lastGas     = 0.0f;
    void* lastVeh     = nullptr;
};

static GearboxState g_state;
static volatile bool g_running = true;
static HWND g_gameHwnd = nullptr;
static HWND g_hudHwnd  = nullptr;
static WNDPROC g_origWndProc = nullptr;
static HANDLE g_workerThread = nullptr;
static CRITICAL_SECTION g_lock;

// Smooth cubic falloff: 1.0 at edge0 -> 0.0 at edge1, zero jerks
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

// Subclass GTA SA window to capture Mouse Wheel cleanly without scrolling weapons on a bike
static LRESULT CALLBACK GameWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEWHEEL && g_cfg.useMouseWheel && g_state.active && g_state.manualMode) {
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (delta != 0) {
            int dir = (delta > 0) ? 1 : -1;
            if (g_cfg.invertWheel) dir = -dir;
            RequestShift(dir);
            return 0; // consume wheel event while shifting on bike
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
//  Compact Glass HUD Overlay (Rounded pill: Gear, RPM bar, Shift Light, km/h)
// ============================================================================
static void RenderHudBitmap(HDC memDc, int W, int H) {
    // Clear to transparent black (alpha 0)
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = W;
    bmi.bmiHeader.biHeight      = -H; // top-down
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) return;
    HGDIOBJ oldBmp = SelectObject(memDc, dib);

    auto px = reinterpret_cast<uint32_t*>(bits);
    std::memset(px, 0, static_cast<size_t>(W) * H * 4);

    // Helper: premultiplied ARGB fill for rounded rect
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
                if (dx * dx + dy * dy <= r * r) {
                    px[y * W + x] = color;
                }
            }
        }
    };

    // Background pill (sleek translucent dark glass)
    uint8_t borderR = g_state.shiftLight ? 255 : (g_state.shiftFlash > 0.2f ? 255 : 70);
    uint8_t borderG = g_state.shiftLight ? 70  : (g_state.shiftFlash > 0.2f ? 190 : 85);
    uint8_t borderB = g_state.shiftLight ? 60  : (g_state.shiftFlash > 0.2f ? 60  : 110);

    fillRoundRect(0, 0, W, H, 14, 210, borderR, borderG, borderB);
    fillRoundRect(2, 2, W - 2, H - 2, 12, 215, 16, 18, 24);

    // RPM Bar track
    int barX = 76;
    int barY = H - 28;
    int barW = W - barX - 16;
    int barH = 12;
    fillRoundRect(barX, barY, barX + barW, barY + barH, 4, 220, 38, 42, 54);

    // RPM fill with green -> amber -> red progression
    int filled = static_cast<int>(std::clamp(g_state.rpmNorm, 0.0f, 1.0f) * barW);
    for (int i = 0; i < filled; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(std::max(1, barW));
        uint8_t r, g, b;
        if (t < 0.65f) {
            r = static_cast<uint8_t>(45 + t * 180);
            g = 225;
            b = 115;
        } else if (t < 0.88f) {
            float k = (t - 0.65f) / 0.23f;
            r = 255;
            g = static_cast<uint8_t>(215 - k * 90);
            b = 45;
        } else {
            r = 255;
            g = 52;
            b = 52;
        }
        int pr = (r * 240) / 255;
        int pg = (g * 240) / 255;
        int pb = (b * 240) / 255;
        uint32_t col = (240u << 24) | (uint32_t(pr) << 16) | (uint32_t(pg) << 8) | uint32_t(pb);
        for (int y = barY + 1; y < barY + barH - 1; ++y) {
            px[y * W + barX + i] = col;
        }
    }

    // Clutch thin bar right below RPM bar
    if (g_state.clutch > 0.02f) {
        int cw = static_cast<int>(g_state.clutch * barW);
        fillRoundRect(barX, barY + barH + 3, barX + cw, barY + barH + 7, 2, 235, 90, 185, 255);
    }

    // Shift light dot (top-right)
    if (g_state.shiftLight) {
        fillRoundRect(W - 22, 11, W - 10, 23, 6, 255, 255, 55, 55);
    } else {
        fillRoundRect(W - 22, 11, W - 10, 23, 6, 120, 48, 52, 66);
    }

    // Draw crisp text onto an alpha-aware pass
    SetBkMode(memDc, TRANSPARENT);

    // Gear letter (big bold)
    HFONT fGear = CreateFontW(48, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT fSmall = CreateFontW(18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT fMode = CreateFontW(14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    wchar_t gearStr[4]{};
    if (g_state.gear == 0) wcscpy_s(gearStr, L"N");
    else swprintf_s(gearStr, L"%d", g_state.gear);

    HGDIOBJ oldFont = SelectObject(memDc, fGear);
    SetTextColor(memDc, g_state.shiftLight ? RGB(255, 85, 75) : RGB(245, 248, 255));
    RECT rGear{ 10, 8, 70, H - 8 };
    DrawTextW(memDc, gearStr, -1, &rGear, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Speed km/h
    wchar_t spdStr[32]{};
    swprintf_s(spdStr, L"%.0f KM/H", g_state.speedKmh);
    SelectObject(memDc, fSmall);
    SetTextColor(memDc, RGB(220, 228, 240));
    RECT rSpd{ 76, 12, W - 30, 34 };
    DrawTextW(memDc, spdStr, -1, &rSpd, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Mode + RPM label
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

    // Fix GDI text alpha (GDI clears alpha byte of drawn text pixels to 0)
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

    // Position HUD relative to GTA SA window bottom-right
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
}

// ============================================================================
//  Main Simulation Thread (~100 Hz smooth loop)
// ============================================================================
static DWORD WINAPI WorkerThread(LPVOID param) {
    HMODULE selfMod = reinterpret_cast<HMODULE>(param);
    LoadConfig(selfMod);
    g_state.manualMode = g_cfg.startManual;

    bool prevUpKey     = false;
    bool prevDownKey   = false;
    bool prevModeKey   = false;
    bool prevHudKey    = false;

    DWORD lastTick = GetTickCount();
    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);
    ReleaseDC(nullptr, screenDc);

    int hudTick = 0;

    while (g_running) {
        Sleep(10); // ~100 Hz

        DWORD now = GetTickCount();
        float dt = std::clamp((now - lastTick) / 1000.0f, 0.001f, 0.05f);
        lastTick = now;

        // Attach to GTA SA window once ready
        if (!g_gameHwnd || !IsWindow(g_gameHwnd)) {
            HWND found = FindWindowW(L"Grand theft auto San Andreas", nullptr);
            if (!found) found = FindWindowA("Grand Theft Auto San Andreas", nullptr);
            if (found) {
                g_gameHwnd = found;
                g_origWndProc = reinterpret_cast<WNDPROC>(
                    SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(GameWndProc)));
                EnsureHudWindow(GetModuleHandleW(nullptr));
            }
        }

        // Toggle HUD visibility hotkey
        if (IsKeyJustPressed(g_cfg.keyToggleHud, prevHudKey)) {
            g_cfg.showHud = !g_cfg.showHud;
        }

        // Check if game is foreground and player is on a bike
        HWND fg = GetForegroundWindow();
        bool inFocus = (g_gameHwnd && fg == g_gameHwnd);

        void* veh = SA::FindPlayerVehicle(-1, false);
        bool validVeh = false;
        if (veh && inFocus) {
            int32_t sub = SA::GetSubClass(veh);
            validVeh = g_cfg.bikesOnly ? (sub == SA::SUBCLASS_BIKE) : true;
        }

        if (!validVeh) {
            g_state.active = false;
            g_state.lastVeh = nullptr;
            if (g_hudHwnd) ShowWindow(g_hudHwnd, SW_HIDE);
            continue;
        }

        // Entered a new bike -> reset gracefully to 1st gear
        if (veh != g_state.lastVeh) {
            g_state.lastVeh = veh;
            g_state.gear = 1;
            g_state.rpm = g_cfg.idleRpm;
            g_state.shiftCut = 0.0f;
            g_state.shiftFlash = 0.0f;
        }
        g_state.active = true;

        // Toggle Manual / Auto mode
        if (IsKeyJustPressed(g_cfg.keyToggleMode, prevModeKey)) {
            g_state.manualMode = !g_state.manualMode;
            g_state.shiftFlash = 0.5f;
        }

        // Read speed & raw inputs
        float speedKmh = SA::GetSpeedKmh(veh);
        g_state.speedKmh = speedKmh;

        bool upPressed   = IsKeyJustPressed(g_cfg.keyShiftUp, prevUpKey);
        bool downPressed = IsKeyJustPressed(g_cfg.keyShiftDown, prevDownKey);
        bool clutchHeld  = g_state.manualMode && ((GetAsyncKeyState(g_cfg.keyClutch) & 0x8000) != 0);

        // Pull queued mouse wheel shifts
        bool wheelUp = false, wheelDown = false;
        EnterCriticalSection(&g_lock);
        wheelUp   = g_state.wheelUpQueued;
        wheelDown = g_state.wheelDownQueued;
        g_state.wheelUpQueued   = false;
        g_state.wheelDownQueued = false;
        LeaveCriticalSection(&g_lock);

        // Smooth clutch travel
        float clutchTarget = clutchHeld ? 1.0f : 0.0f;
        float clutchSpeed  = clutchHeld ? 14.0f : 8.5f;
        g_state.clutch += (clutchTarget - g_state.clutch) * std::min(1.0f, dt * clutchSpeed);

        // Handle manual shifting
        if (g_state.manualMode) {
            if ((wheelUp || upPressed) && g_state.gear < 6) {
                g_state.gear++;
                g_state.shiftCut   = g_cfg.shiftCutSeconds;
                g_state.shiftFlash = 1.0f;
            } else if ((wheelDown || downPressed) && g_state.gear > 0) {
                g_state.gear--;
                g_state.shiftCut   = g_cfg.shiftCutSeconds * 0.6f;
                g_state.shiftFlash = 0.85f;
            }
        } else {
            // Auto mode: smooth natural shifts
            if (g_state.gear == 0) g_state.gear = 1;
            if (g_state.rpmNorm > 0.89f && g_state.gear < 6 && g_state.shiftCut <= 0.0f) {
                g_state.gear++;
                g_state.shiftCut   = g_cfg.shiftCutSeconds;
                g_state.shiftFlash = 0.7f;
            } else if (g_state.rpmNorm < 0.36f && g_state.gear > 1 && speedKmh < g_cfg.maxSpeedGear[g_state.gear - 1] * 0.72f) {
                g_state.gear--;
                g_state.shiftCut   = g_cfg.shiftCutSeconds * 0.5f;
            }
        }

        // Sync visual gear index in CVehicle (harmless + helps sound/other mods)
        SA::SetGear(veh, static_cast<uint8_t>(std::clamp(g_state.gear, 1, 6)));

        // Raw player throttle & brake
        float rawGas = SA::GetGas(veh);
        float rawBrake = SA::GetBrake(veh);
        g_state.lastGas = rawGas;

        // Compute target RPM from gear ratio & speed
        float gearMaxKmh = (g_state.gear > 0) ? g_cfg.maxSpeedGear[g_state.gear] : g_cfg.maxSpeedGear[1];
        float wheelRpmNorm = (g_state.gear > 0) ? (speedKmh / gearMaxKmh) : 0.0f;

        float targetRpm = g_cfg.idleRpm + wheelRpmNorm * (g_cfg.redlineRpm - g_cfg.idleRpm);

        // If in neutral or clutch pulled, rev freely on throttle
        if (g_state.gear == 0 || g_state.clutch > 0.55f) {
            float freeRev = g_cfg.idleRpm + rawGas * (g_cfg.redlineRpm - g_cfg.idleRpm);
            targetRpm = freeRev;
        }

        targetRpm = std::clamp(targetRpm, g_cfg.idleRpm * 0.9f, g_cfg.redlineRpm * 1.02f);

        // Smooth RPM needle interpolation (faster rise on free-rev, natural drop on upshift)
        float rpmRate = (g_state.gear == 0 || g_state.clutch > 0.5f) ? 9.5f : 11.0f;
        g_state.rpm += (targetRpm - g_state.rpm) * std::min(1.0f, dt * rpmRate);
        g_state.rpmNorm = std::clamp(
            (g_state.rpm - g_cfg.idleRpm) / (g_cfg.redlineRpm - g_cfg.idleRpm), 0.0f, 1.0f);

        // Shift timers
        if (g_state.shiftCut > 0.0f) g_state.shiftCut = std::max(0.0f, g_state.shiftCut - dt);
        if (g_state.shiftFlash > 0.0f) g_state.shiftFlash = std::max(0.0f, g_state.shiftFlash - dt * 3.8f);

        // Shift light & soft limiter flags
        g_state.shiftLight = (g_state.rpmNorm >= 0.87f);
        g_state.onLimiter  = (g_state.rpmNorm >= 0.985f);

        // ====================================================================
        //  SILKY-SMOOTH TORQUE CONTROL (Zero jerky braking at redline!)
        // ====================================================================
        float gasFactor = 1.0f;

        // 1) Neutral or clutch disengaged -> zero drive torque
        if (g_state.gear == 0) {
            gasFactor = 0.0f;
        } else {
            gasFactor *= (1.0f - g_state.clutch * 0.95f);
        }

        // 2) Crisp ignition cut during gear change
        if (g_state.shiftCut > 0.0f) {
            gasFactor *= 0.10f;
        }

        // 3) Smooth cubic soft rev-limiter: tapers throttle down to 0 gently as
        //    speed/RPM approaches this gear's redline. NEVER touches velocity or
        //    slams brakes — bike simply floats cleanly at top of gear!
        if (g_state.gear > 0) {
            float limitTaper = SmoothStepDesc(wheelRpmNorm, g_cfg.limiterStartPct, 1.015f);
            gasFactor *= limitTaper;

            // Gentle realism: slight launch laziness if starting in 3rd–6th gear
            if (g_state.gear >= 3 && speedKmh < 35.0f) {
                float lugPenalty = 0.42f + 0.58f * std::clamp(speedKmh / 35.0f, 0.0f, 1.0f);
                gasFactor *= lugPenalty;
            }
        }

        // Apply shaped throttle cleanly (never brakes on redline!)
        if (rawGas > 0.01f && rawBrake < 0.05f) {
            SA::SetGas(veh, rawGas * gasFactor);
        }

        // Update crisp overlay HUD at ~50 Hz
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
    if (g_hudHwnd) {
        DestroyWindow(g_hudHwnd);
        g_hudHwnd = nullptr;
    }
    if (g_gameHwnd && g_origWndProc && IsWindow(g_gameHwnd)) {
        SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        InitializeCriticalSection(&g_lock);
        g_running = true;
        g_workerThread = CreateThread(nullptr, 0, WorkerThread, hModule, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running = false;
        if (g_workerThread) {
            WaitForSingleObject(g_workerThread, 500);
            CloseHandle(g_workerThread);
            g_workerThread = nullptr;
        }
        DeleteCriticalSection(&g_lock);
    }
    return TRUE;
}
