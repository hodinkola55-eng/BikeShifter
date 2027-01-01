#include "sa_memory.h"
#include "config.h"
#include "sound.h"
#include "gearbox.h"
#include "traffic.h"
#include "hud.h"

namespace {
    using EndScene_t = HRESULT (STDMETHODCALLTYPE*)(IDirect3DDevice9*);

    static volatile bool g_running    = false;
    static HANDLE        g_worker     = nullptr;
    static HWND          g_gameHwnd   = nullptr;
    static WNDPROC       g_origWnd    = nullptr;
    static EndScene_t    g_origEnd    = nullptr;
    static void**        g_d3dVtable  = nullptr;
    static bool          g_hooked     = false;

    static HRESULT STDMETHODCALLTYPE HookedEndScene(IDirect3DDevice9* dev) {
        if (g_running) {
            static DWORD lastTick = 0;
            DWORD now = GetTickCount();
            if (lastTick == 0) lastTick = now;
            float dt = ClampF((now - lastTick) / 1000.0f, 0.001f, 0.05f);
            lastTick = now;

            WorldCtrl::Step(dt);
            Gearbox::Step(dt);
            Hud::Render(dev);
        }
        return g_origEnd(dev);
    }

    static bool InstallEndSceneHook(IDirect3DDevice9* dev) {
        if (!dev || g_hooked) return g_hooked;
        void** vtbl = *reinterpret_cast<void***>(dev);
        if (!vtbl || !SA::IsReadable(reinterpret_cast<uintptr_t>(&vtbl[42]), sizeof(void*))) return false;
        DWORD oldProt = 0;
        if (!VirtualProtect(&vtbl[42], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        g_d3dVtable = vtbl;
        g_origEnd   = reinterpret_cast<EndScene_t>(vtbl[42]);
        vtbl[42]    = reinterpret_cast<void*>(HookedEndScene);
        VirtualProtect(&vtbl[42], sizeof(void*), oldProt, &oldProt);
        g_hooked = true;
        return true;
    }

    static void RemoveEndSceneHook() {
        if (!g_hooked || !g_d3dVtable || !g_origEnd) return;
        DWORD oldProt = 0;
        if (VirtualProtect(&g_d3dVtable[42], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt)) {
            g_d3dVtable[42] = reinterpret_cast<void*>(g_origEnd);
            VirtualProtect(&g_d3dVtable[42], sizeof(void*), oldProt, &oldProt);
        }
        g_hooked = false;
    }

    struct FindWndCtx { DWORD pid; HWND best; LONG bestArea; };

    static BOOL CALLBACK EnumOwnWindows(HWND hwnd, LPARAM lp) {
        auto* ctx = reinterpret_cast<FindWndCtx*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != ctx->pid || !IsWindowVisible(hwnd)) return TRUE;
        RECT r{};
        if (!GetClientRect(hwnd, &r)) return TRUE;
        LONG w = r.right - r.left, h = r.bottom - r.top;
        if (w >= 320 && h >= 240 && (w * h) > ctx->bestArea) { ctx->bestArea = w * h; ctx->best = hwnd; }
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
                if (msg == WM_LBUTTONDOWN) { Gearbox::QueueShift(g_cfg.invertButtons ? -1 : 1); return 0; }
                if (msg == WM_RBUTTONDOWN) { Gearbox::QueueShift(g_cfg.invertButtons ? 1 : -1); return 0; }
            }
            if (g_cfg.useMouseWheel && msg == WM_MOUSEWHEEL) {
                short delta = GET_WHEEL_DELTA_WPARAM(wp);
                if (delta != 0) {
                    int dir = (delta > 0) ? 1 : -1;
                    if (g_cfg.invertWheel) dir = -dir;
                    Gearbox::QueueShift(dir);
                    return 0;
                }
            }
        }
        return CallWindowProcW(g_origWnd, hwnd, msg, wp, lp);
    }

    static DWORD WINAPI WorkerThread(LPVOID) {
        if (!SA::IsInGtaProcess()) return 0;
        LoadConfig();
        SoundFX::Init();
        g_state.manualMode = g_cfg.startManual;

        while (g_running) {
            Sleep(350);
            if (!g_gameHwnd || !IsWindow(g_gameHwnd)) {
                HWND found = FindGameWindow();
                if (found) {
                    g_gameHwnd = found;
                    g_origWnd = reinterpret_cast<WNDPROC>(
                        SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(GameWndProc)));
                }
            }
            if (!g_hooked) {
                IDirect3DDevice9* dev = SA::GetD3DDevice();
                if (dev) InstallEndSceneHook(dev);
            }
        }

        RemoveEndSceneHook();
        if (g_gameHwnd && g_origWnd && IsWindow(g_gameHwnd)) {
            SetWindowLongPtrW(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWnd));
        }
        return 0;
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        Gearbox::InitLock();
        InitConfigPaths(hModule);
        g_running = true;
        g_worker = CreateThread(nullptr, 0, WorkerThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running = false;
        if (g_worker) { CloseHandle(g_worker); g_worker = nullptr; }
        Gearbox::DestroyLock();
    }
    return TRUE;
}
