#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif

#include <windows.h>
#include <d3d9.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdarg>

// ============================================================================
//  BikeShifter v2.1 — GTA: San Andreas 1.0 US (14,383,616 bytes / 13.7 MB)
//  Native DirectX 9 EndScene HUD (100% visible in Fullscreen on Windows 7 SP1!)
//  Zero external SDKs, zero D3DX dependency, zero jerky redline braking.
//  Shifting: Mouse Wheel Up/Down (or E/Q), Clutch: Left Shift, Mode: G
// ============================================================================

static char g_dirPath[MAX_PATH] = {0};
static char g_iniPath[MAX_PATH] = {0};
static char g_logPath[MAX_PATH] = {0};
static CRITICAL_SECTION g_lock;
static volatile bool g_running = false;
static HANDLE g_workerThread = nullptr;

static void InitPaths(HMODULE selfMod) {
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
    wsprintfA(g_logPath, "%sBikeShifter.log", g_dirPath);
}

static void LogRaw(const char* text, DWORD bytes, bool truncate) {
    if (g_logPath[0] == '\0') return;
    HANDLE h = CreateFileA(
        g_logPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        truncate ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        if (!truncate) SetFilePointer(h, 0, nullptr, FILE_END);
        DWORD written = 0;
        WriteFile(h, text, bytes, &written, nullptr);
        CloseHandle(h);
    }
}

static void LogMsg(const char* fmt, ...) {
    if (g_logPath[0] == '\0') return;
    char body[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(body, sizeof(body), _TRUNCATE, fmt, ap);
    va_end(ap);

    SYSTEMTIME st{};
    GetLocalTime(&st);
    char line[600];
    int m = _snprintf_s(line, sizeof(line), _TRUNCATE,
                        "[%02u:%02u:%02u.%03u] %s\r\n",
                        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, body);
    if (m > 0) LogRaw(line, static_cast<DWORD>(m), false);
}

namespace SA {
    // Verified GTA SA 1.0 US addresses
    static constexpr uintptr_t ADDR_FIND_PLAYER_VEHICLE = 0x56E0D0;
    static constexpr uintptr_t ADDR_D3D9_DEVICE         = 0xC97C28;

    // Verified CPhysical / CVehicle offsets (1.0 US)
    static constexpr size_t OFF_VEC_MOVE_SPEED    = 0x44;
    static constexpr size_t OFF_GAS_PEDAL         = 0x49C;
    static constexpr size_t OFF_BRAKE_PEDAL       = 0x4A0;
    static constexpr size_t OFF_CURRENT_GEAR      = 0x4B4;
    static constexpr size_t OFF_VEHICLE_SUBCLASS  = 0x594;
    static constexpr int32_t SUBCLASS_BIKE        = 9;

    using FindPlayerVehicle_t = void* (__cdecl*)(int, bool);

    inline bool IsInGtaProcess() {
        return GetModuleHandleA("gta_sa.exe") != nullptr;
    }

    inline bool IsReadable(uintptr_t addr, size_t size) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
        uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        return (addr + size) <= end;
    }

    inline IDirect3DDevice9* GetD3DDevice() {
        if (!IsInGtaProcess() || !IsReadable(ADDR_D3D9_DEVICE, sizeof(void*))) return nullptr;
        return *reinterpret_cast<IDirect3DDevice9**>(ADDR_D3D9_DEVICE);
    }

    inline void* FindPlayerVehicle(int playerId = -1, bool includeRemote = false) {
        if (!IsInGtaProcess() || !IsReadable(ADDR_FIND_PLAYER_VEHICLE, 16)) return nullptr;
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
        return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) * 180.0f;
    }

    inline float GetGas(void* veh) {
        return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(veh) + OFF_GAS_PEDAL);
    }

    inline void SetGas(void* veh, float val) {
        if (val < 0.0f) val = 0.0f;
        if (val > 1.0f) val = 1.0f;
        *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(veh) + OFF_GAS_PEDAL) = val;
    }

    inline float GetBrake(void* veh) {
        return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(veh) + OFF_BRAKE_PEDAL);
    }

    inline void SetGear(void* veh, uint8_t g) {
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(veh) + OFF_CURRENT_GEAR) = g;
    }
}

// ============================================================================
//  Config
// ============================================================================
struct Config {
    bool useMouseButtons = true;
    bool invertButtons   = false;
    bool useMouseWheel   = false;
    bool invertWheel     = false;
    bool bikesOnly       = true;
    bool startManual     = true;
    bool showHud         = true;

    int keyShiftUp       = 'E';
    int keyShiftDown     = 'Q';
    int keyClutch        = VK_LSHIFT;
    int keyToggleMode    = 'G';
    int keyToggleHud     = VK_F7;

    float maxSpeedGear[7] = { 0.0f, 68.0f, 105.0f, 142.0f, 178.0f, 212.0f, 245.0f };
    float redlineRpm       = 11500.0f;
    float idleRpm          = 1350.0f;
    float limiterStartPct  = 0.90f;
    float shiftCutSeconds  = 0.085f;

    int hudOffsetX = 32;
    int hudOffsetY = 36;
    float hudScale = 1.0f;
};

static Config g_cfg;

static float ClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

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
        "; BikeShifter v2.1 - GTA SA 1.0 US (Native D3D9 HUD)\r\n"
        "[Controls]\r\n"
        "UseMouseButtons=1\r\n"
        "InvertMouseButtons=0\r\n"
        "UseMouseWheel=0\r\n"
        "InvertWheel=0\r\n"
        "KeyShiftUp=69\r\n"
        "KeyShiftDown=81\r\n"
        "KeyClutch=160\r\n"
        "KeyToggleMode=71\r\n"
        "KeyToggleHud=118\r\n"
        "\r\n"
        "[Gearbox]\r\n"
        "BikesOnly=1\r\n"
        "StartManual=1\r\n"
        "Gear1MaxKmh=68.0\r\n"
        "Gear2MaxKmh=105.0\r\n"
        "Gear3MaxKmh=142.0\r\n"
        "Gear4MaxKmh=178.0\r\n"
        "Gear5MaxKmh=212.0\r\n"
        "Gear6MaxKmh=245.0\r\n"
        "IdleRpm=1350.0\r\n"
        "RedlineRpm=11500.0\r\n"
        "LimiterStartPct=0.90\r\n"
        "ShiftCutSeconds=0.085\r\n"
        "\r\n"
        "[HUD]\r\n"
        "ShowHud=1\r\n"
        "OffsetX=32\r\n"
        "OffsetY=36\r\n"
        "Scale=1.0\r\n";
    HANDLE h = CreateFileA(g_iniPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(h, content, static_cast<DWORD>(strlen(content)), &w, nullptr);
        CloseHandle(h);
    }
}

static void LoadConfig() {
    if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES) {
        WriteDefaultIni();
        LogMsg("Created default BikeShifter.ini");
        return;
    }
    g_cfg.useMouseButtons = GetIniInt("Controls", "UseMouseButtons", 1) != 0;
    g_cfg.invertButtons   = GetIniInt("Controls", "InvertMouseButtons", 0) != 0;
    g_cfg.useMouseWheel   = GetIniInt("Controls", "UseMouseWheel", 0) != 0;
    g_cfg.invertWheel     = GetIniInt("Controls", "InvertWheel", 0) != 0;
    g_cfg.keyShiftUp      = GetIniInt("Controls", "KeyShiftUp", 'E');
    g_cfg.keyShiftDown    = GetIniInt("Controls", "KeyShiftDown", 'Q');
    g_cfg.keyClutch       = GetIniInt("Controls", "KeyClutch", VK_LSHIFT);
    g_cfg.keyToggleMode   = GetIniInt("Controls", "KeyToggleMode", 'G');
    g_cfg.keyToggleHud    = GetIniInt("Controls", "KeyToggleHud", VK_F7);

    g_cfg.bikesOnly       = GetIniInt("Gearbox", "BikesOnly", 1) != 0;
    g_cfg.startManual     = GetIniInt("Gearbox", "StartManual", 1) != 0;
    g_cfg.maxSpeedGear[1] = ClampF(GetIniFloat("Gearbox", "Gear1MaxKmh", 68.0f), 25.0f, 400.0f);
    g_cfg.maxSpeedGear[2] = ClampF(GetIniFloat("Gearbox", "Gear2MaxKmh", 105.0f), 45.0f, 450.0f);
    g_cfg.maxSpeedGear[3] = ClampF(GetIniFloat("Gearbox", "Gear3MaxKmh", 142.0f), 70.0f, 500.0f);
    g_cfg.maxSpeedGear[4] = ClampF(GetIniFloat("Gearbox", "Gear4MaxKmh", 178.0f), 95.0f, 550.0f);
    g_cfg.maxSpeedGear[5] = ClampF(GetIniFloat("Gearbox", "Gear5MaxKmh", 212.0f), 120.0f, 600.0f);
    g_cfg.maxSpeedGear[6] = ClampF(GetIniFloat("Gearbox", "Gear6MaxKmh", 245.0f), 145.0f, 650.0f);
    g_cfg.idleRpm         = ClampF(GetIniFloat("Gearbox", "IdleRpm", 1350.0f), 600.0f, 3000.0f);
    g_cfg.redlineRpm      = ClampF(GetIniFloat("Gearbox", "RedlineRpm", 11500.0f), 5000.0f, 18000.0f);
    g_cfg.limiterStartPct = ClampF(GetIniFloat("Gearbox", "LimiterStartPct", 0.90f), 0.75f, 0.99f);
    g_cfg.shiftCutSeconds = ClampF(GetIniFloat("Gearbox", "ShiftCutSeconds", 0.085f), 0.0f, 0.35f);

    g_cfg.showHud         = GetIniInt("HUD", "ShowHud", 1) != 0;
    g_cfg.hudOffsetX      = GetIniInt("HUD", "OffsetX", 32);
    g_cfg.hudOffsetY      = GetIniInt("HUD", "OffsetY", 36);
    g_cfg.hudScale        = ClampF(GetIniFloat("HUD", "Scale", 1.0f), 0.6f, 2.0f);
    LogMsg("Config loaded: Buttons=%d Wheel=%d BikesOnly=%d Manual=%d Hud=%d Scale=%.2f",
           g_cfg.useMouseButtons ? 1 : 0, g_cfg.useMouseWheel ? 1 : 0, g_cfg.bikesOnly ? 1 : 0,
           g_cfg.startManual ? 1 : 0, g_cfg.showHud ? 1 : 0, g_cfg.hudScale);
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
static HWND g_gameHwnd = nullptr;
static WNDPROC g_origWndProc = nullptr;
static DWORD g_lastBtnShiftTick = 0;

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

// ============================================================================
//  Native DirectX 9 2D Vector HUD (100% Fullscreen-safe, zero D3DX needed!)
// ============================================================================
struct HudVertex {
    float x, y, z, rhw;
    DWORD color;
};
static constexpr DWORD HUD_FVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;

static void DrawRect(IDirect3DDevice9* dev, float x, float y, float w, float h, DWORD col) {
    if (w <= 0.0f || h <= 0.0f) return;
    HudVertex v[4] = {
        { x,     y,     0.0f, 1.0f, col },
        { x + w, y,     0.0f, 1.0f, col },
        { x,     y + h, 0.0f, 1.0f, col },
        { x + w, y + h, 0.0f, 1.0f, col }
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(HudVertex));
}

static void DrawOutline(IDirect3DDevice9* dev, float x, float y, float w, float h, float t, DWORD col) {
    DrawRect(dev, x,         y,         w, t, col);
    DrawRect(dev, x,         y + h - t, w, t, col);
    DrawRect(dev, x,         y,         t, h, col);
    DrawRect(dev, x + w - t, y,         t, h, col);
}

// Crisp 7-segment digit (0..9)
static void DrawDigit(IDirect3DDevice9* dev, int d, float x, float y, float w, float h, float t, DWORD col) {
    static const uint8_t segs[10] = {
        0b1111110, // 0
        0b0110000, // 1
        0b1101101, // 2
        0b1111001, // 3
        0b0110011, // 4
        0b1011011, // 5
        0b1011111, // 6
        0b1110000, // 7
        0b1111111, // 8
        0b1111011  // 9
    };
    if (d < 0 || d > 9) return;
    uint8_t m = segs[d];
    float half = h * 0.5f;
    float gap = t * 0.25f;
    if (m & (1 << 6)) DrawRect(dev, x + gap, y,              w - gap * 2, t, col);                 // A top
    if (m & (1 << 5)) DrawRect(dev, x + w - t, y + gap,      t, half - gap * 1.5f, col);           // B top-right
    if (m & (1 << 4)) DrawRect(dev, x + w - t, y + half + gap * 0.5f, t, half - gap * 1.5f, col);  // C bot-right
    if (m & (1 << 3)) DrawRect(dev, x + gap, y + h - t,      w - gap * 2, t, col);                 // D bottom
    if (m & (1 << 2)) DrawRect(dev, x, y + half + gap * 0.5f, t, half - gap * 1.5f, col);          // E bot-left
    if (m & (1 << 1)) DrawRect(dev, x, y + gap,              t, half - gap * 1.5f, col);           // F top-left
    if (m & (1 << 0)) DrawRect(dev, x + gap, y + half - t * 0.5f, w - gap * 2, t, col);            // G middle
}

// Vector "N" for Neutral gear
static void DrawLetterN(IDirect3DDevice9* dev, float x, float y, float w, float h, float t, DWORD col) {
    DrawRect(dev, x, y, t, h, col);
    DrawRect(dev, x + w - t, y, t, h, col);
    HudVertex diag[4] = {
        { x,         y,     0.0f, 1.0f, col },
        { x + t,     y,     0.0f, 1.0f, col },
        { x + w - t, y + h, 0.0f, 1.0f, col },
        { x + w,     y + h, 0.0f, 1.0f, col }
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, diag, sizeof(HudVertex));
}

// Tiny crisp "M" or "A" mode badge letter
static void DrawModeBadge(IDirect3DDevice9* dev, bool manual, float x, float y, float s, DWORD col) {
    float t = s * 0.20f;
    if (manual) {
        DrawRect(dev, x, y, t, s, col);
        DrawRect(dev, x + s - t, y, t, s, col);
        DrawRect(dev, x, y, s * 0.5f, t, col);
        DrawRect(dev, x + s * 0.5f - t * 0.5f, y, t, s * 0.55f, col);
        DrawRect(dev, x + s * 0.5f, y, s * 0.5f, t, col);
    } else {
        DrawRect(dev, x, y + t, t, s - t, col);
        DrawRect(dev, x + s - t, y + t, t, s - t, col);
        DrawRect(dev, x, y, s, t, col);
        DrawRect(dev, x, y + s * 0.45f, s, t, col);
    }
}

static DWORD Argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return (DWORD(a) << 24) | (DWORD(r) << 16) | (DWORD(g) << 8) | DWORD(b);
}

static void RenderD3D9Hud(IDirect3DDevice9* dev) {
    if (!dev || !g_cfg.showHud || !g_state.active) return;

    D3DVIEWPORT9 vp{};
    if (FAILED(dev->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240) return;

    // Save D3D9 render states so we NEVER disturb GTA SA rendering
    DWORD oldAlphaBlend = 0, oldSrcBlend = 0, oldDstBlend = 0;
    DWORD oldZEnable = 0, oldCull = 0, oldLighting = 0, oldFVF = 0;
    DWORD oldColorOp = 0, oldColorArg1 = 0, oldAlphaOp = 0, oldAlphaArg1 = 0;
    IDirect3DBaseTexture9* oldTex = nullptr;
    IDirect3DPixelShader9* oldPS = nullptr;
    IDirect3DVertexShader9* oldVS = nullptr;

    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &oldAlphaBlend);
    dev->GetRenderState(D3DRS_SRCBLEND, &oldSrcBlend);
    dev->GetRenderState(D3DRS_DESTBLEND, &oldDstBlend);
    dev->GetRenderState(D3DRS_ZENABLE, &oldZEnable);
    dev->GetRenderState(D3DRS_CULLMODE, &oldCull);
    dev->GetRenderState(D3DRS_LIGHTING, &oldLighting);
    dev->GetFVF(&oldFVF);
    dev->GetTexture(0, &oldTex);
    dev->GetTextureStageState(0, D3DTSS_COLOROP, &oldColorOp);
    dev->GetTextureStageState(0, D3DTSS_COLORARG1, &oldColorArg1);
    dev->GetTextureStageState(0, D3DTSS_ALPHAOP, &oldAlphaOp);
    dev->GetTextureStageState(0, D3DTSS_ALPHAARG1, &oldAlphaArg1);
    dev->GetPixelShader(&oldPS);
    dev->GetVertexShader(&oldVS);

    dev->SetPixelShader(nullptr);
    dev->SetVertexShader(nullptr);
    dev->SetTexture(0, nullptr);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    dev->SetFVF(HUD_FVF);

    float s = g_cfg.hudScale;
    float W = 252.0f * s;
    float H = 86.0f * s;
    float X = static_cast<float>(vp.Width) - W - g_cfg.hudOffsetX * s;
    float Y = static_cast<float>(vp.Height) - H - g_cfg.hudOffsetY * s;

    // Outer frame & dark translucent glass body
    DWORD borderCol = g_state.shiftLight
        ? Argb(245, 255, 65, 55)
        : (g_state.shiftFlash > 0.2f ? Argb(230, 255, 195, 55) : Argb(190, 90, 108, 138));
    DrawRect(dev, X, Y, W, H, Argb(205, 14, 16, 22));
    DrawOutline(dev, X, Y, W, H, 2.0f * s, borderCol);

    // Subtle divider between gear box and telemetry
    DrawRect(dev, X + 68.0f * s, Y + 12.0f * s, 1.5f * s, H - 24.0f * s, Argb(110, 90, 105, 130));

    // Big Gear indicator (N or 1..6)
    DWORD gearCol = g_state.shiftLight
        ? Argb(255, 255, 80, 70)
        : (g_state.gear == 0 ? Argb(255, 110, 235, 155) : Argb(255, 245, 248, 255));
    float gx = X + 18.0f * s;
    float gy = Y + 16.0f * s;
    float gw = 34.0f * s;
    float gh = 54.0f * s;
    if (g_state.gear == 0) DrawLetterN(dev, gx, gy, gw, gh, 6.5f * s, gearCol);
    else DrawDigit(dev, g_state.gear, gx, gy, gw, gh, 6.5f * s, gearCol);

    // Speed digits (up to 3 digits)
    int spd = static_cast<int>(g_state.speedKmh + 0.5f);
    if (spd > 999) spd = 999;
    float sx = X + 80.0f * s;
    float sy = Y + 14.0f * s;
    float dw = 15.0f * s, dh = 26.0f * s, dt = 3.0f * s, sp = 5.0f * s;
    DWORD spdCol = Argb(250, 232, 240, 252);
    DWORD dimCol = Argb(40, 120, 135, 160);
    int d100 = (spd / 100) % 10;
    int d10  = (spd / 10) % 10;
    int d1   = spd % 10;
    DrawDigit(dev, d100, sx,                 sy, dw, dh, dt, spd >= 100 ? spdCol : dimCol);
    DrawDigit(dev, d10,  sx + (dw + sp),     sy, dw, dh, dt, spd >= 10  ? spdCol : dimCol);
    DrawDigit(dev, d1,   sx + (dw + sp) * 2, sy, dw, dh, dt, spdCol);

    // Mode pill (M = cyan, A = green)
    DWORD modeCol = g_state.manualMode ? Argb(255, 85, 205, 255) : Argb(255, 120, 235, 145);
    DrawRect(dev, X + W - 46.0f * s, Y + 14.0f * s, 20.0f * s, 20.0f * s, Argb(55, 255, 255, 255));
    DrawModeBadge(dev, g_state.manualMode, X + W - 42.0f * s, Y + 18.0f * s, 12.0f * s, modeCol);

    // Shift light dot (top-right corner)
    DWORD slCol = g_state.shiftLight ? Argb(255, 255, 55, 55) : Argb(110, 52, 58, 72);
    DrawRect(dev, X + W - 20.0f * s, Y + 18.0f * s, 11.0f * s, 11.0f * s, slCol);

    // Gear slot mini pips (1..6)
    float pipY = Y + 48.0f * s;
    for (int g = 1; g <= 6; ++g) {
        float px = X + 80.0f * s + (g - 1) * 26.5f * s;
        bool activePip = (g_state.gear == g);
        bool passedPip = (g_state.gear > g);
        DWORD pCol = activePip
            ? (g_state.shiftLight ? Argb(255, 255, 70, 60) : Argb(255, 95, 210, 255))
            : (passedPip ? Argb(170, 120, 145, 175) : Argb(80, 48, 56, 72));
        DrawRect(dev, px, pipY, 21.0f * s, 5.0f * s, pCol);
    }

    // RPM segmented gradient bar
    float barX = X + 80.0f * s;
    float barY = Y + 59.0f * s;
    float barW = W - 94.0f * s;
    float barH = 12.0f * s;
    DrawRect(dev, barX, barY, barW, barH, Argb(215, 36, 40, 52));

    const int segments = 20;
    float segGap = 2.0f * s;
    float segW = (barW - segGap * (segments - 1)) / segments;
    int litSegs = static_cast<int>(ClampF(g_state.rpmNorm, 0.0f, 1.0f) * segments + 0.5f);
    for (int i = 0; i < litSegs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segments - 1);
        uint8_t r, g, b;
        if (t < 0.62f) { r = static_cast<uint8_t>(45 + t * 200); g = 230; b = 110; }
        else if (t < 0.85f) { r = 255; g = static_cast<uint8_t>(210 - (t - 0.62f) * 380); b = 40; }
        else { r = 255; g = 50; b = 50; }
        DrawRect(dev, barX + i * (segW + segGap), barY + 1.0f * s, segW, barH - 2.0f * s, Argb(245, r, g, b));
    }

    // Clutch blue bar directly underneath when pulled
    if (g_state.clutch > 0.02f) {
        DrawRect(dev, barX, barY + barH + 3.0f * s, barW * ClampF(g_state.clutch, 0.0f, 1.0f), 4.0f * s, Argb(245, 80, 185, 255));
    }

    // Restore D3D9 states
    dev->SetPixelShader(oldPS);
    dev->SetVertexShader(oldVS);
    if (oldPS) oldPS->Release();
    if (oldVS) oldVS->Release();
    dev->SetTexture(0, oldTex);
    if (oldTex) oldTex->Release();
    dev->SetFVF(oldFVF);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, oldAlphaBlend);
    dev->SetRenderState(D3DRS_SRCBLEND, oldSrcBlend);
    dev->SetRenderState(D3DRS_DESTBLEND, oldDstBlend);
    dev->SetRenderState(D3DRS_ZENABLE, oldZEnable);
    dev->SetRenderState(D3DRS_CULLMODE, oldCull);
    dev->SetRenderState(D3DRS_LIGHTING, oldLighting);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, oldColorOp);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, oldColorArg1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, oldAlphaOp);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, oldAlphaArg1);
}

// ============================================================================
//  Gearbox Simulation Step (called cleanly every rendered frame!)
// ============================================================================
static bool IsKeyJustPressed(int vk, bool& prevState) {
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool just = down && !prevState;
    prevState = down;
    return just;
}

static void StepGearbox() {
    static bool prevUpKey = false, prevDownKey = false, prevModeKey = false, prevHudKey = false;
    static DWORD lastTick = 0, lastDiagLog = 0;

    DWORD now = GetTickCount();
    if (lastTick == 0) lastTick = now;
    float dt = ClampF((now - lastTick) / 1000.0f, 0.001f, 0.05f);
    lastTick = now;

    if (IsKeyJustPressed(g_cfg.keyToggleHud, prevHudKey)) {
        g_cfg.showHud = !g_cfg.showHud;
        LogMsg("HUD toggled -> %d", g_cfg.showHud ? 1 : 0);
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
        return;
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
        g_state.shiftFlash = 0.6f;
        LogMsg("Mode -> %s", g_state.manualMode ? "MANUAL" : "AUTO");
    }

    float speedKmh = SA::GetSpeedKmh(veh);
    g_state.speedKmh = speedKmh;

    static bool prevLmb = false, prevRmb = false;
    bool upPressed   = IsKeyJustPressed(g_cfg.keyShiftUp, prevUpKey);
    bool downPressed = IsKeyJustPressed(g_cfg.keyShiftDown, prevDownKey);
    bool lmbJust     = IsKeyJustPressed(VK_LBUTTON, prevLmb);
    bool rmbJust     = IsKeyJustPressed(VK_RBUTTON, prevRmb);
    if (g_cfg.useMouseButtons && g_state.manualMode && (now - g_lastBtnShiftTick > 80)) {
        if (lmbJust) {
            if (g_cfg.invertButtons) downPressed = true; else upPressed = true;
            g_lastBtnShiftTick = now;
        } else if (rmbJust) {
            if (g_cfg.invertButtons) upPressed = true; else downPressed = true;
            g_lastBtnShiftTick = now;
        }
    }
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
    float cStep = dt * clutchSpeed; if (cStep > 1.0f) cStep = 1.0f;
    g_state.clutch += (clutchTarget - g_state.clutch) * cStep;

    if (g_state.manualMode) {
        if ((wheelUp || upPressed) && g_state.gear < 6) {
            g_state.gear++;
            g_state.shiftCut = g_cfg.shiftCutSeconds;
            g_state.shiftFlash = 1.0f;
            LogMsg("SHIFT UP -> gear %d (%.1f km/h, %s)", g_state.gear, speedKmh, wheelUp ? "WHEEL" : "KEY");
        } else if ((wheelDown || downPressed) && g_state.gear > 0) {
            g_state.gear--;
            g_state.shiftCut = g_cfg.shiftCutSeconds * 0.6f;
            g_state.shiftFlash = 0.85f;
            LogMsg("SHIFT DOWN -> gear %d (%.1f km/h, %s)", g_state.gear, speedKmh, wheelDown ? "WHEEL" : "KEY");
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

    SA::SetGear(veh, static_cast<uint8_t>(g_state.gear < 1 ? 1 : (g_state.gear > 6 ? 6 : g_state.gear)));

    float rawGas = SA::GetGas(veh);
    float rawBrake = SA::GetBrake(veh);
    float gearMaxKmh = (g_state.gear > 0) ? g_cfg.maxSpeedGear[g_state.gear] : g_cfg.maxSpeedGear[1];
    float wheelRpmNorm = (g_state.gear > 0) ? (speedKmh / gearMaxKmh) : 0.0f;
    float targetRpm = g_cfg.idleRpm + wheelRpmNorm * (g_cfg.redlineRpm - g_cfg.idleRpm);
    if (g_state.gear == 0 || g_state.clutch > 0.55f) {
        targetRpm = g_cfg.idleRpm + rawGas * (g_cfg.redlineRpm - g_cfg.idleRpm);
    }
    targetRpm = ClampF(targetRpm, g_cfg.idleRpm * 0.9f, g_cfg.redlineRpm * 1.02f);

    float rpmRate = (g_state.gear == 0 || g_state.clutch > 0.5f) ? 9.5f : 11.0f;
    float rStep = dt * rpmRate; if (rStep > 1.0f) rStep = 1.0f;
    g_state.rpm += (targetRpm - g_state.rpm) * rStep;
    g_state.rpmNorm = ClampF((g_state.rpm - g_cfg.idleRpm) / (g_cfg.redlineRpm - g_cfg.idleRpm), 0.0f, 1.0f);

    g_state.shiftCut   = (g_state.shiftCut > dt) ? (g_state.shiftCut - dt) : 0.0f;
    g_state.shiftFlash = (g_state.shiftFlash > dt * 3.8f) ? (g_state.shiftFlash - dt * 3.8f) : 0.0f;
    g_state.shiftLight = (g_state.rpmNorm >= 0.87f);

    // Smooth cubic soft rev-limiter (ZERO jerky braking at redline!)
    float gasFactor = 1.0f;
    if (g_state.gear == 0) gasFactor = 0.0f;
    else gasFactor *= (1.0f - g_state.clutch * 0.95f);
    if (g_state.shiftCut > 0.0f) gasFactor *= 0.10f;
    if (g_state.gear > 0) {
        gasFactor *= SmoothStepDesc(wheelRpmNorm, g_cfg.limiterStartPct, 1.015f);
        if (g_state.gear >= 3 && speedKmh < 35.0f) {
            gasFactor *= (0.42f + 0.58f * ClampF(speedKmh / 35.0f, 0.0f, 1.0f));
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
}

// ============================================================================
//  DirectX 9 EndScene vtable hook
// ============================================================================
using EndScene_t = HRESULT (STDMETHODCALLTYPE*)(IDirect3DDevice9*);
static EndScene_t g_origEndScene = nullptr;
static void** g_d3dVtable = nullptr;
static bool g_hookedEndScene = false;

static HRESULT STDMETHODCALLTYPE HookedEndScene(IDirect3DDevice9* dev) {
    if (g_running) {
        StepGearbox();
        RenderD3D9Hud(dev);
    }
    return g_origEndScene(dev);
}

static bool InstallEndSceneHook(IDirect3DDevice9* dev) {
    if (!dev || g_hookedEndScene) return g_hookedEndScene;
    void** vtbl = *reinterpret_cast<void***>(dev);
    if (!vtbl || !SA::IsReadable(reinterpret_cast<uintptr_t>(&vtbl[42]), sizeof(void*))) return false;

    DWORD oldProt = 0;
    if (!VirtualProtect(&vtbl[42], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt)) return false;

    g_d3dVtable = vtbl;
    g_origEndScene = reinterpret_cast<EndScene_t>(vtbl[42]);
    vtbl[42] = reinterpret_cast<void*>(HookedEndScene);
    VirtualProtect(&vtbl[42], sizeof(void*), oldProt, &oldProt);

    g_hookedEndScene = true;
    LogMsg("Native D3D9 EndScene hook installed! dev=%p orig=%p", dev, g_origEndScene);
    return true;
}

static void RemoveEndSceneHook() {
    if (!g_hookedEndScene || !g_d3dVtable || !g_origEndScene) return;
    DWORD oldProt = 0;
    if (VirtualProtect(&g_d3dVtable[42], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt)) {
        g_d3dVtable[42] = reinterpret_cast<void*>(g_origEndScene);
        VirtualProtect(&g_d3dVtable[42], sizeof(void*), oldProt, &oldProt);
    }
    g_hookedEndScene = false;
}

// ============================================================================
//  Window subclass for clean Mouse Wheel shifting
// ============================================================================
struct FindWndCtx { DWORD pid; HWND best; LONG bestArea; };

static BOOL CALLBACK EnumOwnWindows(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindWndCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid || !IsWindowVisible(hwnd)) return TRUE;
    RECT r{};
    if (!GetClientRect(hwnd, &r)) return TRUE;
    LONG w = r.right - r.left, h = r.bottom - r.top;
    if (w >= 320 && h >= 240 && (w * h) > ctx->bestArea) {
        ctx->bestArea = w * h;
        ctx->best = hwnd;
    }
    return TRUE;
}

static HWND FindGameWindow() {
    FindWndCtx ctx{ GetCurrentProcessId(), nullptr, 0 };
    EnumWindows(EnumOwnWindows, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

static LRESULT CALLBACK GameWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_state.active && g_state.manualMode) {
        if (g_cfg.useMouseButtons) {
            if (msg == WM_LBUTTONDOWN) {
                g_lastBtnShiftTick = GetTickCount();
                RequestShift(g_cfg.invertButtons ? -1 : 1);
                return 0;
            }
            if (msg == WM_RBUTTONDOWN) {
                g_lastBtnShiftTick = GetTickCount();
                RequestShift(g_cfg.invertButtons ? 1 : -1);
                return 0;
            }
        }
        if (msg == WM_MOUSEWHEEL && g_cfg.useMouseWheel) {
            short delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (delta != 0) {
                int dir = (delta > 0) ? 1 : -1;
                if (g_cfg.invertWheel) dir = -dir;
                RequestShift(dir);
                return 0;
            }
        }
    }
    return CallWindowProcW(g_origWndProc, hwnd, msg, wp, lp);
}

static DWORD WINAPI WorkerThread(LPVOID) {
    LogMsg("WorkerThread started (PID=%lu, inGTA=%d)", GetCurrentProcessId(), SA::IsInGtaProcess() ? 1 : 0);
    if (!SA::IsInGtaProcess()) {
        LogMsg("Not inside gta_sa.exe -> exiting cleanly.");
        return 0;
    }
    LoadConfig();
    g_state.manualMode = g_cfg.startManual;

    while (g_running) {
        Sleep(250);

        if (!g_gameHwnd || !IsWindow(g_gameHwnd)) {
            HWND found = FindGameWindow();
            if (found) {
                g_gameHwnd = found;
                g_origWndProc = reinterpret_cast<WNDPROC>(
                    SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(GameWndProc)));
                LogMsg("Attached HWND=%p", g_gameHwnd);
            }
        }

        if (!g_hookedEndScene) {
            IDirect3DDevice9* dev = SA::GetD3DDevice();
            if (dev) InstallEndSceneHook(dev);
        }
    }

    RemoveEndSceneHook();
    if (g_gameHwnd && g_origWndProc && IsWindow(g_gameHwnd)) {
        SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
    }
    LogMsg("WorkerThread stopped cleanly.");
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        InitializeCriticalSection(&g_lock);
        InitPaths(hModule);
        const char hdr[] = "=== BikeShifter v2.1 (Native D3D9 HUD) loaded! ===\r\n";
        LogRaw(hdr, sizeof(hdr) - 1, true);
        g_running = true;
        g_workerThread = CreateThread(nullptr, 0, WorkerThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running = false;
        if (g_workerThread) {
            CloseHandle(g_workerThread);
            g_workerThread = nullptr;
        }
        DeleteCriticalSection(&g_lock);
    }
    return TRUE;
}
