#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <mutex>
#include "se_catalog.h"

namespace s2ds {

struct SeOverride {
    bool enabled = true;
    HapticPreset preset = HP_NONE;
    float gain = 1.0f;
};

struct Config {
    bool enabled = true;
    bool preferUsbHdAudio = true;     // True 4ch 48kHz WASAPI HD Haptics on USB; auto BT/HID fallback
    bool suppressNativeXInputRumble = true; // Upgrade game's XInputSetState into HD Haptics without conflict
    bool enableCameraQuake = true;
    bool enableAdaptiveTriggers = true;
    bool enableLightbar = true;
    bool enableSpeaker = true;        // PS5 DualSense built-in controller speaker chimes (USB Ch 0/1)
    bool enableWeatherAmbience = true;
    bool enableStereoFootsteps = true;
    bool debugLogEvents = false;

    float masterGain = 0.85f;
    float triggerStrength = 0.80f;    // 0.0 .. 1.0 global adaptive trigger force scale
    float lightbarBrightness = 0.85f; // 0.0 .. 1.0
    float speakerVolume = 0.65f;      // 0.0 .. 1.0 (DualSense onboard speaker)
    float cameraQuakeGain = 0.75f;
    float nativeRumbleGain = 0.70f;

    // Per-category enabled & gain (indexed by EventCategory 0..CAT_COUNT-1)
    bool categoryEnabled[CAT_COUNT] = {
        false, // CAT_NONE
        true,  // CAT_COMBAT_HIT
        true,  // CAT_COMBAT_SKILL
        true,  // CAT_ALCHEMY
        true,  // CAT_GATHERING
        true,  // CAT_FOOTSTEP
        true,  // CAT_WEATHER
        true,  // CAT_UI
        true   // CAT_EVENT
    };

    float categoryGain[CAT_COUNT] = {
        0.00f, // CAT_NONE
        1.00f, // CAT_COMBAT_HIT
        1.00f, // CAT_COMBAT_SKILL
        0.95f, // CAT_ALCHEMY
        0.90f, // CAT_GATHERING
        0.50f, // CAT_FOOTSTEP (crisp subtle terrain micro-haptics, ~1/3 of swings)
        0.65f, // CAT_WEATHER
        0.45f, // CAT_UI (crisp whisper-light clicks)
        0.90f  // CAT_EVENT
    };

    // Context-specific adaptive trigger toggles (strictly aligned with official Steam/PS4 controls!)
    bool triggerFieldCameraZoom = false;   // Field L2/R2 symmetric camera zoom resistance (Off by default)
    bool triggerPhotoZoom = true;          // PhotoMode L2/R2 symmetric DSLR zoom-ring resistance
    bool triggerAlchemyDetent = true;      // AlchemyMix L2/R2 symmetric click detent (guards R2 Auto-Add)
    bool triggerBattleDualTrigger = true;  // Battle 4A: L2 Dual Trigger safety detent (R2 always Off)
    bool triggerBattleDgOnly = false;      // Battle 4A sub-option: arm L2 only once DG hits 100%
    bool triggerCustomMinigameR2 = false;  // Optional: for custom Steam Input layouts mapping gathering to R2

    // Lightbar customization
    bool lightbarDynamic = true;
    uint8_t customLightbarR = 90;
    uint8_t customLightbarG = 180;
    uint8_t customLightbarB = 255;

    // Custom per-SE_ID overrides
    std::unordered_map<int, SeOverride> seOverrides;
};

class ConfigStore {
public:
    Config Get() const;
    void Set(const Config& cfg);
    void SetOverride(int seId, const SeOverride& ov);
    void ClearOverride(int seId);

    bool LoadFromFile(const std::wstring& path);
    bool SaveToFile(const std::wstring& path) const;
    std::string ToJson() const;
    bool ApplyJsonPatch(const std::string& json);

    std::wstring GetPath() const;
    void SetPath(const std::wstring& path);

private:
    mutable std::mutex mtx_;
    Config cfg_;
    std::wstring path_;
};

} // namespace s2ds
