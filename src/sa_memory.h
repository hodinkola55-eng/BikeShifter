#pragma once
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

namespace SA {
    // Verified GTA: San Andreas 1.0 US (14,383,616 bytes / 13.7 MB) addresses
    static constexpr uintptr_t ADDR_FIND_PLAYER_VEHICLE = 0x56E0D0;
    static constexpr uintptr_t ADDR_FIND_PLAYER_WANTED  = 0x56E230;
    static constexpr uintptr_t ADDR_SET_WANTED_LEVEL    = 0x562470;
    static constexpr uintptr_t ADDR_D3D9_DEVICE         = 0xC97C28;
    static constexpr uintptr_t ADDR_CAR_DENSITY_MULT    = 0x8A5B20;
    static constexpr uintptr_t ADDR_PED_DENSITY_MULT    = 0x8D2530;
    static constexpr uintptr_t ADDR_CHEAT_NEVER_WANTED  = 0x969171;

    // Verified CEntity / CPhysical / CVehicle offsets
    static constexpr size_t OFF_MATRIX            = 0x14;  // CMatrix*
    static constexpr size_t OFF_MODEL_INDEX       = 0x22;  // uint16_t
    static constexpr size_t OFF_VEC_MOVE_SPEED    = 0x44;  // float[3]
    static constexpr size_t OFF_VEC_TURN_SPEED    = 0x50;  // float[3]
    static constexpr size_t OFF_CURRENT_GEAR      = 0x4B4; // uint8_t (MAX 5!)
    static constexpr size_t OFF_VEHICLE_SUBCLASS  = 0x594; // int32_t

    static constexpr int32_t SUBCLASS_BIKE        = 9;
    static constexpr float   SPEED_SCALE          = 180.0f;

    using FindPlayerVehicle_t = void* (__cdecl*)(int, bool);
    using FindPlayerWanted_t  = void* (__cdecl*)(int);
    using SetWantedLevel_t    = void  (__thiscall*)(void*, int);

    inline bool IsInGtaProcess() {
        return GetModuleHandleA("gta_sa.exe") != nullptr;
    }

    inline bool IsReadable(uintptr_t addr, size_t size) {
        if (addr < 0x10000) return false;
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

    inline void* FindPlayerVehicle() {
        if (!IsInGtaProcess() || !IsReadable(ADDR_FIND_PLAYER_VEHICLE, 16)) return nullptr;
        __try {
            return reinterpret_cast<FindPlayerVehicle_t>(ADDR_FIND_PLAYER_VEHICLE)(-1, false);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }

    inline void* FindPlayerWanted() {
        if (!IsInGtaProcess() || !IsReadable(ADDR_FIND_PLAYER_WANTED, 16)) return nullptr;
        __try {
            return reinterpret_cast<FindPlayerWanted_t>(ADDR_FIND_PLAYER_WANTED)(-1);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }

    inline void SetWantedStars(int stars) {
        void* wanted = FindPlayerWanted();
        if (!wanted || !IsReadable(ADDR_SET_WANTED_LEVEL, 16)) return;
        __try {
            reinterpret_cast<SetWantedLevel_t>(ADDR_SET_WANTED_LEVEL)(wanted, stars);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    inline void SetTrafficMultipliers(float carMult, float pedMult) {
        if (IsReadable(ADDR_CAR_DENSITY_MULT, sizeof(float))) {
            *reinterpret_cast<float*>(ADDR_CAR_DENSITY_MULT) = carMult;
        }
        if (IsReadable(ADDR_PED_DENSITY_MULT, sizeof(float))) {
            *reinterpret_cast<float*>(ADDR_PED_DENSITY_MULT) = pedMult;
        }
    }

    inline void SetNeverWantedCheat(bool enabled) {
        if (IsReadable(ADDR_CHEAT_NEVER_WANTED, 1)) {
            *reinterpret_cast<uint8_t*>(ADDR_CHEAT_NEVER_WANTED) = enabled ? 1 : 0;
        }
    }

    inline int32_t GetSubClass(void* veh) {
        return *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(veh) + OFF_VEHICLE_SUBCLASS);
    }

    inline uint16_t GetModelId(void* veh) {
        return *reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(veh) + OFF_MODEL_INDEX);
    }

    inline float* GetMoveSpeedPtr(void* veh) {
        return reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(veh) + OFF_VEC_MOVE_SPEED);
    }

    inline float* GetTurnSpeedPtr(void* veh) {
        return reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(veh) + OFF_VEC_TURN_SPEED);
    }

    inline float GetHorizSpeedRaw(void* veh) {
        const float* v = GetMoveSpeedPtr(veh);
        return sqrtf(v[0] * v[0] + v[1] * v[1]);
    }

    inline void SetHorizSpeedRaw(void* veh, float newLen) {
        float* v = GetMoveSpeedPtr(veh);
        if (newLen <= 0.0001f) { v[0] = 0.0f; v[1] = 0.0f; return; }
        float cur = sqrtf(v[0] * v[0] + v[1] * v[1]);
        if (cur > 0.0001f) {
            float k = newLen / cur;
            v[0] *= k;
            v[1] *= k;
        }
    }

    // Apply pitch impulse along bike's local right-axis (positive = wheelie pop, negative = nose dive!)
    inline void AddBikePitchImpulse(void* veh, float pitchDelta) {
        uintptr_t matPtr = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t*>(veh) + OFF_MATRIX);
        if (!IsReadable(matPtr, 16)) return;
        const float* right = reinterpret_cast<const float*>(matPtr); // CMatrix::right (x, y, z)
        float* turn = GetTurnSpeedPtr(veh);
        turn[0] += right[0] * pitchDelta;
        turn[1] += right[1] * pitchDelta;
        turn[2] += right[2] * pitchDelta;
    }

    // CRITICAL: GTA SA m_aGears only has indices 0..5! Never write 6!
    inline void SetEngineGearSafe(void* veh, int g) {
        if (g < 1) g = 1;
        if (g > 5) g = 5;
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(veh) + OFF_CURRENT_GEAR) = static_cast<uint8_t>(g);
    }
}
