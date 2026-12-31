#include "game_hooks.h"
#include "hook_util.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <windows.h>

namespace s2ds {

namespace {

// ---- Verified RVAs for Atelier_Sophie_2.exe (SHA-256: 655cad6e671f0a2b...) ----
// High-level Sound Effect entry points (receive exact SE_ID 0..1750 at *(int32_t*)rcx)
constexpr uintptr_t RVA_GET_SOUND_MGR      = 0x34FFB0;
constexpr uintptr_t RVA_SEID_TO_KTSRID     = 0x3506F0;
constexpr uintptr_t RVA_PLAY_SE_2D         = 0x3541C0; // int(const SeParam2D* rcx)
constexpr uintptr_t RVA_PLAY_SE_3D         = 0x353900; // uint32_t(const SeParam3D* rcx)
constexpr uintptr_t RVA_PLAY_SE_EX         = 0x353BB0; // uint32_t(const SeParamEx* rcx, uint8_t rdx)
constexpr uintptr_t RVA_PTR_EX_SOUND_EFF   = 0x18EDB38;
constexpr uintptr_t RVA_PTR_SOUND_MGR      = 0x182C478;

// Camera Quake triggers
constexpr uintptr_t RVA_QUAKE_START_A      = 0x38AD50; // (this, id, type, float intensity)
constexpr uintptr_t RVA_QUAKE_START_B      = 0x38B0C0; // (this, id, type, float intensity)
constexpr uintptr_t RVA_QUAKE_START_C      = 0x38B1E0; // (this, id, type, float intensity, float p5)
constexpr uintptr_t RVA_QUAKE_SET_PRESET   = 0x38A5A0; // (this, id, float intensity)

// VTables in .rdata (zero code-byte patching!)
constexpr uintptr_t VT_EX_SOUND_EFFECT     = 0x11E9978; // slot 4 = Play(this, PlayParam*, outHandle*)
constexpr uintptr_t VT_KTGL_SOUND_DEVICE   = 0x142F3D0; // slot 109 (+0x368) = Low-level KTGL Play(this, KtglPlayParam*, outHandle*)
constexpr uintptr_t RVA_KTGL_SOUND_PLAY    = 0xB809A0;  // Verified expected entry at VT_KTGL_SOUND_DEVICE[109]
constexpr uintptr_t VT_GAMEMODE_BATTLE     = 0x103BB40; // slot 1 = Update(this, float dt)
constexpr uintptr_t VT_GAMEMODE_MIX        = 0xE12378;  // slot 1 = Update(this, float dt)
constexpr uintptr_t VT_MINIGAME_FISHING    = 0xD7EE10;  // slot 13 = Update(this, float dt)
constexpr uintptr_t VT_MINIGAME_AIMING     = 0xD7E6A8;  // slot 13 = Update(this, float dt)
constexpr uintptr_t VT_MINIGAME_CUTTING    = 0xD7EA40;  // slot 13 = Update(this, float dt)
constexpr uintptr_t VT_MINIGAME_GAUGE      = 0xD7F010;  // slot 13 = Update(this, float dt)
constexpr uintptr_t VT_FM_STATE_NORMAL     = 0x103AF90; // slot 4 = Update(this, float dt)
constexpr uintptr_t VT_FM_STATE_WEATHER_OP = 0xE12300;  // slot 4 = Update(this, float dt)
constexpr uintptr_t VT_FM_STATE_PHOTO_MODE = 0xE16D30;  // slot 4 = Update(this, float dt)
constexpr uintptr_t RVA_PHOTO_MODE_UPDATE  = 0x22E920;  // Verified expected entry at VT_FM_STATE_PHOTO_MODE[4]

// Verified decrypted prologue signatures (checked before patching!)
const uint8_t SIG_PLAY_SE_2D[10]   = {0x48, 0x89, 0x5C, 0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x50};
const uint8_t SIG_PLAY_SE_3D[10]   = {0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20};
const uint8_t SIG_PLAY_SE_EX[7]    = {0x48, 0x8B, 0xC4, 0x55, 0x53, 0x56, 0x57};
const uint8_t SIG_QUAKE_A[10]      = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18};
const uint8_t SIG_QUAKE_B[10]      = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18};
const uint8_t SIG_QUAKE_C[10]      = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10};
const uint8_t SIG_QUAKE_PRESET[10] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10};

HapticsEngine* g_eng = nullptr;
uintptr_t g_base = 0;

// Inline hooks
InlineHook g_hkPlaySe2D;
InlineHook g_hkPlaySe3D;
InlineHook g_hkPlaySeEx;
InlineHook g_hkQuakeA;
InlineHook g_hkQuakeB;
InlineHook g_hkQuakeC;
InlineHook g_hkQuakePreset;

// VTable hooks
VTablePatch g_vtExSoundEffectPlay;
VTablePatch g_vtKtglSoundPlay;
VTablePatch g_vtBattleUpdate;
VTablePatch g_vtMixUpdate;
VTablePatch g_vtFishingUpdate;
VTablePatch g_vtAimingUpdate;
VTablePatch g_vtCuttingUpdate;
VTablePatch g_vtGaugeUpdate;
VTablePatch g_vtFieldNormalUpdate;
VTablePatch g_vtWeatherOpUpdate;
VTablePatch g_vtPhotoModeUpdate;

// Original function pointers
using FnGetSoundMgr   = void*(__fastcall*)();
using FnSeIdToKtsrId  = uint32_t(__fastcall*)(void* sm, int seId);
using FnPlaySe2D      = int(__fastcall*)(const void* param);
using FnPlaySe3D      = uint32_t(__fastcall*)(const void* param);
using FnPlaySeEx      = uint32_t(__fastcall*)(const void* param, uint8_t flag);
using FnExSePlay      = uint8_t(__fastcall*)(void* self, const void* playParam, void* outHandle);
using FnKtglSoundPlay = int32_t(__fastcall*)(void* self, const void* playParam, uint32_t* outHandle);
using FnQuake4        = void(__fastcall*)(void* self, int id, int type, float intensity);
using FnQuake5        = void(__fastcall*)(void* self, int id, int type, float intensity, float p5);
using FnQuakePreset   = void(__fastcall*)(void* self, int id, float intensity);
using FnUpdateBool    = uint8_t(__fastcall*)(void* self, float dt);
using FnUpdateVoid    = void(__fastcall*)(void* self, float dt);

FnPlaySe2D    origPlaySe2D = nullptr;
FnPlaySe3D    origPlaySe3D = nullptr;
FnPlaySeEx      origPlaySeEx = nullptr;
FnExSePlay      origExSePlay = nullptr;
FnKtglSoundPlay origKtglSoundPlay = nullptr;
FnQuake4        origQuakeA = nullptr;
FnQuake4      origQuakeB = nullptr;
FnQuake5      origQuakeC = nullptr;
FnQuakePreset origQuakePreset = nullptr;

FnUpdateBool  origBattleUpdate = nullptr;
FnUpdateBool  origMixUpdate = nullptr;
FnUpdateVoid  origFishingUpdate = nullptr;
FnUpdateVoid  origAimingUpdate = nullptr;
FnUpdateVoid  origCuttingUpdate = nullptr;
FnUpdateVoid  origGaugeUpdate = nullptr;
FnUpdateBool  origFieldNormalUpdate = nullptr;
FnUpdateBool  origWeatherOpUpdate = nullptr;
FnUpdateBool  origPhotoModeUpdate = nullptr;

// Thread-local reentrancy guard so PlaySe2D/3D/Ex doesn't double-fire inside EXSoundEffect::Play
thread_local int tls_highLevelSeDepth = 0;

// Reverse map: KTSR cue ID -> SE_ID (0..1750) for direct EXSoundEffect callers (footsteps, motion sounds, etc.)
std::mutex g_revMapMtx;
std::unordered_map<uint32_t, int> g_ktsrToSeId;
std::atomic<bool> g_revMapBuilt{false};

// Mode heartbeat timestamps (ms) + lightweight mode arbitration thread
static constexpr int MODE_SLOT_COUNT = 13;
std::atomic<uint64_t> g_modeHeartbeat[MODE_SLOT_COUNT]{};
std::atomic<bool> g_modeWatchRunning{false};
std::thread g_modeWatchThread;

static uint64_t steadyNowMs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

static void EnsureReverseKtsrMap() {
    if (g_revMapBuilt.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lk(g_revMapMtx);
    if (g_revMapBuilt.load()) return;

    void* sm = *reinterpret_cast<void**>(g_base + RVA_PTR_SOUND_MGR);
    if (!sm) return;

    auto fnConv = reinterpret_cast<FnSeIdToKtsrId>(g_base + RVA_SEID_TO_KTSRID);
    g_ktsrToSeId.reserve(SE_TABLE_COUNT * 2);
    for (int id = 0; id < SE_TABLE_COUNT; ++id) {
        if (!kSeCatalog[id].name || std::strstr(kSeCatalog[id].name, "DUMMY") != nullptr) continue;
        uint32_t ktsrId = fnConv(sm, id);
        if (ktsrId != 0 && g_ktsrToSeId.find(ktsrId) == g_ktsrToSeId.end()) {
            g_ktsrToSeId[ktsrId] = id;
        }
    }
    if (g_ktsrToSeId.size() >= 100) {
        g_revMapBuilt.store(true, std::memory_order_release);
    }
}

static float sanitizeVol(float v) {
    if (!std::isfinite(v) || v <= 0.01f || v > 4.0f) return 1.0f;
    return std::clamp(v, 0.15f, 1.35f);
}

static float compensateSeMasterVol(float rawVol) {
    if (!std::isfinite(rawVol) || rawVol <= 0.001f || rawVol > 8.0f) return 1.0f;
    float vol = rawVol;
    void* exSe = *reinterpret_cast<void**>(g_base + RVA_PTR_EX_SOUND_EFF);
    if (exSe) {
        float seMaster = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(exSe) + 0x848);
        if (std::isfinite(seMaster) && seMaster >= 0.05f && seMaster <= 2.0f) {
            vol = rawVol / seMaster;
        }
    }
    return std::clamp(vol, 0.40f, 1.25f);
}

// ---- Detours ----

int __fastcall DetourPlaySe2D(const void* param) {
    ++tls_highLevelSeDepth;
    if (param && g_eng) {
        int seId = *reinterpret_cast<const int32_t*>(param);
        float vol = sanitizeVol(*reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(param) + 0x04));
        if (seId >= 0 && seId < SE_TABLE_COUNT) {
            g_eng->OnSoundEvent(seId, vol, 0.0f);
        }
    }
    int ret = origPlaySe2D(param);
    --tls_highLevelSeDepth;
    return ret;
}

uint32_t __fastcall DetourPlaySe3D(const void* param) {
    ++tls_highLevelSeDepth;
    if (param && g_eng) {
        int seId = *reinterpret_cast<const int32_t*>(param);
        float vol = sanitizeVol(*reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(param) + 0x04));
        if (seId >= 0 && seId < SE_TABLE_COUNT) {
            g_eng->OnSoundEvent(seId, vol, 0.0f);
        }
    }
    uint32_t ret = origPlaySe3D(param);
    --tls_highLevelSeDepth;
    return ret;
}

uint32_t __fastcall DetourPlaySeEx(const void* param, uint8_t flag) {
    ++tls_highLevelSeDepth;
    if (param && g_eng) {
        int seId = *reinterpret_cast<const int32_t*>(param);
        if (seId >= 0 && seId < SE_TABLE_COUNT) {
            g_eng->OnSoundEvent(seId, 1.0f, 0.0f);
        }
    }
    uint32_t ret = origPlaySeEx(param, flag);
    --tls_highLevelSeDepth;
    return ret;
}

uint8_t __fastcall DetourExSoundEffectPlay(void* self, const void* playParam, void* outHandle) {
    ++tls_highLevelSeDepth;
    if (tls_highLevelSeDepth == 1 && playParam && g_eng) {
        if (!g_revMapBuilt.load(std::memory_order_acquire)) {
            EnsureReverseKtsrMap();
        }
        if (g_revMapBuilt.load(std::memory_order_acquire)) {
            uint32_t ktsrId = *reinterpret_cast<const uint32_t*>(playParam);
            auto it = g_ktsrToSeId.find(ktsrId);
            if (it != g_ktsrToSeId.end()) {
                float rawVol = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(playParam) + 0x14);
                if (std::isfinite(rawVol) && rawVol > 0.001f) {
                    g_eng->OnSoundEvent(it->second, compensateSeMasterVol(rawVol), 0.0f);
                }
            }
        }
    }
    uint8_t ret = origExSePlay(self, playParam, outHandle);
    --tls_highLevelSeDepth;
    return ret;
}

// Low-level KTGL SoundDevice::Play catch-all (slot 109 / +0x368).
// Captures CMotionSoundFootstepGenerator (all terrain footsteps + rain steps!), SwingGenerator & ShakeGenerator
// which bypass EXSoundEffect entirely. Filtered strictly through Bank-0 SE reverse map (zero BGM/Voice leakage).
int32_t __fastcall DetourKtglSoundPlay(void* self, const void* playParam, uint32_t* outHandle) {
    if (tls_highLevelSeDepth == 0 && playParam && g_eng) {
        if (!g_revMapBuilt.load(std::memory_order_acquire)) {
            EnsureReverseKtsrMap();
        }
        if (g_revMapBuilt.load(std::memory_order_acquire)) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(playParam);
            uint32_t ktsrId = *reinterpret_cast<const uint32_t*>(p + 0x04);
            auto it = g_ktsrToSeId.find(ktsrId);
            if (it != g_ktsrToSeId.end()) {
                float rawVol = *reinterpret_cast<const float*>(p + 0x10);
                if (std::isfinite(rawVol) && rawVol > 0.001f) {
                    g_eng->OnSoundEvent(it->second, compensateSeMasterVol(rawVol), 0.0f);
                }
            }
        }
    }
    return origKtglSoundPlay(self, playParam, outHandle);
}

static void reportQuake(float rawIntensity, float dur = 0.28f) {
    if (!g_eng || !std::isfinite(rawIntensity)) return;
    float amp = std::abs(rawIntensity);
    if (amp <= 0.001f) return;
    // Normalize game camera shake units (typically 0.05..2.0+) smoothly into 0.2..1.0
    float norm = std::clamp(amp > 1.5f ? (amp / 5.0f) : amp, 0.22f, 1.0f);
    g_eng->OnCameraQuake(norm, dur);
}

void __fastcall DetourQuakeA(void* self, int id, int type, float intensity) {
    reportQuake(intensity, 0.26f);
    origQuakeA(self, id, type, intensity);
}

void __fastcall DetourQuakeB(void* self, int id, int type, float intensity) {
    reportQuake(intensity, 0.28f);
    origQuakeB(self, id, type, intensity);
}

void __fastcall DetourQuakeC(void* self, int id, int type, float intensity, float p5) {
    reportQuake(intensity, 0.34f);
    origQuakeC(self, id, type, intensity, p5);
}

void __fastcall DetourQuakePreset(void* self, int id, float intensity) {
    reportQuake(intensity > 0.001f ? intensity : 0.65f, 0.35f);
    origQuakePreset(self, id, intensity);
}

// Pure VTable Heartbeat Detours (ultra-lightweight!)
uint8_t __fastcall DetourBattleUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::Battle)].store(steadyNowMs(), std::memory_order_relaxed);
    return origBattleUpdate(self, dt);
}
uint8_t __fastcall DetourMixUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::AlchemyMix)].store(steadyNowMs(), std::memory_order_relaxed);
    return origMixUpdate(self, dt);
}
void __fastcall DetourFishingUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::Fishing)].store(steadyNowMs(), std::memory_order_relaxed);
    origFishingUpdate(self, dt);
}
void __fastcall DetourAimingUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::Slingshot)].store(steadyNowMs(), std::memory_order_relaxed);
    origAimingUpdate(self, dt);
}
void __fastcall DetourCuttingUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::Sickle)].store(steadyNowMs(), std::memory_order_relaxed);
    origCuttingUpdate(self, dt);
}
void __fastcall DetourGaugeUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::Hammer)].store(steadyNowMs(), std::memory_order_relaxed);
    origGaugeUpdate(self, dt);
}
uint8_t __fastcall DetourFieldNormalUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::Field)].store(steadyNowMs(), std::memory_order_relaxed);
    return origFieldNormalUpdate(self, dt);
}
uint8_t __fastcall DetourWeatherOpUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::WeatherOp)].store(steadyNowMs(), std::memory_order_relaxed);
    return origWeatherOpUpdate(self, dt);
}
uint8_t __fastcall DetourPhotoModeUpdate(void* self, float dt) {
    g_modeHeartbeat[int(GameMode::PhotoMode)].store(steadyNowMs(), std::memory_order_relaxed);
    return origPhotoModeUpdate(self, dt);
}

void ModeArbitratorLoop() {
    constexpr uint64_t ACTIVE_WINDOW_MS = 220;
    while (g_modeWatchRunning.load()) {
        uint64_t t = steadyNowMs();
        auto active = [&](GameMode m) {
            uint64_t last = g_modeHeartbeat[int(m)].load(std::memory_order_relaxed);
            return last != 0 && (t - last) < ACTIVE_WINDOW_MS;
        };

        // Highest-priority context wins (Minigames & WeatherOp override Field!)
        GameMode resolved = GameMode::Title;
        if (active(GameMode::Fishing))        resolved = GameMode::Fishing;
        else if (active(GameMode::Slingshot)) resolved = GameMode::Slingshot;
        else if (active(GameMode::Sickle))    resolved = GameMode::Sickle;
        else if (active(GameMode::Hammer))    resolved = GameMode::Hammer;
        else if (active(GameMode::WeatherOp)) resolved = GameMode::WeatherOp;
        else if (active(GameMode::PhotoMode)) resolved = GameMode::PhotoMode;
        else if (active(GameMode::Battle))    resolved = GameMode::Battle;
        else if (active(GameMode::AlchemyMix))resolved = GameMode::AlchemyMix;
        else if (active(GameMode::Field))     resolved = GameMode::Field;
        else                                  resolved = GameMode::Menu;

        if (g_eng) {
            g_eng->OnModeChanged(resolved);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

} // namespace

void InstallGameHooks(HapticsEngine& engine, std::atomic<bool>& shuttingDown) {
    g_eng = &engine;
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!g_base) return;

    // Safely wait for SteamStub to finish decrypting .text AND sound singletons to initialize
    for (int waitIter = 0; waitIter < 600 && !shuttingDown.load(); ++waitIter) {
        const uint8_t* probe = reinterpret_cast<const uint8_t*>(g_base + RVA_PLAY_SE_2D);
        if (std::memcmp(probe, SIG_PLAY_SE_2D, sizeof(SIG_PLAY_SE_2D)) == 0) {
            void* pSe = *reinterpret_cast<void**>(g_base + RVA_PTR_EX_SOUND_EFF);
            if (pSe != nullptr) {
                break;
            }
        }
        Sleep(50);
    }

    if (shuttingDown.load()) return;

    int hooksOk = 0;

    // 1. High-level SE_ID Play hooks (2D / 3D / Ex)
    if (g_hkPlaySe2D.Install(g_base + RVA_PLAY_SE_2D, SIG_PLAY_SE_2D, sizeof(SIG_PLAY_SE_2D), 10,
                             reinterpret_cast<void*>(&DetourPlaySe2D), reinterpret_cast<void**>(&origPlaySe2D)))
        ++hooksOk;

    if (g_hkPlaySe3D.Install(g_base + RVA_PLAY_SE_3D, SIG_PLAY_SE_3D, sizeof(SIG_PLAY_SE_3D), 10,
                             reinterpret_cast<void*>(&DetourPlaySe3D), reinterpret_cast<void**>(&origPlaySe3D)))
        ++hooksOk;

    if (g_hkPlaySeEx.Install(g_base + RVA_PLAY_SE_EX, SIG_PLAY_SE_EX, sizeof(SIG_PLAY_SE_EX), 7,
                             reinterpret_cast<void*>(&DetourPlaySeEx), reinterpret_cast<void**>(&origPlaySeEx)))
        ++hooksOk;

    // 2. EXSoundEffect VTable slot 4 + KTGL SoundDevice VTable slot 109 catch-all
    //    (Captures CMotionSoundFootstepGenerator terrain footsteps, swings & motion sounds, strictly isolated from BGM/Voice!)
    if (g_vtExSoundEffectPlay.Install(g_base, VT_EX_SOUND_EFFECT, 4,
                                      reinterpret_cast<void*>(&DetourExSoundEffectPlay),
                                      reinterpret_cast<void**>(&origExSePlay)))
        ++hooksOk;

    void** ktglSlot = reinterpret_cast<void**>(g_base + VT_KTGL_SOUND_DEVICE + 109 * sizeof(void*));
    if (*ktglSlot == reinterpret_cast<void*>(g_base + RVA_KTGL_SOUND_PLAY)) {
        if (g_vtKtglSoundPlay.Install(g_base, VT_KTGL_SOUND_DEVICE, 109,
                                      reinterpret_cast<void*>(&DetourKtglSoundPlay),
                                      reinterpret_cast<void**>(&origKtglSoundPlay)))
            ++hooksOk;
    }

    // 3. Camera Quake hooks
    if (g_hkQuakeA.Install(g_base + RVA_QUAKE_START_A, SIG_QUAKE_A, sizeof(SIG_QUAKE_A), 10,
                           reinterpret_cast<void*>(&DetourQuakeA), reinterpret_cast<void**>(&origQuakeA)))
        ++hooksOk;
    if (g_hkQuakeB.Install(g_base + RVA_QUAKE_START_B, SIG_QUAKE_B, sizeof(SIG_QUAKE_B), 10,
                           reinterpret_cast<void*>(&DetourQuakeB), reinterpret_cast<void**>(&origQuakeB)))
        ++hooksOk;
    if (g_hkQuakeC.Install(g_base + RVA_QUAKE_START_C, SIG_QUAKE_C, sizeof(SIG_QUAKE_C), 10,
                           reinterpret_cast<void*>(&DetourQuakeC), reinterpret_cast<void**>(&origQuakeC)))
        ++hooksOk;
    if (g_hkQuakePreset.Install(g_base + RVA_QUAKE_SET_PRESET, SIG_QUAKE_PRESET, sizeof(SIG_QUAKE_PRESET), 10,
                                reinterpret_cast<void*>(&DetourQuakePreset), reinterpret_cast<void**>(&origQuakePreset)))
        ++hooksOk;

    // 4. GameMode & Gathering Minigame pure VTable heartbeats
    if (g_vtBattleUpdate.Install(g_base, VT_GAMEMODE_BATTLE, 1, reinterpret_cast<void*>(&DetourBattleUpdate), reinterpret_cast<void**>(&origBattleUpdate))) ++hooksOk;
    if (g_vtMixUpdate.Install(g_base, VT_GAMEMODE_MIX, 1, reinterpret_cast<void*>(&DetourMixUpdate), reinterpret_cast<void**>(&origMixUpdate))) ++hooksOk;
    if (g_vtFishingUpdate.Install(g_base, VT_MINIGAME_FISHING, 13, reinterpret_cast<void*>(&DetourFishingUpdate), reinterpret_cast<void**>(&origFishingUpdate))) ++hooksOk;
    if (g_vtAimingUpdate.Install(g_base, VT_MINIGAME_AIMING, 13, reinterpret_cast<void*>(&DetourAimingUpdate), reinterpret_cast<void**>(&origAimingUpdate))) ++hooksOk;
    if (g_vtCuttingUpdate.Install(g_base, VT_MINIGAME_CUTTING, 13, reinterpret_cast<void*>(&DetourCuttingUpdate), reinterpret_cast<void**>(&origCuttingUpdate))) ++hooksOk;
    if (g_vtGaugeUpdate.Install(g_base, VT_MINIGAME_GAUGE, 13, reinterpret_cast<void*>(&DetourGaugeUpdate), reinterpret_cast<void**>(&origGaugeUpdate))) ++hooksOk;
    if (g_vtFieldNormalUpdate.Install(g_base, VT_FM_STATE_NORMAL, 4, reinterpret_cast<void*>(&DetourFieldNormalUpdate), reinterpret_cast<void**>(&origFieldNormalUpdate))) ++hooksOk;
    if (g_vtWeatherOpUpdate.Install(g_base, VT_FM_STATE_WEATHER_OP, 4, reinterpret_cast<void*>(&DetourWeatherOpUpdate), reinterpret_cast<void**>(&origWeatherOpUpdate))) ++hooksOk;

    void** photoSlot = reinterpret_cast<void**>(g_base + VT_FM_STATE_PHOTO_MODE + 4 * sizeof(void*));
    if (*photoSlot == reinterpret_cast<void*>(g_base + RVA_PHOTO_MODE_UPDATE)) {
        if (g_vtPhotoModeUpdate.Install(g_base, VT_FM_STATE_PHOTO_MODE, 4,
                                        reinterpret_cast<void*>(&DetourPhotoModeUpdate),
                                        reinterpret_cast<void**>(&origPhotoModeUpdate)))
            ++hooksOk;
    }

    engine.SetHooksActive(hooksOk >= 4);

    if (hooksOk > 0) {
        g_modeWatchRunning.store(true);
        g_modeWatchThread = std::thread(ModeArbitratorLoop);
    }
}

void UninstallGameHooks() {
    g_modeWatchRunning.store(false);
    if (g_modeWatchThread.joinable()) g_modeWatchThread.join();

    g_vtPhotoModeUpdate.Uninstall();
    g_vtWeatherOpUpdate.Uninstall();
    g_vtFieldNormalUpdate.Uninstall();
    g_vtGaugeUpdate.Uninstall();
    g_vtCuttingUpdate.Uninstall();
    g_vtAimingUpdate.Uninstall();
    g_vtFishingUpdate.Uninstall();
    g_vtMixUpdate.Uninstall();
    g_vtBattleUpdate.Uninstall();
    g_vtKtglSoundPlay.Uninstall();
    g_vtExSoundEffectPlay.Uninstall();

    g_hkQuakePreset.Uninstall();
    g_hkQuakeC.Uninstall();
    g_hkQuakeB.Uninstall();
    g_hkQuakeA.Uninstall();
    g_hkPlaySeEx.Uninstall();
    g_hkPlaySe3D.Uninstall();
    g_hkPlaySe2D.Uninstall();

    if (g_eng) g_eng->SetHooksActive(false);
}

} // namespace s2ds
