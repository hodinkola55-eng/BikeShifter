#include "sound.h"
#include "config.h"
#include <windows.h>
#include <mmsystem.h>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {
    static constexpr uint32_t SAMPLE_RATE = 22050;

    struct WavBuffer {
        uint8_t* data = nullptr;
        size_t size   = 0;
    };

    static WavBuffer g_wavShift;
    static WavBuffer g_wavPop;
    static WavBuffer g_wavStart;
    static WavBuffer g_wavStall;
    static bool g_inited = false;

    static void WriteU32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }
    static void WriteU16(uint8_t* p, uint16_t v) { memcpy(p, &v, 2); }

    static uint32_t g_rng = 0x1337BEEF;
    static float RandNoise() {
        g_rng = g_rng * 1664525u + 1013904223u;
        return (static_cast<float>(g_rng & 0xFFFF) / 32768.0f) - 1.0f;
    }

    static WavBuffer BuildWav(uint32_t numSamples, float (*gen)(uint32_t i, uint32_t n)) {
        WavBuffer wb{};
        uint32_t dataBytes = numSamples * 2;
        wb.size = 44 + dataBytes;
        wb.data = new uint8_t[wb.size];
        uint8_t* b = wb.data;

        memcpy(b + 0,  "RIFF", 4);
        WriteU32(b + 4, 36 + dataBytes);
        memcpy(b + 8,  "WAVE", 4);
        memcpy(b + 12, "fmt ", 4);
        WriteU32(b + 16, 16);
        WriteU16(b + 20, 1);           // PCM
        WriteU16(b + 22, 1);           // Mono
        WriteU32(b + 24, SAMPLE_RATE);
        WriteU32(b + 28, SAMPLE_RATE * 2);
        WriteU16(b + 32, 2);
        WriteU16(b + 34, 16);
        memcpy(b + 36, "data", 4);
        WriteU32(b + 40, dataBytes);

        int16_t* samples = reinterpret_cast<int16_t*>(b + 44);
        for (uint32_t i = 0; i < numSamples; ++i) {
            float s = gen(i, numSamples);
            if (s > 1.0f) s = 1.0f;
            if (s < -1.0f) s = -1.0f;
            samples[i] = static_cast<int16_t>(s * 26000.0f);
        }
        return wb;
    }

    static float GenShiftClick(uint32_t i, uint32_t n) {
        float t = static_cast<float>(i) / SAMPLE_RATE;
        float env = expf(-t * 95.0f);
        float tone = sinf(2.0f * 3.1415926f * (220.0f - t * 1800.0f) * t);
        return (tone * 0.65f + RandNoise() * 0.35f) * env * 0.70f;
    }

    static float GenBackfirePop(uint32_t i, uint32_t n) {
        float t = static_cast<float>(i) / SAMPLE_RATE;
        float env = expf(-t * 28.0f);
        float boom = sinf(2.0f * 3.1415926f * (115.0f - t * 450.0f) * t);
        float crack = RandNoise() * expf(-t * 60.0f);
        return (boom * 0.55f + crack * 0.75f) * env * 0.90f;
    }

    static float GenStarter(uint32_t i, uint32_t n) {
        float t = static_cast<float>(i) / SAMPLE_RATE;
        float p = static_cast<float>(i) / static_cast<float>(n);
        float env = (p < 0.1f ? p / 0.1f : (1.0f - p));
        float freq = 140.0f + p * 180.0f;
        float crank = sinf(2.0f * 3.1415926f * freq * t) * (0.6f + 0.4f * sinf(2.0f * 3.1415926f * 16.0f * t));
        return (crank * 0.75f + RandNoise() * 0.15f) * env * 0.60f;
    }

    static float GenStallThud(uint32_t i, uint32_t n) {
        float t = static_cast<float>(i) / SAMPLE_RATE;
        float env = expf(-t * 32.0f);
        return sinf(2.0f * 3.1415926f * 78.0f * t) * env * 0.75f;
    }

    static void PlayBuf(const WavBuffer& wb) {
        if (!g_cfg.enableSounds || !wb.data) return;
        PlaySoundA(reinterpret_cast<LPCSTR>(wb.data), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }
}

namespace SoundFX {
    void Init() {
        if (g_inited) return;
        g_wavShift = BuildWav(SAMPLE_RATE / 18, GenShiftClick);  // ~55ms crisp click
        g_wavPop   = BuildWav(SAMPLE_RATE / 8,  GenBackfirePop); // ~125ms exhaust pop
        g_wavStart = BuildWav(SAMPLE_RATE / 3,  GenStarter);     // ~330ms starter crank
        g_wavStall = BuildWav(SAMPLE_RATE / 9,  GenStallThud);   // ~110ms stall thud
        g_inited = true;
    }

    void PlayShiftClick()  { PlayBuf(g_wavShift); }
    void PlayBackfirePop() { if (g_cfg.enableBackfire) PlayBuf(g_wavPop); }
    void PlayStarter()     { PlayBuf(g_wavStart); }
    void PlayStallThud()   { PlayBuf(g_wavStall); }
}
