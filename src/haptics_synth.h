#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include "se_catalog.h"

namespace s2ds {

class HapticsSynth {
public:
    static constexpr int MAX_VOICES = 32;
    static constexpr float SAMPLE_RATE = 48000.0f;

    HapticsSynth();
    ~HapticsSynth();

    void Start();
    void Stop();

    void SetPreferUsbHdAudio(bool prefer);
    void SetMasterGain(float gain);
    void SetSpeakerGain(float gain); // 0.0 = muted, 0.0..1.0 = DualSense onboard speaker Ch 0/1

    // Trigger a procedural HD haptic preset (pan: -1.0 left .. +1.0 right)
    void TriggerPreset(HapticPreset preset, float gain, float pan = 0.0f);
    // Trigger an optional PS5-style controller speaker chime on Ch 0/1
    void TriggerSpeakerPreset(HapticPreset preset, float gain = 0.85f);

    // Continuous background layers
    void AddCameraQuake(float intensity, float durationSec);
    void SetNativeRumble(float leftLow, float rightHigh, float gain);
    void SetRainAmbience(float intensity); // 0.0 = off, 0.4 = light, 0.85 = heavy

    bool IsUsbHdAudioActive() const { return hdAudioActive_.load(); }
    std::wstring GetEndpointName() const;

    // Live meters & BT fallback envelopes (0.0 .. 1.0)
    void GetEnvelopes(float& outLeft, float& outRight, float& outLowBand, float& outHighBand) const;

private:
    struct Voice {
        bool active = false;
        HapticPreset preset = HP_NONE;
        float gain = 0.0f;
        float pan = 0.0f;       // -1..+1
        float elapsed = 0.0f;
        float duration = 0.0f;
        float phase1 = 0.0f;
        float phase2 = 0.0f;
        uint32_t rng = 0x12345678u;
        float lpState = 0.0f;
        float hpState = 0.0f;
    };

    void AudioLoop();
    void RenderBlock(float* outSpk, float* outL, float* outR, int frames, float sampleRate = SAMPLE_RATE);
    static void RenderVoiceSample(Voice& v, float dt, float& sL, float& sR);
    static float RenderSpeakerSample(Voice& v, float dt);
    static float PresetDuration(HapticPreset p);
    static float SpeakerPresetDuration(HapticPreset p);

    std::atomic<bool> running_{false};
    std::atomic<bool> preferUsbHdAudio_{true};
    std::atomic<bool> hdAudioActive_{false};
    std::atomic<float> masterGain_{0.85f};
    std::atomic<float> speakerGain_{0.65f};
    std::thread audioThread_;

    mutable std::mutex epMtx_;
    std::wstring endpointName_;

    std::mutex voiceMtx_;
    Voice voices_[MAX_VOICES]{};
    static constexpr int MAX_SPK_VOICES = 12;
    Voice spkVoices_[MAX_SPK_VOICES]{};
    uint32_t voiceCounter_ = 0;

    // Continuous layers (protected by voiceMtx_ or atomics)
    std::atomic<float> rainIntensity_{0.0f};
    std::atomic<float> nativeL_{0.0f};
    std::atomic<float> nativeR_{0.0f};
    std::atomic<float> nativeGain_{0.7f};
    float quakeAmp_ = 0.0f;
    float quakeRemain_ = 0.0f;
    float quakePhase_ = 0.0f;
    float nativePhaseL_ = 0.0f;
    float nativePhaseR_ = 0.0f;
    float rainCooldown_ = 0.0f;
    uint32_t globalRng_ = 0x9E3779B9u;

    // Output envelopes
    std::atomic<float> envLeft_{0.0f};
    std::atomic<float> envRight_{0.0f};
    std::atomic<float> envLow_{0.0f};
    std::atomic<float> envHigh_{0.0f};
    float lpFilterL_ = 0.0f;
    float lpFilterR_ = 0.0f;
};

} // namespace s2ds
