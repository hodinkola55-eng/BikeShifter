#include "hud.h"
#include "config.h"
#include "gearbox.h"
#include "traffic.h"
#include <cstdint>

namespace {
    struct HudVertex { float x, y, z, rhw; DWORD color; };
    static constexpr DWORD HUD_FVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;

    static DWORD Argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
        return (DWORD(a) << 24) | (DWORD(r) << 16) | (DWORD(g) << 8) | DWORD(b);
    }

    static void DrawRect(IDirect3DDevice9* dev, float x, float y, float w, float h, DWORD col) {
        if (w <= 0.0f || h <= 0.0f) return;
        HudVertex v[4] = {
            { x, y, 0.0f, 1.0f, col }, { x + w, y, 0.0f, 1.0f, col },
            { x, y + h, 0.0f, 1.0f, col }, { x + w, y + h, 0.0f, 1.0f, col }
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(HudVertex));
    }

    static void DrawOutline(IDirect3DDevice9* dev, float x, float y, float w, float h, float t, DWORD col) {
        DrawRect(dev, x, y, w, t, col);
        DrawRect(dev, x, y + h - t, w, t, col);
        DrawRect(dev, x, y, t, h, col);
        DrawRect(dev, x + w - t, y, t, h, col);
    }

    static void DrawDigit(IDirect3DDevice9* dev, int d, float x, float y, float w, float h, float t, DWORD col) {
        static const uint8_t segs[10] = {
            0b1111110, 0b0110000, 0b1101101, 0b1111001, 0b0110011,
            0b1011011, 0b1011111, 0b1110000, 0b1111111, 0b1111011
        };
        if (d < 0 || d > 9) return;
        uint8_t m = segs[d];
        float half = h * 0.5f, gap = t * 0.2f;
        if (m & (1 << 6)) DrawRect(dev, x + gap, y, w - gap * 2, t, col);
        if (m & (1 << 5)) DrawRect(dev, x + w - t, y + gap, t, half - gap * 1.2f, col);
        if (m & (1 << 4)) DrawRect(dev, x + w - t, y + half + gap * 0.2f, t, half - gap * 1.2f, col);
        if (m & (1 << 3)) DrawRect(dev, x + gap, y + h - t, w - gap * 2, t, col);
        if (m & (1 << 2)) DrawRect(dev, x, y + half + gap * 0.2f, t, half - gap * 1.2f, col);
        if (m & (1 << 1)) DrawRect(dev, x, y + gap, t, half - gap * 1.2f, col);
        if (m & (1 << 0)) DrawRect(dev, x + gap, y + half - t * 0.5f, w - gap * 2, t, col);
    }

    static void DrawLetterN(IDirect3DDevice9* dev, float x, float y, float w, float h, float t, DWORD col) {
        DrawRect(dev, x, y, t, h, col);
        DrawRect(dev, x + w - t, y, t, h, col);
        HudVertex diag[4] = {
            { x, y, 0.0f, 1.0f, col }, { x + t, y, 0.0f, 1.0f, col },
            { x + w - t, y + h, 0.0f, 1.0f, col }, { x + w, y + h, 0.0f, 1.0f, col }
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, diag, sizeof(HudVertex));
    }

    static void DrawLetterE(IDirect3DDevice9* dev, float x, float y, float w, float h, float t, DWORD col) {
        DrawRect(dev, x, y, t, h, col);
        DrawRect(dev, x, y, w, t, col);
        DrawRect(dev, x, y + h * 0.5f - t * 0.5f, w * 0.82f, t, col);
        DrawRect(dev, x, y + h - t, w, t, col);
    }

    static void DrawModeBadge(IDirect3DDevice9* dev, bool manual, float x, float y, float s, DWORD col) {
        float t = s * 0.20f;
        if (manual) {
            DrawRect(dev, x, y, t, s, col);
            DrawRect(dev, x + s - t, y, t, s, col);
            DrawRect(dev, x, y, s, t, col);
            DrawRect(dev, x + s * 0.5f - t * 0.5f, y, t, s * 0.55f, col);
        } else {
            DrawRect(dev, x, y + t, t, s - t, col);
            DrawRect(dev, x + s - t, y + t, t, s - t, col);
            DrawRect(dev, x, y, s, t, col);
            DrawRect(dev, x, y + s * 0.45f, s, t, col);
        }
    }
}

namespace Hud {
    void Render(IDirect3DDevice9* dev) {
        if (!dev || !g_cfg.showHud) return;
        if (!g_state.active && g_world.bannerTimer <= 0.0f) return;
        if (dev->TestCooperativeLevel() != D3D_OK) return;

        D3DVIEWPORT9 vp{};
        if (FAILED(dev->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240) return;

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
        float W = 256.0f * s, H = 92.0f * s;
        float X = static_cast<float>(vp.Width) - W - g_cfg.hudOffsetX * s;
        float Y = static_cast<float>(vp.Height) - H - g_cfg.hudOffsetY * s;

        if (g_state.active) {
            bool blink = ((GetTickCount() / 220) % 2) == 0;
            DWORD borderCol = g_state.stalled
                ? (blink ? Argb(255, 255, 45, 45) : Argb(180, 140, 30, 30))
                : (g_state.needClutchFlash > 0.1f ? Argb(250, 255, 165, 35)
                : (g_state.backfireFlash > 0.1f ? Argb(255, 255, 130, 35)
                : (g_state.shiftLight ? Argb(245, 255, 65, 55)
                : (g_state.shiftFlash > 0.2f ? Argb(230, 120, 220, 255) : Argb(190, 90, 108, 138)))));

            DrawRect(dev, X, Y, W, H, Argb(212, 14, 16, 22));
            DrawOutline(dev, X, Y, W, H, 2.0f * s, borderCol);
            DrawRect(dev, X + 68.0f * s, Y + 12.0f * s, 1.5f * s, H - 24.0f * s, Argb(110, 90, 105, 130));

            // Big Gear (or blinking red "E" when stalled -> press R!)
            float gx = X + 18.0f * s, gy = Y + 18.0f * s, gw = 34.0f * s, gh = 54.0f * s;
            if (g_state.stalled) {
                DrawLetterE(dev, gx, gy, gw, gh, 6.5f * s, blink ? Argb(255, 255, 65, 55) : Argb(190, 180, 45, 40));
            } else {
                DWORD gearCol = g_state.shiftLight
                    ? Argb(255, 255, 80, 70)
                    : (g_state.gear == 0 ? Argb(255, 105, 235, 150) : Argb(255, 245, 248, 255));
                if (g_state.gear == 0) DrawLetterN(dev, gx, gy, gw, gh, 6.5f * s, gearCol);
                else DrawDigit(dev, g_state.gear, gx, gy, gw, gh, 6.5f * s, gearCol);
            }

            // Crisp 3-digit speed (km/h)
            int spd = static_cast<int>(g_state.speedKmh + 0.5f);
            if (spd > 999) spd = 999;
            float sx = X + 80.0f * s, sy = Y + 13.0f * s;
            float dw = 15.0f * s, dh = 26.0f * s, dt = 3.2f * s, sp = 5.0f * s;
            DWORD spdCol = Argb(250, 232, 240, 252);
            DWORD dimCol = Argb(35, 120, 135, 160);
            DrawDigit(dev, (spd / 100) % 10, sx, sy, dw, dh, dt, spd >= 100 ? spdCol : dimCol);
            DrawDigit(dev, (spd / 10) % 10, sx + (dw + sp), sy, dw, dh, dt, spd >= 10 ? spdCol : dimCol);
            DrawDigit(dev, spd % 10, sx + (dw + sp) * 2, sy, dw, dh, dt, spdCol);

            // Mode badge (M/A) + Shift Light
            DWORD modeCol = g_state.manualMode ? Argb(255, 85, 205, 255) : Argb(255, 120, 235, 145);
            DrawRect(dev, X + W - 46.0f * s, Y + 13.0f * s, 20.0f * s, 20.0f * s, Argb(55, 255, 255, 255));
            DrawModeBadge(dev, g_state.manualMode, X + W - 42.0f * s, Y + 17.0f * s, 12.0f * s, modeCol);

            DWORD slCol = g_state.shiftLight ? Argb(255, 255, 55, 55) : Argb(110, 52, 58, 72);
            DrawRect(dev, X + W - 20.0f * s, Y + 17.0f * s, 11.0f * s, 11.0f * s, slCol);

            // Gear pips 1..6
            float pipY = Y + 46.0f * s;
            for (int g = 1; g <= 6; ++g) {
                float px = X + 80.0f * s + (g - 1) * 27.0f * s;
                DWORD pCol = (g_state.gear == g)
                    ? (g_state.shiftLight ? Argb(255, 255, 70, 60) : Argb(255, 95, 210, 255))
                    : (g_state.gear > g ? Argb(170, 120, 145, 175) : Argb(80, 48, 56, 72));
                DrawRect(dev, px, pipY, 21.0f * s, 5.0f * s, pCol);
            }

            // 20-segment RPM bar
            float barX = X + 80.0f * s, barY = Y + 56.0f * s;
            float barW = W - 94.0f * s, barH = 12.0f * s;
            DrawRect(dev, barX, barY, barW, barH, Argb(215, 36, 40, 52));
            const int segments = 20;
            float segGap = 2.0f * s, segW = (barW - segGap * (segments - 1)) / segments;
            int litSegs = static_cast<int>(ClampF(g_state.rpmNorm, 0.0f, 1.0f) * segments + 0.5f);
            for (int i = 0; i < litSegs; ++i) {
                float t = static_cast<float>(i) / static_cast<float>(segments - 1);
                uint8_t r, g, b;
                if (t < 0.62f) { r = static_cast<uint8_t>(45 + t * 200); g = 230; b = 110; }
                else if (t < 0.85f) { r = 255; g = static_cast<uint8_t>(210 - (t - 0.62f) * 380); b = 40; }
                else { r = 255; g = 50; b = 50; }
                DrawRect(dev, barX + i * (segW + segGap), barY + 1.0f * s, segW, barH - 2.0f * s, Argb(245, r, g, b));
            }

            // Bottom dual mini-bars: Left = Clutch (blue/amber), Right = Engine Temp (green/orange/red)
            float subY = barY + barH + 5.0f * s;
            float halfW = (barW - 6.0f * s) * 0.5f;
            DrawRect(dev, barX, subY, halfW, 4.0f * s, Argb(140, 36, 40, 52));
            if (g_state.clutch > 0.02f || g_state.needClutchFlash > 0.1f) {
                DWORD clCol = g_state.needClutchFlash > 0.1f ? Argb(255, 255, 165, 35) : Argb(245, 80, 185, 255);
                float fill = g_state.needClutchFlash > 0.1f ? 1.0f : ClampF(g_state.clutch, 0.0f, 1.0f);
                DrawRect(dev, barX, subY, halfW * fill, 4.0f * s, clCol);
            }

            float tempX = barX + halfW + 6.0f * s;
            float tempNorm = ClampF((g_state.engineTemp - 62.0f) / 62.0f, 0.0f, 1.0f);
            DWORD tempCol = tempNorm > 0.80f ? Argb(255, 255, 55, 55)
                          : (tempNorm > 0.55f ? Argb(245, 255, 185, 45) : Argb(235, 95, 220, 145));
            DrawRect(dev, tempX, subY, halfW, 4.0f * s, Argb(140, 36, 40, 52));
            DrawRect(dev, tempX, subY, halfW * tempNorm, 4.0f * s, tempCol);
        }

        // Compact Traffic (F8) & Cops (F9) status pills right above HUD (always visible when non-default or just toggled)
        bool showWorldPills = (g_world.bannerTimer > 0.0f) ||
                              (g_world.traffic != TrafficMode::Normal) ||
                              (g_world.cops != CopMode::Normal);
        if (showWorldPills) {
            float py = Y - 24.0f * s;
            float pw = 122.0f * s, ph = 18.0f * s;

            // Left pill: Traffic (Green=Normal, Grey=OFF, Orange=DENSE)
            DWORD tCol = (g_world.traffic == TrafficMode::Off) ? Argb(240, 130, 145, 165)
                       : (g_world.traffic == TrafficMode::Dense ? Argb(250, 255, 165, 45) : Argb(230, 95, 225, 145));
            DrawRect(dev, X, py, pw, ph, Argb(195, 14, 16, 22));
            DrawOutline(dev, X, py, pw, ph, 1.5f * s, tCol);
            // 3-step indicator blocks inside pill
            int tSteps = (g_world.traffic == TrafficMode::Off) ? 0 : (g_world.traffic == TrafficMode::Normal ? 1 : 3);
            for (int i = 0; i < 3; ++i) {
                DrawRect(dev, X + 8.0f * s + i * 36.0f * s, py + 5.0f * s, 30.0f * s, 8.0f * s,
                         i < tSteps ? tCol : Argb(70, 60, 68, 84));
            }

            // Right pill: Cops (Blue=Normal, Green=NoCops, Red/Blue=Chase 2/4)
            float cx = X + pw + 12.0f * s;
            bool copFlash = ((GetTickCount() / 160) % 2) == 0;
            DWORD cCol = (g_world.cops == CopMode::NoCops) ? Argb(245, 95, 235, 150)
                       : ((g_world.cops == CopMode::Chase2 || g_world.cops == CopMode::Chase4)
                           ? (copFlash ? Argb(255, 255, 55, 55) : Argb(255, 60, 150, 255))
                           : Argb(220, 110, 175, 245));
            DrawRect(dev, cx, py, pw, ph, Argb(195, 14, 16, 22));
            DrawOutline(dev, cx, py, pw, ph, 1.5f * s, cCol);
            int cStars = (g_world.cops == CopMode::Chase4) ? 4 : (g_world.cops == CopMode::Chase2 ? 2 : (g_world.cops == CopMode::NoCops ? 0 : 1));
            for (int i = 0; i < 4; ++i) {
                DrawRect(dev, cx + 8.0f * s + i * 27.0f * s, py + 5.0f * s, 21.0f * s, 8.0f * s,
                         i < cStars ? cCol : Argb(70, 60, 68, 84));
            }
        }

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
}
