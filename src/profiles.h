#pragma once
#include <cstdint>

struct BikeProfile {
    const char* name;
    float maxKmh[7];      // index 0=N, 1..6=gears
    float idleRpm;
    float redlineRpm;
    float accelScale;
    float wheelieStrength; // clutch-kick pitch pop multiplier
};

inline BikeProfile GetBikeProfileByModel(uint16_t modelId) {
    switch (modelId) {
        // Pitbike / Enduro (Sanchez)
        case 468:
            return { "ENDURO", { 0.0f, 28.0f, 50.0f, 74.0f, 98.0f, 120.0f, 142.0f }, 1350.0f, 11000.0f, 0.40f, 0.055f };

        // Superbikes (NRG-500, FCR-900, PCJ-600, BF-400, HPV1000)
        case 522: // NRG-500
            return { "SUPER",  { 0.0f, 68.0f, 112.0f, 152.0f, 190.0f, 224.0f, 255.0f }, 1500.0f, 14500.0f, 0.58f, 0.048f };
        case 521: // FCR-900
        case 461: // PCJ-600
        case 581: // BF-400
        case 523: // HPV1000 (Police bike)
            return { "SPORT",  { 0.0f, 56.0f, 94.0f, 130.0f, 165.0f, 198.0f, 228.0f }, 1400.0f, 13500.0f, 0.52f, 0.044f };

        // Cruisers / Choppers (Freeway, Wayfarer)
        case 463: // Freeway
        case 586: // Wayfarer
            return { "CRUISER",{ 0.0f, 38.0f, 68.0f, 100.0f, 132.0f, 160.0f, 182.0f }, 950.0f,  7200.0f,  0.36f, 0.025f };

        // Mopeds / Scooters (Faggio, Pizzaboy)
        case 462: // Faggio
        case 448: // Pizzaboy
            return { "MOPED",  { 0.0f, 20.0f, 34.0f, 48.0f, 60.0f, 70.0f, 78.0f },     1600.0f, 8800.0f,  0.32f, 0.020f };

        // Fallback street bike
        default:
            return { "STREET", { 0.0f, 38.0f, 66.0f, 96.0f, 128.0f, 158.0f, 188.0f },  1350.0f, 11500.0f, 0.44f, 0.042f };
    }
}
