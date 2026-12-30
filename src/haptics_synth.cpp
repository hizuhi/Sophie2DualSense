#include "haptics_synth.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

namespace s2ds {

static constexpr float kPi = 3.14159265358979323846f;
static constexpr float kTwoPi = 6.28318530717958647692f;

static inline float fastRand(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return float(int32_t(s)) * (1.0f / 2147483648.0f);
}

static inline float softClip(float x) {
    // Smooth saturator preserving tactile punch without harsh square clipping
    return std::tanh(x * 1.15f);
}

static inline float envAD(float t, float atk, float dur, float powExp = 2.0f) {
    if (t < 0.0f || t >= dur) return 0.0f;
    if (t < atk && atk > 1e-5f) return t / atk;
    float rel = (t - atk) / std::max(1e-5f, dur - atk);
    float inv = std::max(0.0f, 1.0f - rel);
    return std::pow(inv, powExp);
}

static bool wcontainsCI(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    auto it = std::search(
        hay.begin(), hay.end(), needle.begin(), needle.end(),
        [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); }
    );
    return it != hay.end();
}

HapticsSynth::HapticsSynth() = default;
HapticsSynth::~HapticsSynth() { Stop(); }

void HapticsSynth::Start() {
    if (running_.exchange(true)) return;
    audioThread_ = std::thread(&HapticsSynth::AudioLoop, this);
}

void HapticsSynth::Stop() {
    if (!running_.exchange(false)) return;
    if (audioThread_.joinable()) audioThread_.join();
}

void HapticsSynth::SetPreferUsbHdAudio(bool prefer) {
    preferUsbHdAudio_.store(prefer);
}

void HapticsSynth::SetMasterGain(float gain) {
    masterGain_.store(std::clamp(gain, 0.0f, 2.0f));
}

void HapticsSynth::SetSpeakerGain(float gain) {
    speakerGain_.store(std::clamp(gain, 0.0f, 1.5f));
}

void HapticsSynth::SetRainAmbience(float intensity) {
    rainIntensity_.store(std::clamp(intensity, 0.0f, 1.0f));
}

void HapticsSynth::SetNativeRumble(float leftLow, float rightHigh, float gain) {
    nativeL_.store(std::clamp(leftLow, 0.0f, 1.0f));
    nativeR_.store(std::clamp(rightHigh, 0.0f, 1.0f));
    nativeGain_.store(std::clamp(gain, 0.0f, 2.0f));
}

void HapticsSynth::AddCameraQuake(float intensity, float durationSec) {
    std::lock_guard<std::mutex> lk(voiceMtx_);
    quakeAmp_ = std::max(quakeAmp_, std::clamp(intensity, 0.0f, 1.2f));
    quakeRemain_ = std::max(quakeRemain_, std::clamp(durationSec, 0.05f, 3.0f));
}

std::wstring HapticsSynth::GetEndpointName() const {
    std::lock_guard<std::mutex> lk(epMtx_);
    return endpointName_;
}

void HapticsSynth::GetEnvelopes(float& outLeft, float& outRight, float& outLowBand, float& outHighBand) const {
    outLeft = envLeft_.load();
    outRight = envRight_.load();
    outLowBand = envLow_.load();
    outHighBand = envHigh_.load();
}

float HapticsSynth::PresetDuration(HapticPreset p) {
    switch (p) {
        case HP_UI_CLICK: return 0.022f;
        case HP_UI_CANCEL: return 0.038f;
        case HP_UI_CONFIRM: return 0.065f;
        case HP_UI_QUEST: return 0.340f;

        case HP_FOOT_GRASS: return 0.050f;
        case HP_FOOT_STONE: return 0.042f;
        case HP_FOOT_WATER: return 0.078f;
        case HP_FOOT_WOOD: return 0.052f;
        case HP_FOOT_SNOW: return 0.062f;
        case HP_FOOT_SAND: return 0.056f;
        case HP_FOOT_METAL: return 0.058f;
        case HP_FOOT_SLIDE: return 0.145f;

        case HP_JUMP: return 0.085f;
        case HP_LAND: return 0.105f;
        case HP_SWING_LIGHT: return 0.110f;
        case HP_SWING_HEAVY: return 0.175f;

        case HP_GATHER_SOFT: return 0.095f;
        case HP_GATHER_ROCK: return 0.175f;
        case HP_GATHER_CRYSTAL: return 0.230f;
        case HP_GATHER_WOOD: return 0.135f;
        case HP_GATHER_WATER: return 0.170f;
        case HP_GATHER_TREASURE: return 0.360f;

        case HP_SLINGSHOT_PULL: return 0.130f;
        case HP_SLINGSHOT_FIRE: return 0.120f;
        case HP_FISHING_CAST: return 0.160f;
        case HP_FISHING_BITE: return 0.220f;
        case HP_FISHING_REEL: return 0.150f;

        case HP_MIX_PUT: return 0.085f;
        case HP_MIX_ROTATE: return 0.026f;
        case HP_MIX_LINK: return 0.240f;
        case HP_MIX_LVUP: return 0.300f;
        case HP_MIX_POT_STIR: return 0.420f;
        case HP_MIX_COOP: return 0.360f;
        case HP_MIX_COMPLETE: return 0.520f;
        case HP_MIX_GREAT_SUCCESS: return 0.720f;

        case HP_HIT_LIGHT: return 0.095f;
        case HP_HIT_MEDIUM: return 0.145f;
        case HP_HIT_HEAVY: return 0.230f;
        case HP_HIT_CRITICAL: return 0.310f;
        case HP_GUARD_BLOCK: return 0.190f;
        case HP_SUPPORT_GUARD: return 0.260f;

        case HP_EXPLOSION_MED: return 0.340f;
        case HP_EXPLOSION_BIG: return 0.580f;

        case HP_MAGIC_FIRE: return 0.380f;
        case HP_MAGIC_ICE: return 0.320f;
        case HP_MAGIC_THUNDER: return 0.360f;
        case HP_MAGIC_WIND: return 0.400f;
        case HP_MAGIC_HEAL: return 0.420f;
        case HP_MAGIC_BUFF: return 0.280f;
        case HP_MAGIC_DEBUFF: return 0.260f;
        case HP_MAGIC_CHARGE: return 0.350f;

        case HP_AURA_DEPLOY: return 0.300f;
        case HP_AURA_BREAK: return 0.480f;

        case HP_TWIN_ACTION: return 0.380f;
        case HP_DUAL_TRIGGER_CHARGE: return 0.460f;
        case HP_DUAL_TRIGGER_CLIMAX: return 0.780f;
        case HP_HIGH_FIVE: return 0.180f;

        case HP_WEATHER_RAIN_SOFT: return 0.040f;
        case HP_WEATHER_RAIN_HEAVY: return 0.060f;
        case HP_WEATHER_THUNDER: return 0.850f;
        case HP_WEATHER_SWITCH: return 0.560f;

        case HP_EARTHQUAKE: return 0.900f;
        case HP_BATTLE_START: return 0.320f;
        case HP_LEVEL_UP: return 0.540f;
        default: return 0.080f;
    }
}

void HapticsSynth::TriggerPreset(HapticPreset preset, float gain, float pan) {
    if (preset == HP_NONE || preset >= HP_COUNT || gain <= 0.005f) return;
    std::lock_guard<std::mutex> lk(voiceMtx_);

    // Find an inactive voice or steal the oldest voice
    int slot = -1;
    float maxProgress = -1.0f;
    int oldestSlot = 0;
    for (int i = 0; i < MAX_VOICES; ++i) {
        if (!voices_[i].active) {
            slot = i;
            break;
        }
        float prog = voices_[i].elapsed / std::max(0.01f, voices_[i].duration);
        if (prog > maxProgress) {
            maxProgress = prog;
            oldestSlot = i;
        }
    }
    if (slot < 0) slot = oldestSlot;

    Voice& v = voices_[slot];
    v.active = true;
    v.preset = preset;
    v.gain = std::clamp(gain, 0.0f, 1.5f);
    v.pan = std::clamp(pan, -1.0f, 1.0f);
    v.elapsed = 0.0f;
    v.duration = PresetDuration(preset);
    v.phase1 = 0.0f;
    v.phase2 = 0.0f;
    v.lpState = 0.0f;
    v.hpState = 0.0f;
    v.rng = 0x9E3779B9u ^ (++voiceCounter_ * 2654435761u);
}

float HapticsSynth::SpeakerPresetDuration(HapticPreset p) {
    switch (p) {
        case HP_UI_CONFIRM: return 0.095f;
        case HP_UI_QUEST: return 0.300f;
        case HP_GATHER_CRYSTAL: return 0.220f;
        case HP_GATHER_TREASURE: return 0.360f;
        case HP_SLINGSHOT_PULL: return 0.100f;
        case HP_SLINGSHOT_FIRE: return 0.105f;
        case HP_FISHING_CAST: return 0.130f;
        case HP_FISHING_BITE: return 0.185f;
        case HP_MIX_PUT: return 0.075f;
        case HP_MIX_ROTATE: return 0.028f;
        case HP_MIX_LINK: return 0.200f;
        case HP_MIX_LVUP: return 0.260f;
        case HP_MIX_COOP: return 0.320f;
        case HP_MIX_COMPLETE: return 0.440f;
        case HP_MIX_GREAT_SUCCESS: return 0.580f;
        case HP_HIT_CRITICAL: return 0.145f;
        case HP_GUARD_BLOCK: return 0.155f;
        case HP_SUPPORT_GUARD: return 0.185f;
        case HP_MAGIC_ICE: return 0.240f;
        case HP_MAGIC_THUNDER: return 0.210f;
        case HP_MAGIC_HEAL: return 0.340f;
        case HP_AURA_BREAK: return 0.350f;
        case HP_TWIN_ACTION: return 0.300f;
        case HP_DUAL_TRIGGER_CLIMAX: return 0.450f;
        case HP_HIGH_FIVE: return 0.120f;
        case HP_WEATHER_SWITCH: return 0.460f;
        case HP_LEVEL_UP: return 0.480f;
        default: return 0.0f; // Footsteps, generic swings, low rumbles stay silent on onboard speaker!
    }
}

void HapticsSynth::TriggerSpeakerPreset(HapticPreset preset, float gain) {
    float dur = SpeakerPresetDuration(preset);
    if (dur <= 0.0f || gain <= 0.01f || speakerGain_.load() <= 0.01f) return;
    std::lock_guard<std::mutex> lk(voiceMtx_);

    int slot = -1;
    float maxProg = -1.0f;
    int oldest = 0;
    for (int i = 0; i < MAX_SPK_VOICES; ++i) {
        if (!spkVoices_[i].active) { slot = i; break; }
        float pr = spkVoices_[i].elapsed / std::max(0.01f, spkVoices_[i].duration);
        if (pr > maxProg) { maxProg = pr; oldest = i; }
    }
    if (slot < 0) slot = oldest;

    Voice& v = spkVoices_[slot];
    v.active = true;
    v.preset = preset;
    v.gain = std::clamp(gain, 0.0f, 1.3f);
    v.pan = 0.0f;
    v.elapsed = 0.0f;
    v.duration = dur;
    v.phase1 = 0.0f;
    v.phase2 = 0.0f;
    v.lpState = 0.0f;
    v.hpState = 0.0f;
    v.rng = 0x517CC1B7u ^ (++voiceCounter_ * 2246822519u);
}

float HapticsSynth::RenderSpeakerSample(Voice& v, float dt) {
    float t = v.elapsed;
    float d = v.duration;
    float u = std::clamp(t / std::max(1e-5f, d), 0.0f, 1.0f);
    float s = 0.0f;

    auto osc = [](float& ph, float hz, float dt_) {
        ph += kTwoPi * hz * dt_;
        if (ph > kTwoPi) ph -= kTwoPi;
        return std::sin(ph);
    };
    auto chime = [](float t_, float hz) {
        return std::sin(kTwoPi * hz * t_) * 0.72f + std::sin(kTwoPi * hz * 2.0f * t_) * 0.22f;
    };
    auto bpNoise = [&](float loHz, float hiHz) {
        float n = fastRand(v.rng);
        float aHi = std::clamp(kTwoPi * hiHz * dt, 0.01f, 0.9f);
        float aLo = std::clamp(kTwoPi * loHz * dt, 0.005f, 0.5f);
        v.lpState += aHi * (n - v.lpState);
        v.hpState += aLo * (v.lpState - v.hpState);
        return v.lpState - v.hpState;
    };

    switch (v.preset) {
        case HP_UI_CONFIRM: {
            float e1 = envAD(t, 0.002f, 0.042f, 2.2f);
            float e2 = envAD(t - 0.032f, 0.002f, 0.060f, 2.0f);
            s = chime(t, 1397.0f) * e1 * 0.35f + chime(t, 1760.0f) * e2 * 0.42f;
            break;
        }
        case HP_UI_QUEST: {
            float e1 = envAD(t, 0.003f, 0.11f, 2.0f);
            float e2 = envAD(t - 0.070f, 0.003f, 0.12f, 2.0f);
            float e3 = envAD(t - 0.140f, 0.004f, 0.16f, 1.8f);
            s = chime(t, 1046.5f) * e1 * 0.38f + chime(t, 1318.5f) * e2 * 0.42f + chime(t, 1568.0f) * e3 * 0.50f;
            break;
        }
        case HP_MIX_PUT: {
            // Crisp alchemy glass panel clink
            float e = envAD(t, 0.0015f, d, 2.6f);
            s = (osc(v.phase1, 1380.0f - 280.0f * u, dt) * 0.50f + osc(v.phase2, 2760.0f, dt) * 0.25f) * e * 0.65f;
            break;
        }
        case HP_MIX_ROTATE: {
            float e = envAD(t, 0.001f, d, 2.8f);
            s = osc(v.phase1, 1850.0f, dt) * e * 0.32f;
            break;
        }
        case HP_MIX_LINK: {
            float e1 = envAD(t, 0.003f, 0.10f, 2.0f);
            float e2 = envAD(t - 0.065f, 0.003f, 0.135f, 1.8f);
            s = chime(t, 1174.7f) * e1 * 0.42f + chime(t, 1760.0f) * e2 * 0.52f;
            break;
        }
        case HP_MIX_LVUP: {
            float e1 = envAD(t, 0.003f, 0.11f, 2.0f);
            float e2 = envAD(t - 0.075f, 0.003f, 0.18f, 1.8f);
            s = chime(t, 1318.5f) * e1 * 0.42f + (chime(t, 1760.0f) + chime(t, 2349.3f) * 0.5f) * e2 * 0.42f;
            break;
        }
        case HP_MIX_COOP: {
            float e = envAD(t, 0.012f, d, 1.7f);
            s = (chime(t, 880.0f) * 0.32f + chime(t, 1318.5f) * 0.35f + chime(t, 1760.0f) * 0.38f) * e;
            break;
        }
        case HP_MIX_COMPLETE: {
            float e1 = envAD(t, 0.004f, 0.14f, 1.9f);
            float e2 = envAD(t - 0.085f, 0.004f, 0.16f, 1.9f);
            float e3 = envAD(t - 0.175f, 0.005f, 0.26f, 1.6f);
            s = chime(t, 1046.5f) * e1 * 0.38f + chime(t, 1318.5f) * e2 * 0.42f + chime(t, 1568.0f) * e3 * 0.52f;
            break;
        }
        case HP_MIX_GREAT_SUCCESS: {
            float e1 = envAD(t, 0.004f, 0.13f, 1.9f);
            float e2 = envAD(t - 0.080f, 0.004f, 0.15f, 1.9f);
            float e3 = envAD(t - 0.160f, 0.004f, 0.18f, 1.8f);
            float e4 = envAD(t - 0.245f, 0.006f, 0.33f, 1.5f);
            s = chime(t, 1046.5f) * e1 * 0.35f
              + chime(t, 1318.5f) * e2 * 0.38f
              + chime(t, 1568.0f) * e3 * 0.42f
              + (chime(t, 2093.0f) * 0.48f + chime(t, 2637.0f) * 0.24f) * e4;
            break;
        }
        case HP_GATHER_CRYSTAL: {
            float e = envAD(t, 0.002f, d, 2.0f);
            s = (osc(v.phase1, 1975.5f, dt) * 0.48f + osc(v.phase2, 2960.0f, dt) * 0.34f) * e * 0.72f;
            break;
        }
        case HP_GATHER_TREASURE: {
            float e1 = envAD(t, 0.003f, 0.10f, 2.0f);
            float e2 = envAD(t - 0.070f, 0.003f, 0.11f, 2.0f);
            float e3 = envAD(t - 0.145f, 0.004f, 0.21f, 1.7f);
            s = chime(t, 880.0f) * e1 * 0.38f + chime(t, 1108.7f) * e2 * 0.42f + chime(t, 1318.5f) * e3 * 0.50f;
            break;
        }
        case HP_SLINGSHOT_PULL: {
            float e = envAD(t, 0.008f, d, 1.6f);
            s = (osc(v.phase1, 520.0f + 340.0f * u, dt) * 0.28f + bpNoise(800.0f, 2400.0f) * 0.40f) * e;
            break;
        }
        case HP_SLINGSHOT_FIRE: {
            float e = envAD(t, 0.002f, d, 2.2f);
            s = (osc(v.phase1, 1050.0f - 620.0f * u, dt) * 0.45f + bpNoise(1100.0f, 3600.0f) * 0.55f) * e;
            break;
        }
        case HP_FISHING_CAST: {
            float e = envAD(t, 0.008f, d, 1.7f);
            s = (osc(v.phase1, 1550.0f - 900.0f * u, dt) * 0.25f + bpNoise(900.0f, 3200.0f) * 0.45f) * e;
            break;
        }
        case HP_FISHING_BITE: {
            float e1 = envAD(t, 0.002f, 0.075f, 2.2f);
            float e2 = envAD(t - 0.065f, 0.002f, 0.115f, 2.0f);
            s = (chime(t, 1480.0f) * e1 + chime(t, 2217.5f) * e2) * 0.48f;
            break;
        }
        case HP_HIT_CRITICAL: {
            float e = envAD(t, 0.0015f, d, 2.3f);
            s = (osc(v.phase1, 2150.0f - 850.0f * u, dt) * 0.48f + osc(v.phase2, 3180.0f, dt) * 0.26f + bpNoise(1400.0f, 4200.0f) * 0.35f) * e;
            break;
        }
        case HP_GUARD_BLOCK:
        case HP_SUPPORT_GUARD: {
            float e = envAD(t, 0.0015f, d, 2.2f);
            // Metallic shield clang (inharmonic overtones)
            s = (osc(v.phase1, 690.0f, dt) * 0.45f + osc(v.phase2, 1495.0f, dt) * 0.40f + bpNoise(1200.0f, 3800.0f) * 0.28f) * e;
            break;
        }
        case HP_AURA_BREAK: {
            // Unmistakable high-frequency crystalline shatter burst
            float e1 = envAD(t, 0.001f, 0.075f, 2.4f);
            float e2 = envAD(t - 0.025f, 0.006f, d - 0.025f, 1.7f);
            float sparkle = std::sin(kTwoPi * 2489.0f * t) * 0.35f + std::sin(kTwoPi * 3520.0f * t) * 0.28f;
            s = (bpNoise(1800.0f, 4800.0f) * 0.85f * e1) + (sparkle + bpNoise(2200.0f, 4800.0f) * 0.55f) * e2 * 0.65f;
            break;
        }
        case HP_MAGIC_ICE: {
            float e = envAD(t, 0.005f, d, 1.8f);
            s = (chime(t, 2217.5f) * 0.35f + chime(t, 3136.0f) * 0.28f + bpNoise(2000.0f, 4500.0f) * 0.25f) * e;
            break;
        }
        case HP_MAGIC_THUNDER: {
            float e = envAD(t, 0.002f, d, 2.0f);
            float gate = (std::sin(t * 140.0f) > -0.2f) ? 1.0f : 0.25f;
            s = bpNoise(1500.0f, 4600.0f) * gate * e * 0.72f;
            break;
        }
        case HP_MAGIC_HEAL: {
            float e1 = envAD(t, 0.010f, 0.14f, 1.8f);
            float e2 = envAD(t - 0.090f, 0.010f, 0.15f, 1.8f);
            float e3 = envAD(t - 0.180f, 0.010f, 0.16f, 1.7f);
            s = chime(t, 880.0f) * e1 * 0.32f + chime(t, 1174.7f) * e2 * 0.36f + chime(t, 1568.0f) * e3 * 0.42f;
            break;
        }
        case HP_TWIN_ACTION:
        case HP_DUAL_TRIGGER_CLIMAX: {
            float e1 = envAD(t, 0.006f, 0.18f, 1.8f);
            float e2 = envAD(t - 0.110f, 0.008f, d - 0.110f, 1.6f);
            s = chime(t, 1046.5f) * e1 * 0.40f + (chime(t, 1568.0f) * 0.42f + chime(t, 2093.0f) * 0.32f) * e2;
            break;
        }
        case HP_HIGH_FIVE: {
            float e = envAD(t, 0.001f, d, 2.5f);
            s = (bpNoise(900.0f, 3400.0f) * 0.80f + osc(v.phase1, 920.0f, dt) * 0.35f) * e;
            break;
        }
        case HP_WEATHER_SWITCH: {
            // Ethereal dreamscape crystal wind-chime
            float e1 = envAD(t, 0.018f, 0.22f, 1.6f);
            float e2 = envAD(t - 0.120f, 0.018f, 0.24f, 1.6f);
            float e3 = envAD(t - 0.230f, 0.018f, 0.23f, 1.6f);
            s = chime(t, 1318.5f) * e1 * 0.34f + chime(t, 1760.0f) * e2 * 0.38f + chime(t, 2637.0f) * e3 * 0.32f;
            break;
        }
        case HP_LEVEL_UP: {
            float e1 = envAD(t, 0.004f, 0.13f, 1.9f);
            float e2 = envAD(t - 0.100f, 0.004f, 0.15f, 1.9f);
            float e3 = envAD(t - 0.210f, 0.005f, 0.27f, 1.6f);
            s = chime(t, 987.8f) * e1 * 0.38f + chime(t, 1318.5f) * e2 * 0.42f + chime(t, 1568.0f) * e3 * 0.50f;
            break;
        }
        default:
            break;
    }

    v.elapsed += dt;
    if (v.elapsed >= v.duration) v.active = false;
    return s * v.gain;
}

void HapticsSynth::RenderVoiceSample(Voice& v, float dt, float& sL, float& sR) {
    float t = v.elapsed;
    float d = v.duration;
    float u = std::clamp(t / std::max(1e-5f, d), 0.0f, 1.0f);
    float mono = 0.0f;
    float stereoSpread = 0.0f; // extra L-R differential
    float dynPan = v.pan;

    auto stepOsc = [](float& ph, float hz, float dt_) {
        ph += kTwoPi * hz * dt_;
        if (ph > kTwoPi) ph -= kTwoPi;
        return std::sin(ph);
    };

    auto filteredNoise = [&](float lpCutoff) {
        float n = fastRand(v.rng);
        float a = std::clamp(kTwoPi * lpCutoff * dt, 0.001f, 0.9f);
        v.lpState += a * (n - v.lpState);
        return v.lpState;
    };

    switch (v.preset) {
        // ---- UI Micro-Tactiles ----
        case HP_UI_CLICK: {
            float e = envAD(t, 0.0015f, d, 2.5f);
            mono = stepOsc(v.phase1, 210.0f - 50.0f * u, dt) * e * 0.65f;
            break;
        }
        case HP_UI_CANCEL: {
            float e = envAD(t, 0.002f, d, 2.2f);
            mono = stepOsc(v.phase1, 145.0f - 55.0f * u, dt) * e * 0.7f;
            break;
        }
        case HP_UI_CONFIRM: {
            float e1 = envAD(t, 0.002f, 0.028f, 2.0f);
            float e2 = envAD(t - 0.028f, 0.002f, 0.036f, 2.0f);
            mono = stepOsc(v.phase1, 170.0f, dt) * e1 * 0.6f + stepOsc(v.phase2, 245.0f, dt) * e2 * 0.7f;
            break;
        }
        case HP_UI_QUEST: {
            // Celebratory 3-step shimmering arpeggio sweeping L -> C -> R
            float e1 = envAD(t, 0.004f, 0.11f, 1.8f);
            float e2 = envAD(t - 0.085f, 0.004f, 0.13f, 1.8f);
            float e3 = envAD(t - 0.175f, 0.005f, 0.165f, 1.7f);
            mono = stepOsc(v.phase1, 120.0f + 130.0f * u, dt) * (e1 * 0.55f + e2 * 0.7f + e3 * 0.85f)
                 + stepOsc(v.phase2, 65.0f, dt) * e3 * 0.55f;
            dynPan = -0.6f + 1.2f * u;
            break;
        }

        // ---- Terrain-Specific Footsteps (Refined, Crisp, Micro-Textured — ~1/3 of swings/hits) ----
        case HP_FOOT_GRASS: {
            float e = envAD(t, 0.004f, d, 2.0f);
            mono = (stepOsc(v.phase1, 76.0f - 20.0f * u, dt) * 0.56f + filteredNoise(210.0f) * 0.72f) * e;
            break;
        }
        case HP_FOOT_STONE: {
            float e = envAD(t, 0.0015f, d, 2.2f);
            mono = (stepOsc(v.phase1, 195.0f - 85.0f * u, dt) * 0.72f + stepOsc(v.phase2, 92.0f, dt) * 0.36f) * e;
            break;
        }
        case HP_FOOT_WATER: {
            float e1 = envAD(t, 0.003f, 0.036f, 2.0f);
            float e2 = envAD(t - 0.020f, 0.006f, 0.052f, 1.6f);
            mono = stepOsc(v.phase1, 95.0f, dt) * e1 * 0.55f + filteredNoise(290.0f) * e2 * 1.05f;
            break;
        }
        case HP_FOOT_WOOD: {
            float e = envAD(t, 0.002f, d, 2.0f);
            mono = (stepOsc(v.phase1, 122.0f - 32.0f * u, dt) * 0.72f + stepOsc(v.phase2, 240.0f, dt) * 0.28f) * e;
            break;
        }
        case HP_FOOT_SNOW: {
            float e = envAD(t, 0.005f, d, 1.8f);
            // Crunchy snow grain: high-mid filtered noise + soft low settle
            float crunch = filteredNoise(320.0f) * (0.65f + 0.35f * std::sin(t * 260.0f));
            mono = (stepOsc(v.phase1, 72.0f, dt) * 0.45f + crunch * 1.10f) * e;
            break;
        }
        case HP_FOOT_SAND: {
            float e = envAD(t, 0.005f, d, 1.9f);
            mono = (stepOsc(v.phase1, 65.0f, dt) * 0.46f + filteredNoise(230.0f) * 0.95f) * e;
            break;
        }
        case HP_FOOT_METAL: {
            float e = envAD(t, 0.0015f, d, 2.0f);
            mono = (stepOsc(v.phase1, 170.0f, dt) * 0.65f + stepOsc(v.phase2, 325.0f, dt) * 0.42f) * e;
            break;
        }
        case HP_FOOT_SLIDE: {
            float e = envAD(t, 0.015f, d, 1.35f);
            mono = (filteredNoise(215.0f) * 1.00f + stepOsc(v.phase1, 82.0f, dt) * 0.35f) * e;
            break;
        }

        // ---- Movement, Swings & Gathering ----
        case HP_JUMP: {
            float e = envAD(t, 0.006f, d, 1.8f);
            mono = stepOsc(v.phase1, 65.0f + 90.0f * u, dt) * e * 0.75f;
            break;
        }
        case HP_LAND: {
            float e = envAD(t, 0.003f, d, 2.2f);
            mono = (stepOsc(v.phase1, 95.0f - 48.0f * u, dt) * 0.85f + filteredNoise(130.0f) * 0.45f) * e;
            break;
        }
        case HP_SWING_LIGHT: {
            float e = envAD(t, 0.025f, d, 1.7f);
            mono = (stepOsc(v.phase1, 110.0f + 85.0f * std::sin(u * kPi), dt) * 0.45f + filteredNoise(210.0f) * 0.75f) * e;
            dynPan = -0.55f + 1.1f * u;
            break;
        }
        case HP_SWING_HEAVY: {
            float e = envAD(t, 0.035f, d, 1.6f);
            mono = (stepOsc(v.phase1, 78.0f + 65.0f * std::sin(u * kPi), dt) * 0.70f + filteredNoise(170.0f) * 0.85f) * e;
            dynPan = -0.7f + 1.4f * u;
            break;
        }
        case HP_GATHER_SOFT: {
            float e = envAD(t, 0.005f, d, 1.9f);
            mono = (stepOsc(v.phase1, 125.0f - 40.0f * u, dt) * 0.55f + filteredNoise(240.0f) * 0.90f) * e;
            break;
        }
        case HP_GATHER_ROCK: {
            float e1 = envAD(t, 0.002f, 0.055f, 2.4f);
            float e2 = envAD(t, 0.004f, d, 1.9f);
            mono = stepOsc(v.phase1, 215.0f - 110.0f * u, dt) * e1 * 0.85f
                 + (stepOsc(v.phase2, 62.0f - 16.0f * u, dt) * 0.80f + filteredNoise(190.0f) * 0.75f) * e2;
            break;
        }
        case HP_GATHER_CRYSTAL: {
            float e1 = envAD(t, 0.002f, 0.06f, 2.0f);
            float e2 = envAD(t, 0.008f, d, 1.5f);
            float shimmer = stepOsc(v.phase1, 265.0f, dt) * 0.65f + stepOsc(v.phase2, 178.0f + 40.0f * u, dt) * 0.55f;
            mono = shimmer * e2 + filteredNoise(330.0f) * e1 * 0.7f;
            stereoSpread = std::sin(t * 95.0f) * 0.25f * e2;
            break;
        }
        case HP_GATHER_WOOD: {
            float e = envAD(t, 0.002f, d, 2.1f);
            mono = (stepOsc(v.phase1, 130.0f - 55.0f * u, dt) * 0.85f + filteredNoise(175.0f) * 0.60f) * e;
            break;
        }
        case HP_GATHER_WATER: {
            float e = envAD(t, 0.010f, d, 1.6f);
            mono = (stepOsc(v.phase1, 90.0f + 50.0f * std::sin(t * 45.0f), dt) * 0.55f + filteredNoise(260.0f) * 1.1f) * e;
            break;
        }
        case HP_GATHER_TREASURE: {
            // Mechanical latch click -> celebratory warm swell
            float eClick = envAD(t, 0.002f, 0.045f, 2.4f);
            float eSwell = envAD(t - 0.055f, 0.035f, d - 0.055f, 1.6f);
            mono = stepOsc(v.phase1, 200.0f - 70.0f * std::min(1.0f, t / 0.045f), dt) * eClick * 0.9f
                 + (stepOsc(v.phase2, 95.0f + 125.0f * u, dt) * 0.65f + std::sin(t * kTwoPi * 58.0f) * 0.45f) * eSwell;
            break;
        }

        // ---- Slingshot & Fishing ----
        case HP_SLINGSHOT_PULL: {
            float e = envAD(t, 0.012f, d, 1.3f);
            // Elastic stretching pitch rise
            mono = (stepOsc(v.phase1, 80.0f + 110.0f * u, dt) * 0.65f + filteredNoise(190.0f) * 0.45f) * e;
            dynPan = 0.35f; // Biased right hand (R2)
            break;
        }
        case HP_SLINGSHOT_FIRE: {
            float e = envAD(t, 0.0015f, d, 2.3f);
            // Crisp elastic snap release!
            mono = (stepOsc(v.phase1, 240.0f - 165.0f * u, dt) * 0.90f + filteredNoise(260.0f) * 0.55f) * e;
            dynPan = 0.25f;
            break;
        }
        case HP_FISHING_CAST: {
            float e = envAD(t, 0.018f, d, 1.6f);
            mono = (stepOsc(v.phase1, 140.0f - 70.0f * u, dt) * 0.60f + filteredNoise(220.0f) * 0.75f) * e;
            dynPan = -0.4f + 0.9f * u;
            break;
        }
        case HP_FISHING_BITE: {
            // Two sharp tugs on the fishing line!
            float e1 = envAD(t, 0.003f, 0.09f, 2.0f);
            float e2 = envAD(t - 0.10f, 0.003f, 0.12f, 1.9f);
            mono = (stepOsc(v.phase1, 105.0f, dt) * 0.85f + filteredNoise(210.0f) * 0.6f) * (e1 * 0.85f + e2);
            dynPan = 0.35f;
            break;
        }
        case HP_FISHING_REEL: {
            float e = envAD(t, 0.006f, d, 1.5f);
            float ratchet = 0.5f + 0.5f * std::sin(t * kTwoPi * 32.0f);
            mono = (stepOsc(v.phase1, 155.0f, dt) * 0.65f + stepOsc(v.phase2, 72.0f, dt) * 0.45f) * ratchet * e;
            dynPan = 0.3f;
            break;
        }

        // ---- Alchemy Synthesis (Hand-Crafted Tactile Signatures!) ----
        case HP_MIX_ROTATE: {
            // Delicate glass-tile tick
            float e = envAD(t, 0.0012f, d, 2.6f);
            mono = stepOsc(v.phase1, 245.0f - 65.0f * u, dt) * e * 0.72f;
            break;
        }
        case HP_MIX_PUT: {
            // Crisp crystalline tile click + warm cauldron settle
            float eClick = envAD(t, 0.0015f, 0.028f, 2.4f);
            float eBody = envAD(t, 0.005f, d, 2.0f);
            mono = stepOsc(v.phase1, 220.0f - 80.0f * u, dt) * eClick * 0.85f
                 + stepOsc(v.phase2, 82.0f - 22.0f * u, dt) * eBody * 0.65f;
            break;
        }
        case HP_MIX_LINK: {
            // Sparkling harmonic resonance sweep L -> R
            float e = envAD(t, 0.008f, d, 1.5f);
            float mod = 0.75f + 0.25f * std::sin(t * kTwoPi * 24.0f);
            mono = (stepOsc(v.phase1, 130.0f + 135.0f * u, dt) * 0.65f
                 + stepOsc(v.phase2, 195.0f + 95.0f * u, dt) * 0.45f) * mod * e;
            dynPan = -0.65f + 1.3f * u;
            break;
        }
        case HP_MIX_LVUP: {
            // Ascending double-sparkle chord
            float e1 = envAD(t, 0.004f, 0.13f, 1.8f);
            float e2 = envAD(t - 0.10f, 0.006f, 0.20f, 1.5f);
            mono = stepOsc(v.phase1, 140.0f + 130.0f * u, dt) * (e1 * 0.65f + e2 * 0.85f)
                 + stepOsc(v.phase2, 70.0f + 25.0f * u, dt) * e2 * 0.55f;
            stereoSpread = std::sin(t * 75.0f) * 0.25f * e2;
            break;
        }
        case HP_MIX_POT_STIR: {
            // Organic bubbling alchemy cauldron (swirling 52Hz base + randomized pops!)
            float e = envAD(t, 0.030f, d, 1.4f);
            float swirl = stepOsc(v.phase1, 52.0f + 14.0f * std::sin(t * kTwoPi * 4.5f), dt) * 0.65f;
            float bubbleEnv = std::pow(std::max(0.0f, std::sin(t * kTwoPi * 11.5f + 0.6f)), 6.0f);
            float bubble = stepOsc(v.phase2, 155.0f + 65.0f * bubbleEnv, dt) * bubbleEnv * 0.75f;
            mono = (swirl + bubble + filteredNoise(160.0f) * 0.35f) * e;
            dynPan = 0.55f * std::sin(t * kTwoPi * 3.2f);
            break;
        }
        case HP_MIX_COOP: {
            // Energetic dual-alchemist harmony pulse
            float e1 = envAD(t, 0.008f, 0.16f, 1.6f);
            float e2 = envAD(t - 0.12f, 0.010f, 0.24f, 1.5f);
            mono = (stepOsc(v.phase1, 110.0f + 140.0f * u, dt) * 0.75f
                 + stepOsc(v.phase2, 62.0f, dt) * 0.60f) * (e1 * 0.7f + e2);
            dynPan = (t < 0.14f) ? -0.5f : 0.5f;
            break;
        }
        case HP_MIX_COMPLETE:
        case HP_MIX_GREAT_SUCCESS: {
            // Warm rising magic build -> lush bloom -> sparkling crystalline tail
            bool great = (v.preset == HP_MIX_GREAT_SUCCESS);
            float split = great ? 0.26f : 0.18f;
            float eRise = envAD(t, 0.02f, split, 1.2f);
            float eBloom = envAD(t - split, 0.008f, d - split, 1.7f);
            float rise = stepOsc(v.phase1, 75.0f + 175.0f * std::min(1.0f, t / split), dt) * eRise * 0.65f;
            float bloom = (stepOsc(v.phase2, 58.0f, dt) * (great ? 0.95f : 0.75f)
                        + std::sin(t * kTwoPi * (190.0f + 80.0f * u)) * 0.55f
                        + filteredNoise(280.0f) * 0.35f) * eBloom;
            mono = rise + bloom;
            stereoSpread = std::sin(t * 60.0f) * (great ? 0.35f : 0.20f) * eBloom;
            break;
        }

        // ---- Combat Hits & Guards ----
        case HP_HIT_LIGHT: {
            float e = envAD(t, 0.002f, d, 2.3f);
            mono = (stepOsc(v.phase1, 165.0f - 85.0f * u, dt) * 0.80f + filteredNoise(210.0f) * 0.45f) * e;
            break;
        }
        case HP_HIT_MEDIUM: {
            float e = envAD(t, 0.002f, d, 2.1f);
            mono = (stepOsc(v.phase1, 145.0f - 85.0f * u, dt) * 0.85f
                 + stepOsc(v.phase2, 68.0f - 18.0f * u, dt) * 0.70f
                 + filteredNoise(185.0f) * 0.55f) * e;
            break;
        }
        case HP_HIT_HEAVY: {
            float eCrack = envAD(t, 0.0015f, 0.055f, 2.4f);
            float eBody = envAD(t, 0.004f, d, 1.85f);
            mono = stepOsc(v.phase1, 210.0f - 120.0f * u, dt) * eCrack * 0.85f
                 + (stepOsc(v.phase2, 62.0f - 20.0f * u, dt) * 1.05f + filteredNoise(160.0f) * 0.70f) * eBody;
            break;
        }
        case HP_HIT_CRITICAL: {
            // Double-impact sharp crack + heavy sub-bass punch!
            float e1 = envAD(t, 0.0015f, 0.085f, 2.2f);
            float e2 = envAD(t - 0.045f, 0.003f, d - 0.045f, 1.8f);
            mono = (stepOsc(v.phase1, 235.0f - 110.0f * u, dt) * 0.90f + filteredNoise(260.0f) * 0.65f) * e1
                 + (stepOsc(v.phase2, 56.0f - 16.0f * u, dt) * 1.15f + filteredNoise(150.0f) * 0.65f) * e2;
            break;
        }
        case HP_GUARD_BLOCK:
        case HP_SUPPORT_GUARD: {
            // Metallic shield clang biased slightly left (L2 guard side!)
            bool sup = (v.preset == HP_SUPPORT_GUARD);
            float e = envAD(t, 0.002f, d, 1.85f);
            float clang = stepOsc(v.phase1, 152.0f, dt) * 0.75f + stepOsc(v.phase2, 274.0f, dt) * 0.55f;
            float sub = std::sin(t * kTwoPi * 60.0f) * (sup ? 0.85f : 0.60f);
            mono = (clang + sub) * e;
            dynPan = -0.35f;
            break;
        }

        // ---- Explosions & Elemental Magic ----
        case HP_EXPLOSION_MED:
        case HP_EXPLOSION_BIG: {
            bool big = (v.preset == HP_EXPLOSION_BIG);
            float eBlast = envAD(t, 0.003f, 0.09f, 2.2f);
            float eRumble = envAD(t, 0.010f, d, 1.55f);
            mono = (stepOsc(v.phase1, 185.0f - 120.0f * u, dt) * 0.85f + filteredNoise(240.0f) * 0.90f) * eBlast
                 + (stepOsc(v.phase2, (big ? 46.0f : 56.0f) - 12.0f * u, dt) * (big ? 1.20f : 0.95f)
                    + filteredNoise(125.0f) * 0.95f) * eRumble;
            break;
        }
        case HP_MAGIC_FIRE: {
            // Crackling flame burst + warm roaring sub-layer
            float e = envAD(t, 0.012f, d, 1.5f);
            float crackle = filteredNoise(290.0f) * (0.4f + 0.6f * std::pow(std::abs(std::sin(t * 95.0f)), 3.0f));
            mono = (stepOsc(v.phase1, 64.0f - 16.0f * u, dt) * 0.85f + crackle * 1.25f) * e;
            break;
        }
        case HP_MAGIC_ICE: {
            // Crisp crystalline icicle taps + cool glassy resonance
            float e = envAD(t, 0.004f, d, 1.6f);
            float pulse = 0.55f + 0.45f * std::pow(std::abs(std::sin(t * kTwoPi * 18.0f)), 4.0f);
            mono = (stepOsc(v.phase1, 255.0f - 45.0f * u, dt) * 0.70f
                 + stepOsc(v.phase2, 168.0f, dt) * 0.50f
                 + filteredNoise(330.0f) * 0.55f) * pulse * e;
            stereoSpread = std::sin(t * 110.0f) * 0.30f * e;
            break;
        }
        case HP_MAGIC_THUNDER: {
            // Electric buzz crackle -> deep thunderclap!
            float eZap = envAD(t, 0.002f, 0.14f, 1.7f);
            float eBoom = envAD(t - 0.03f, 0.005f, d - 0.03f, 1.6f);
            float zap = (stepOsc(v.phase1, 98.0f + 70.0f * std::sin(t * 210.0f), dt) * 0.75f + filteredNoise(320.0f) * 0.9f) * eZap;
            float boom = (stepOsc(v.phase2, 50.0f - 12.0f * u, dt) * 1.05f + filteredNoise(120.0f) * 0.65f) * eBoom;
            mono = zap + boom;
            break;
        }
        case HP_MAGIC_WIND: {
            // Sweeping stereo breeze L <-> R
            float e = envAD(t, 0.045f, d, 1.4f);
            mono = (filteredNoise(200.0f) * 1.25f + stepOsc(v.phase1, 88.0f + 45.0f * std::sin(u * kPi), dt) * 0.50f) * e;
            dynPan = std::sin(u * kTwoPi * 1.5f) * 0.85f;
            break;
        }
        case HP_MAGIC_HEAL: {
            // Gentle, soothing warm pulse wave
            float e = envAD(t, 0.060f, d, 1.5f);
            float breath = 0.65f + 0.35f * std::sin(t * kTwoPi * 6.0f);
            mono = (stepOsc(v.phase1, 78.0f + 32.0f * u, dt) * 0.60f + stepOsc(v.phase2, 156.0f, dt) * 0.25f) * breath * e;
            break;
        }
        case HP_MAGIC_BUFF: {
            float e = envAD(t, 0.015f, d, 1.6f);
            mono = stepOsc(v.phase1, 95.0f + 120.0f * u, dt) * e * 0.75f;
            break;
        }
        case HP_MAGIC_DEBUFF: {
            float e = envAD(t, 0.010f, d, 1.6f);
            mono = (stepOsc(v.phase1, 145.0f - 85.0f * u, dt) * 0.75f + filteredNoise(140.0f) * 0.45f) * e;
            break;
        }
        case HP_MAGIC_CHARGE: {
            float e = envAD(t, 0.035f, d, 1.2f);
            mono = (stepOsc(v.phase1, 68.0f + 115.0f * u, dt) * 0.70f + filteredNoise(190.0f) * 0.35f) * e;
            break;
        }

        // ---- Aura Break & Dual Triggers ----
        case HP_AURA_DEPLOY: {
            float e = envAD(t, 0.012f, d, 1.6f);
            mono = (stepOsc(v.phase1, 120.0f + 85.0f * u, dt) * 0.75f + stepOsc(v.phase2, 240.0f, dt) * 0.35f) * e;
            break;
        }
        case HP_AURA_BREAK: {
            // Iconic glass-shattering crackle burst -> deep booming shockwave!
            float eShatter = envAD(t, 0.0015f, 0.16f, 1.7f);
            float eWave = envAD(t - 0.045f, 0.006f, d - 0.045f, 1.6f);
            float shards = (filteredNoise(350.0f) * 1.25f + stepOsc(v.phase1, 275.0f - 95.0f * u, dt) * 0.65f)
                         * (0.45f + 0.55f * std::pow(std::abs(std::sin(t * 170.0f)), 2.0f)) * eShatter;
            float wave = (stepOsc(v.phase2, 48.0f - 12.0f * u, dt) * 1.25f + filteredNoise(115.0f) * 0.75f) * eWave;
            mono = shards + wave;
            stereoSpread = (fastRand(v.rng) * 0.35f) * eShatter;
            break;
        }
        case HP_TWIN_ACTION: {
            // Synced L -> R -> Both burst!
            float e1 = envAD(t, 0.004f, 0.12f, 1.9f);
            float e2 = envAD(t - 0.09f, 0.004f, 0.13f, 1.9f);
            float e3 = envAD(t - 0.18f, 0.006f, 0.20f, 1.6f);
            mono = stepOsc(v.phase1, 135.0f + 75.0f * u, dt) * (e1 * 0.75f + e2 * 0.85f)
                 + (stepOsc(v.phase2, 62.0f, dt) * 0.95f + std::sin(t * kTwoPi * 185.0f) * 0.45f) * e3;
            if (t < 0.09f) dynPan = -0.75f;
            else if (t < 0.18f) dynPan = 0.75f;
            else dynPan = 0.0f;
            break;
        }
        case HP_DUAL_TRIGGER_CHARGE: {
            float e = envAD(t, 0.04f, d, 1.15f);
            float beat = 0.7f + 0.3f * std::sin(t * kTwoPi * (10.0f + 16.0f * u));
            mono = (stepOsc(v.phase1, 60.0f + 135.0f * u, dt) * 0.80f + stepOsc(v.phase2, 120.0f + 140.0f * u, dt) * 0.40f) * beat * e;
            dynPan = std::sin(t * kTwoPi * 4.0f) * 0.5f;
            break;
        }
        case HP_DUAL_TRIGGER_CLIMAX: {
            // Cinematic multi-stage detonation!
            float eInit = envAD(t, 0.002f, 0.12f, 2.0f);
            float eDrop = envAD(t - 0.05f, 0.010f, d - 0.05f, 1.45f);
            mono = (stepOsc(v.phase1, 220.0f - 140.0f * u, dt) * 0.95f + filteredNoise(280.0f) * 0.85f) * eInit
                 + (stepOsc(v.phase2, 44.0f - 8.0f * u, dt) * 1.30f + filteredNoise(110.0f) * 1.05f) * eDrop;
            stereoSpread = std::sin(t * 50.0f) * 0.25f * eDrop;
            break;
        }
        case HP_HIGH_FIVE: {
            // Playful crisp clap (L + R simultaneous snap with tiny warm bounce!)
            float e1 = envAD(t, 0.0015f, 0.055f, 2.4f);
            float e2 = envAD(t - 0.040f, 0.003f, 0.130f, 2.0f);
            mono = (stepOsc(v.phase1, 205.0f - 95.0f * u, dt) * 0.95f + filteredNoise(260.0f) * 0.65f) * e1
                 + stepOsc(v.phase2, 115.0f, dt) * 0.55f * e2;
            break;
        }

        // ---- Weather & World ----
        case HP_WEATHER_RAIN_SOFT:
        case HP_WEATHER_RAIN_HEAVY: {
            float e = envAD(t, 0.002f, d, 2.5f);
            float hz = (v.preset == HP_WEATHER_RAIN_HEAVY) ? 185.0f : 235.0f;
            mono = (stepOsc(v.phase1, hz, dt) * 0.55f + filteredNoise(300.0f) * 0.65f) * e;
            break;
        }
        case HP_WEATHER_THUNDER: {
            float eCrack = envAD(t, 0.002f, 0.11f, 2.2f);
            float eRoll = envAD(t - 0.04f, 0.05f, d - 0.04f, 1.35f);
            float rollMod = 0.65f + 0.35f * std::sin(t * kTwoPi * 7.5f);
            mono = filteredNoise(310.0f) * eCrack * 1.0f
                 + (stepOsc(v.phase1, 42.0f, dt) * 1.05f + filteredNoise(95.0f) * 0.95f) * rollMod * eRoll;
            dynPan = 0.4f * std::sin(t * 5.0f);
            break;
        }
        case HP_WEATHER_SWITCH: {
            // Dreamscape crystal shimmer wave sweeping across grips
            float e = envAD(t, 0.045f, d, 1.4f);
            mono = (stepOsc(v.phase1, 90.0f + 150.0f * std::sin(u * kPi), dt) * 0.65f
                 + stepOsc(v.phase2, 180.0f + 90.0f * u, dt) * 0.40f
                 + filteredNoise(240.0f) * 0.35f) * e;
            dynPan = -0.8f + 1.6f * u;
            break;
        }
        case HP_EARTHQUAKE: {
            float e = envAD(t, 0.06f, d, 1.3f);
            float mod = 0.70f + 0.30f * std::sin(t * kTwoPi * 6.5f);
            mono = (stepOsc(v.phase1, 40.0f + 10.0f * std::sin(t * 11.0f), dt) * 1.15f + filteredNoise(88.0f) * 0.95f) * mod * e;
            break;
        }
        case HP_BATTLE_START: {
            float e = envAD(t, 0.005f, d, 1.7f);
            mono = (stepOsc(v.phase1, 155.0f - 95.0f * u, dt) * 0.80f + stepOsc(v.phase2, 65.0f, dt) * 0.75f) * e;
            break;
        }
        case HP_LEVEL_UP: {
            // Uplifting 3-note triumph fanfare in haptics
            float e1 = envAD(t, 0.005f, 0.14f, 1.7f);
            float e2 = envAD(t - 0.12f, 0.005f, 0.16f, 1.7f);
            float e3 = envAD(t - 0.25f, 0.010f, 0.29f, 1.5f);
            mono = stepOsc(v.phase1, 120.0f + 140.0f * u, dt) * (e1 * 0.65f + e2 * 0.75f + e3 * 0.90f)
                 + stepOsc(v.phase2, 62.0f, dt) * e3 * 0.65f;
            stereoSpread = std::sin(t * 70.0f) * 0.25f * e3;
            break;
        }
        default:
            break;
    }

    float g = v.gain;
    float p = std::clamp(dynPan, -1.0f, 1.0f);
    float gainL = std::sqrt(0.5f * (1.0f - p));
    float gainR = std::sqrt(0.5f * (1.0f + p));

    sL = (mono * gainL + stereoSpread) * g;
    sR = (mono * gainR - stereoSpread) * g;

    v.elapsed += dt;
    if (v.elapsed >= v.duration) {
        v.active = false;
    }
}

void HapticsSynth::RenderBlock(float* outSpk, float* outL, float* outR, int frames, float sampleRate) {
    const float dt = 1.0f / std::max(8000.0f, sampleRate);
    const float master = masterGain_.load();
    const float spkMaster = speakerGain_.load();
    const float rain = rainIntensity_.load();
    const float natL = nativeL_.load();
    const float natR = nativeR_.load();
    const float natG = nativeGain_.load();

    float sumSqL = 0.0f, sumSqR = 0.0f;
    float sumSqLow = 0.0f, sumSqHigh = 0.0f;

    std::lock_guard<std::mutex> lk(voiceMtx_);

    // Spawn subtle stereo raindrops when weather ambience is active
    if (rain > 0.05f) {
        rainCooldown_ -= float(frames) * dt;
        if (rainCooldown_ <= 0.0f) {
            float r01 = 0.5f + 0.5f * fastRand(globalRng_);
            rainCooldown_ = (0.045f + 0.14f * r01) / std::max(0.25f, rain);
            float dropPan = fastRand(globalRng_) * 0.95f;
            float dropGain = rain * (0.14f + 0.14f * (0.5f + 0.5f * fastRand(globalRng_)));
            // Directly allocate an inactive voice without relocking
            for (int i = 0; i < MAX_VOICES; ++i) {
                if (!voices_[i].active) {
                    Voice& v = voices_[i];
                    v.active = true;
                    v.preset = (rain > 0.6f) ? HP_WEATHER_RAIN_HEAVY : HP_WEATHER_RAIN_SOFT;
                    v.gain = dropGain;
                    v.pan = dropPan;
                    v.elapsed = 0.0f;
                    v.duration = (rain > 0.6f) ? 0.026f : 0.018f;
                    v.phase1 = v.phase2 = v.lpState = v.hpState = 0.0f;
                    v.rng = globalRng_ ^ (++voiceCounter_ * 747796405u);
                    break;
                }
            }
        }
    }

    const float lpAlpha = std::clamp(kTwoPi * 105.0f * dt, 0.001f, 0.9f); // 105Hz crossover for BT low/high motor split

    for (int f = 0; f < frames; ++f) {
        float accL = 0.0f;
        float accR = 0.0f;
        float accSpk = 0.0f;

        for (int i = 0; i < MAX_VOICES; ++i) {
            if (!voices_[i].active) continue;
            float vL = 0.0f, vR = 0.0f;
            RenderVoiceSample(voices_[i], dt, vL, vR);
            accL += vL;
            accR += vR;
        }

        if (spkMaster > 0.01f) {
            for (int i = 0; i < MAX_SPK_VOICES; ++i) {
                if (!spkVoices_[i].active) continue;
                accSpk += RenderSpeakerSample(spkVoices_[i], dt);
            }
        }

        // Camera quake sub-bass bed
        if (quakeRemain_ > 0.0f && quakeAmp_ > 0.005f) {
            quakePhase_ += kTwoPi * 48.0f * dt;
            if (quakePhase_ > kTwoPi) quakePhase_ -= kTwoPi;
            float qEnv = std::min(1.0f, quakeRemain_ * 4.0f);
            float qSig = std::sin(quakePhase_) * quakeAmp_ * qEnv * 0.72f;
            accL += qSig;
            accR += qSig;
            quakeRemain_ -= dt;
            if (quakeRemain_ <= 0.0f) { quakeRemain_ = 0.0f; quakeAmp_ = 0.0f; }
        }

        // Native XInputSetState upgraded VCA bed
        if ((natL > 0.01f || natR > 0.01f) && natG > 0.01f) {
            nativePhaseL_ += kTwoPi * 54.0f * dt;
            if (nativePhaseL_ > kTwoPi) nativePhaseL_ -= kTwoPi;
            nativePhaseR_ += kTwoPi * 158.0f * dt;
            if (nativePhaseR_ > kTwoPi) nativePhaseR_ -= kTwoPi;
            float sLow = std::sin(nativePhaseL_) * natL * natG * 0.70f;
            float sHigh = std::sin(nativePhaseR_) * natR * natG * 0.45f;
            accL += sLow + sHigh * 0.7f;
            accR += sLow * 0.85f + sHigh;
        }

        float finL = softClip(accL * master);
        float finR = softClip(accR * master);
        float finSpk = std::tanh(accSpk * spkMaster * 0.85f);

        if (outSpk) outSpk[f] = finSpk;
        outL[f] = finL;
        outR[f] = finR;

        // Track dual-band envelopes (for live GUI meters & Bluetooth HID motor fallback)
        lpFilterL_ += lpAlpha * (finL - lpFilterL_);
        lpFilterR_ += lpAlpha * (finR - lpFilterR_);
        float hiL = finL - lpFilterL_;
        float hiR = finR - lpFilterR_;

        sumSqL += finL * finL;
        sumSqR += finR * finR;
        sumSqLow += 0.5f * (lpFilterL_ * lpFilterL_ + lpFilterR_ * lpFilterR_);
        sumSqHigh += 0.5f * (hiL * hiL + hiR * hiR);
    }

    float invN = 1.0f / float(std::max(1, frames));
    float rmsL = std::clamp(std::sqrt(sumSqL * invN) * 1.8f, 0.0f, 1.0f);
    float rmsR = std::clamp(std::sqrt(sumSqR * invN) * 1.8f, 0.0f, 1.0f);
    float rmsLow = std::clamp(std::sqrt(sumSqLow * invN) * 2.1f, 0.0f, 1.0f);
    float rmsHigh = std::clamp(std::sqrt(sumSqHigh * invN) * 2.2f, 0.0f, 1.0f);

    envLeft_.store(rmsL);
    envRight_.store(rmsR);
    envLow_.store(rmsLow);
    envHigh_.store(rmsHigh);
}

static IMMDevice* FindDualSense4ChDevice(std::wstring& outName) {
    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator)
    );
    if (FAILED(hr) || !enumerator) return nullptr;

    IMMDeviceCollection* col = nullptr;
    hr = enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col);
    if (FAILED(hr) || !col) {
        enumerator->Release();
        return nullptr;
    }

    UINT count = 0;
    col->GetCount(&count);
    IMMDevice* best = nullptr;

    for (UINT i = 0; i < count; ++i) {
        IMMDevice* dev = nullptr;
        if (FAILED(col->Item(i, &dev)) || !dev) continue;

        IPropertyStore* props = nullptr;
        std::wstring fname;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                fname = pv.pwszVal;
            }
            PropVariantClear(&pv);
            props->Release();
        }

        if (wcontainsCI(fname, L"DualSense") || wcontainsCI(fname, L"Wireless Controller")) {
            IAudioClient* client = nullptr;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) && client) {
                WAVEFORMATEX* mixFmt = nullptr;
                if (SUCCEEDED(client->GetMixFormat(&mixFmt)) && mixFmt) {
                    if (mixFmt->nChannels >= 4) {
                        best = dev;
                        outName = fname;
                    }
                    CoTaskMemFree(mixFmt);
                }
                client->Release();
            }
        }

        if (best) break;
        dev->Release();
    }

    col->Release();
    enumerator->Release();
    return best;
}

void HapticsSynth::AudioLoop() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    DWORD taskIdx = 0;
    HANDLE hMmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

    std::vector<float> tmpSpk(2048);
    std::vector<float> tmpL(2048);
    std::vector<float> tmpR(2048);
    auto lastProbe = std::chrono::steady_clock::now() - std::chrono::seconds(5);

    while (running_.load()) {
        if (!preferUsbHdAudio_.load()) {
            hdAudioActive_.store(false);
            {
                std::lock_guard<std::mutex> lk(epMtx_);
                endpointName_ = L"HID Mode (USB Audio Disabled)";
            }
            // Keep silent synthesis ticking at ~60Hz for BT/HID rumble envelopes & live meters!
            RenderBlock(tmpSpk.data(), tmpL.data(), tmpR.data(), 800);
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }

        auto now = std::chrono::steady_clock::now();
        if (now - lastProbe < std::chrono::milliseconds(1500)) {
            hdAudioActive_.store(false);
            RenderBlock(tmpSpk.data(), tmpL.data(), tmpR.data(), 800);
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }
        lastProbe = now;

        std::wstring epName;
        IMMDevice* dev = FindDualSense4ChDevice(epName);
        if (!dev) {
            hdAudioActive_.store(false);
            {
                std::lock_guard<std::mutex> lk(epMtx_);
                endpointName_.clear();
            }
            RenderBlock(tmpSpk.data(), tmpL.data(), tmpR.data(), 800);
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }

        IAudioClient* client = nullptr;
        IAudioRenderClient* render = nullptr;
        WAVEFORMATEX* mixFmt = nullptr;
        HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        bool started = false;
        if (hEvent && SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) && client) {
            if (SUCCEEDED(client->GetMixFormat(&mixFmt)) && mixFmt && mixFmt->nChannels >= 4) {
                REFERENCE_TIME defaultPeriod = 0, minPeriod = 0;
                client->GetDevicePeriod(&defaultPeriod, &minPeriod);
                REFERENCE_TIME bufDur = std::max<REFERENCE_TIME>(defaultPeriod, 100000); // >=10ms

                HRESULT hr = client->Initialize(
                    AUDCLNT_SHAREMODE_SHARED,
                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST,
                    bufDur, 0, mixFmt, nullptr
                );
                if (SUCCEEDED(hr) && SUCCEEDED(client->SetEventHandle(hEvent)) &&
                    SUCCEEDED(client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render))) && render) {
                    UINT32 bufFrames = 0;
                    client->GetBufferSize(&bufFrames);
                    if (bufFrames > 0) {
                        // Prime buffer with silence before Start()
                        BYTE* pData = nullptr;
                        if (SUCCEEDED(render->GetBuffer(bufFrames, &pData))) {
                            std::memset(pData, 0, bufFrames * mixFmt->nBlockAlign);
                            render->ReleaseBuffer(bufFrames, AUDCLNT_BUFFERFLAGS_SILENT);
                        }
                        if (SUCCEEDED(client->Start())) {
                            started = true;
                            hdAudioActive_.store(true);
                            {
                                std::lock_guard<std::mutex> lk(epMtx_);
                                endpointName_ = epName;
                            }

                            const int nCh = mixFmt->nChannels;
                            const bool isFloat = (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                                (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                                 reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mixFmt)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);

                            while (running_.load() && preferUsbHdAudio_.load()) {
                                DWORD w = WaitForSingleObject(hEvent, 100);
                                if (w != WAIT_OBJECT_0 && w != WAIT_TIMEOUT) break;

                                UINT32 padding = 0;
                                if (FAILED(client->GetCurrentPadding(&padding))) break;
                                UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
                                if (avail == 0) continue;

                                if (avail > tmpL.size()) {
                                    tmpSpk.resize(avail);
                                    tmpL.resize(avail);
                                    tmpR.resize(avail);
                                }
                                RenderBlock(tmpSpk.data(), tmpL.data(), tmpR.data(), int(avail), float(mixFmt->nSamplesPerSec));

                                BYTE* dst = nullptr;
                                if (FAILED(render->GetBuffer(avail, &dst))) break;

                                if (isFloat) {
                                    float* fdst = reinterpret_cast<float*>(dst);
                                    for (UINT32 i = 0; i < avail; ++i) {
                                        float* frame = fdst + i * nCh;
                                        for (int c = 0; c < nCh; ++c) frame[c] = 0.0f;
                                        // Channels 0,1 = DualSense Onboard Speaker; Channels 2,3 = Left & Right HD Haptics VCA!
                                        frame[0] = tmpSpk[i];
                                        frame[1] = tmpSpk[i];
                                        frame[2] = tmpL[i];
                                        frame[3] = tmpR[i];
                                    }
                                } else if (mixFmt->wBitsPerSample == 16) {
                                    int16_t* idst = reinterpret_cast<int16_t*>(dst);
                                    for (UINT32 i = 0; i < avail; ++i) {
                                        int16_t* frame = idst + i * nCh;
                                        for (int c = 0; c < nCh; ++c) frame[c] = 0;
                                        int16_t spk16 = int16_t(std::clamp(tmpSpk[i], -1.0f, 1.0f) * 32767.0f);
                                        frame[0] = spk16;
                                        frame[1] = spk16;
                                        frame[2] = int16_t(std::clamp(tmpL[i], -1.0f, 1.0f) * 32767.0f);
                                        frame[3] = int16_t(std::clamp(tmpR[i], -1.0f, 1.0f) * 32767.0f);
                                    }
                                } else {
                                    std::memset(dst, 0, avail * mixFmt->nBlockAlign);
                                }

                                if (FAILED(render->ReleaseBuffer(avail, 0))) break;
                            }
                            client->Stop();
                        }
                    }
                }
            }
        }

        hdAudioActive_.store(false);
        if (render) render->Release();
        if (mixFmt) CoTaskMemFree(mixFmt);
        if (client) client->Release();
        if (hEvent) CloseHandle(hEvent);
        dev->Release();
        (void)started;
    }

    if (hMmcss) AvRevertMmThreadCharacteristics(hMmcss);
    CoUninitialize();
}

} // namespace s2ds
