#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include "config.h"
#include "dualsense_hid.h"
#include "haptics_synth.h"

namespace s2ds {

enum class GameMode : uint8_t {
    Unknown = 0,
    Title = 1,
    Field = 2,
    Battle = 3,
    AlchemyMix = 4,
    Fishing = 5,
    Slingshot = 6,
    Sickle = 7,
    Hammer = 8,
    WeatherOp = 9,
    Menu = 10,
    Cutscene = 11,
    PhotoMode = 12
};

enum class WeatherType : uint8_t {
    Sunny = 0,
    Cloudy = 1,
    Rain = 2,
    Thunder = 3,
    Snow = 4
};

struct LoggedEvent {
    uint64_t seq = 0;
    uint64_t timestampMs = 0;
    std::string source;     // "SE", "QUAKE", "MODE", "WEATHER", "XINPUT", "TEST"
    int seId = -1;
    std::string name;
    EventCategory category = CAT_NONE;
    HapticPreset preset = HP_NONE;
    float gain = 0.0f;
    bool suppressed = false;
};

struct EngineTelemetry {
    DualSenseStatus ds;
    std::wstring audioEndpoint;
    GameMode mode = GameMode::Unknown;
    WeatherType weather = WeatherType::Sunny;
    float envLeft = 0.0f;
    float envRight = 0.0f;
    float envLow = 0.0f;
    float envHigh = 0.0f;
    uint64_t totalEventsCaptured = 0;
    bool hooksActive = false;
    bool dualGaugeArmed = false;
};

class HapticsEngine {
public:
    HapticsEngine();
    ~HapticsEngine();

    void Start(const std::wstring& configPath);
    void Stop();

    ConfigStore& GetConfigStore() { return config_; }
    void ApplyConfigNow();

    // Game event entry points (thread-safe, low-overhead)
    void OnSoundEvent(int seId, float volume = 1.0f, float pan = 0.0f);
    void OnCameraQuake(float intensity, float durationSec = 0.25f);
    void OnXInputRumble(uint16_t leftMotor, uint16_t rightMotor);
    void OnModeChanged(GameMode mode, const char* detail = nullptr);
    void OnWeatherChanged(WeatherType weather);
    void SetHooksActive(bool active) { hooksActive_.store(active); }

    // Studio Test Pad entry points
    void TestFirePreset(HapticPreset preset, float gain = 0.85f, float pan = 0.0f);
    void TestTriggerOverride(const TriggerProfile& left, const TriggerProfile& right, float durationSec = 4.0f);
    void TestLightbarFlash(uint8_t r, uint8_t g, uint8_t b, float durationSec = 1.0f);

    bool ShouldSuppressNativeRumble() const { return suppressNativeCached_.load(std::memory_order_relaxed); }

    EngineTelemetry GetTelemetry() const;
    std::deque<LoggedEvent> PopNewEvents(uint64_t afterSeq, size_t maxCount = 64) const;

    static const char* GameModeName(GameMode m);
    static const char* WeatherName(WeatherType w);

private:
    void TickLoop();
    void UpdateContextOutputs(const Config& cfg);
    void PushEvent(const LoggedEvent& ev);

    ConfigStore config_;
    DualSenseHid hid_;
    HapticsSynth synth_;

    std::atomic<bool> running_{false};
    std::atomic<bool> hooksActive_{false};
    std::atomic<GameMode> mode_{GameMode::Unknown};
    std::atomic<WeatherType> weather_{WeatherType::Sunny};
    std::atomic<uint64_t> totalCaptured_{0};
    std::thread tickThread_;

    // Footstep L/R alternation & SE dedup cooldowns
    std::atomic<bool> footLeftNext_{true};
    std::atomic<float> lastFootPan_{-0.72f};
    std::atomic<bool> suppressNativeCached_{false};
    std::atomic<bool> dualGaugeArmed_{false};
    std::mutex cdMtx_;
    uint64_t lastSeMs_[SE_TABLE_COUNT]{};

    // Temporary trigger kick / override (e.g., fishing bite pulse or Studio test button)
    std::mutex trigMtx_;
    bool hasTempTrigger_ = false;
    TriggerProfile tempLeft_{};
    TriggerProfile tempRight_{};
    uint64_t tempTriggerUntilMs_ = 0;

    // Event ring buffer for Studio GUI
    mutable std::mutex logMtx_;
    std::deque<LoggedEvent> eventLog_;
    uint64_t eventSeq_ = 0;
};

} // namespace s2ds
