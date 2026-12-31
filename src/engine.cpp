#include "engine.h"
#include <algorithm>
#include <chrono>
#include <cstring>

namespace s2ds {

static uint64_t nowMs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

const char* HapticsEngine::GameModeName(GameMode m) {
    switch (m) {
        case GameMode::Title: return "Title";
        case GameMode::Field: return "Field";
        case GameMode::Battle: return "Battle";
        case GameMode::AlchemyMix: return "AlchemyMix";
        case GameMode::Fishing: return "Fishing";
        case GameMode::Slingshot: return "Slingshot";
        case GameMode::Sickle: return "Sickle";
        case GameMode::Hammer: return "Hammer";
        case GameMode::WeatherOp: return "WeatherOp";
        case GameMode::Menu: return "Menu";
        case GameMode::Cutscene: return "Cutscene";
        case GameMode::PhotoMode: return "PhotoMode";
        default: return "Unknown";
    }
}

const char* HapticsEngine::WeatherName(WeatherType w) {
    switch (w) {
        case WeatherType::Sunny: return "Sunny";
        case WeatherType::Cloudy: return "Cloudy";
        case WeatherType::Rain: return "Rain";
        case WeatherType::Thunder: return "Thunder";
        case WeatherType::Snow: return "Snow";
        default: return "Sunny";
    }
}

HapticsEngine::HapticsEngine() {
    std::memset(lastSeMs_, 0, sizeof(lastSeMs_));
}

HapticsEngine::~HapticsEngine() {
    Stop();
}

void HapticsEngine::Start(const std::wstring& configPath) {
    if (running_.exchange(true)) return;
    if (!configPath.empty()) {
        if (!config_.LoadFromFile(configPath)) {
            config_.SaveToFile(configPath);
        }
    }
    ApplyConfigNow();
    synth_.Start();
    hid_.Start();
    tickThread_ = std::thread(&HapticsEngine::TickLoop, this);
}

void HapticsEngine::Stop() {
    if (!running_.exchange(false)) return;
    if (tickThread_.joinable()) tickThread_.join();
    synth_.Stop();
    hid_.Stop();
}

void HapticsEngine::ApplyConfigNow() {
    Config cfg = config_.Get();
    synth_.SetPreferUsbHdAudio(cfg.preferUsbHdAudio);
    synth_.SetMasterGain(cfg.enabled ? cfg.masterGain : 0.0f);
    synth_.SetSpeakerGain((cfg.enabled && cfg.enableSpeaker) ? cfg.speakerVolume : 0.0f);
    hid_.SetSpeakerRouting(cfg.enabled && cfg.enableSpeaker, cfg.speakerVolume);
    hid_.SetTriggerScale(cfg.enableAdaptiveTriggers && cfg.enabled ? cfg.triggerStrength : 0.0f);
    UpdateContextOutputs(cfg);
}

void HapticsEngine::PushEvent(const LoggedEvent& evIn) {
    std::lock_guard<std::mutex> lk(logMtx_);
    LoggedEvent ev = evIn;
    ev.seq = ++eventSeq_;
    ev.timestampMs = nowMs();
    eventLog_.push_back(std::move(ev));
    while (eventLog_.size() > 250) eventLog_.pop_front();
}

void HapticsEngine::OnModeChanged(GameMode mode, const char* detail) {
    GameMode prev = mode_.exchange(mode);
    if (prev == mode) return;
    if (mode == GameMode::Title) {
        dualGaugeArmed_.store(false, std::memory_order_relaxed);
    }
    totalCaptured_.fetch_add(1);
    LoggedEvent ev;
    ev.source = "MODE";
    ev.name = detail ? std::string(GameModeName(mode)) + " (" + detail + ")" : GameModeName(mode);
    PushEvent(ev);
    UpdateContextOutputs(config_.Get());
}

void HapticsEngine::OnWeatherChanged(WeatherType weather) {
    WeatherType prev = weather_.exchange(weather);
    if (prev == weather) return;
    totalCaptured_.fetch_add(1);
    LoggedEvent ev;
    ev.source = "WEATHER";
    ev.name = WeatherName(weather);
    ev.category = CAT_WEATHER;
    PushEvent(ev);
    UpdateContextOutputs(config_.Get());
}

void HapticsEngine::OnCameraQuake(float intensity, float durationSec) {
    Config cfg = config_.Get();
    totalCaptured_.fetch_add(1);
    if (!cfg.enabled || !cfg.enableCameraQuake || intensity <= 0.01f) return;

    float scaled = std::clamp(intensity * cfg.cameraQuakeGain, 0.0f, 1.2f);
    synth_.AddCameraQuake(scaled, durationSec);

    LoggedEvent ev;
    ev.source = "QUAKE";
    ev.name = "CameraQuake";
    ev.category = CAT_EVENT;
    ev.preset = HP_EARTHQUAKE;
    ev.gain = scaled;
    PushEvent(ev);
}

void HapticsEngine::OnXInputRumble(uint16_t leftMotor, uint16_t rightMotor) {
    Config cfg = config_.Get();
    float l = float(leftMotor) / 65535.0f;
    float r = float(rightMotor) / 65535.0f;
    if (!cfg.enabled) {
        synth_.SetNativeRumble(0.0f, 0.0f, 0.0f);
        return;
    }
    synth_.SetNativeRumble(l, r, cfg.nativeRumbleGain);
    if (l > 0.05f || r > 0.05f) {
        totalCaptured_.fetch_add(1);
        LoggedEvent ev;
        ev.source = "XINPUT";
        ev.name = "XInputSetState";
        ev.gain = std::max(l, r) * cfg.nativeRumbleGain;
        PushEvent(ev);
    }
}

void HapticsEngine::OnSoundEvent(int seId, float volume, float pan) {
    if (seId < 0 || seId >= SE_TABLE_COUNT) return;
    totalCaptured_.fetch_add(1);

    const SeEntry& def = kSeCatalog[seId];
    Config cfg = config_.Get();

    // Auto-infer weather & mode side-effects from explicit SE_IDs (works both on weather switch AND map load / fast-travel!)
    if (seId == 1705 || seId == 1612 || seId == 1613 || seId == 1621 || seId == 1622 || seId == 1629)
        OnWeatherChanged(WeatherType::Sunny);
    else if (seId == 1706)
        OnWeatherChanged(WeatherType::Cloudy);
    else if (seId == 1707)
        OnWeatherChanged(WeatherType::Rain); // Explicit weather change to Rain always applies
    else if (seId == 1160 || seId == 1161 || seId == 1374 ||
             seId == 1638 || seId == 1639 || seId == 1642 || seId == 1643 || seId == 1646) {
        // Implicit rain cues must NOT downgrade an active Thunderstorm back to Rain!
        if (weather_.load() != WeatherType::Thunder) OnWeatherChanged(WeatherType::Rain);
    }
    else if (seId == 1708 || seId == 1162 || seId == 1616)
        OnWeatherChanged(WeatherType::Thunder);
    else if (seId == 1709 || seId == 1373 || seId == 1375 || (seId >= 1409 && seId <= 1420) ||
             seId == 1640 || seId == 1641 || seId == 1644 || seId == 1645 || seId == 1647)
        OnWeatherChanged(WeatherType::Snow);
    else if (seId == 1119) OnModeChanged(GameMode::Battle, "SE_BATTLE_START");
    else if (seId == 1498) OnModeChanged(GameMode::AlchemyMix, "SE_MIX_START");

    EventCategory cat = def.category;
    HapticPreset preset = def.preset;
    float baseGain = def.baseGain;
    bool allow = (cat != CAT_NONE && preset != HP_NONE);

    // Check custom per-SE override
    auto it = cfg.seOverrides.find(seId);
    if (it != cfg.seOverrides.end()) {
        allow = it->second.enabled && (it->second.preset != HP_NONE);
        preset = it->second.preset;
        baseGain = it->second.gain;
        if (cat == CAT_NONE) cat = CAT_EVENT;
    }

    if (!cfg.enabled || !allow || !cfg.categoryEnabled[cat]) {
        if (cfg.debugLogEvents) {
            LoggedEvent ev;
            ev.source = "SE";
            ev.seId = seId;
            ev.name = def.name;
            ev.category = cat;
            ev.preset = preset;
            ev.gain = 0.0f;
            ev.suppressed = true;
            PushEvent(ev);
        }
        return;
    }

    // Anti-spam cooldown per SE_ID (prevents muddy buzz on rapid loops)
    uint64_t tNow = nowMs();
    uint64_t minGap = 45;
    if (cat == CAT_FOOTSTEP) minGap = 110;
    else if (cat == CAT_UI) minGap = 35;
    else if (cat == CAT_WEATHER) minGap = 240;
    else if (preset == HP_MIX_POT_STIR) minGap = 300;

    {
        std::lock_guard<std::mutex> lk(cdMtx_);
        if (tNow - lastSeMs_[seId] < minGap) return;
        lastSeMs_[seId] = tNow;
    }

    float finalGain = baseGain * cfg.categoryGain[cat] * std::clamp(volume, 0.15f, 1.35f);

    // Stereo footstep alternation (Left foot -> Left actuator, Right foot -> Right actuator!)
    // SE_FOT_015_ADD_RAIN (1374) layers on top of the SAME step in rain — reuse the current foot's side without flipping!
    float finalPan = pan;
    if (cat == CAT_FOOTSTEP && cfg.enableStereoFootsteps) {
        if (seId == 1374) {
            finalPan = lastFootPan_.load(std::memory_order_relaxed);
        } else {
            bool left = footLeftNext_.exchange(!footLeftNext_.load());
            finalPan = left ? -0.72f : 0.72f;
            lastFootPan_.store(finalPan, std::memory_order_relaxed);
        }
    }

    synth_.TriggerPreset(preset, finalGain, finalPan);
    if (cfg.enableSpeaker && cfg.speakerVolume > 0.01f) {
        synth_.TriggerSpeakerPreset(preset, std::clamp(baseGain * 1.05f, 0.35f, 1.15f));
    }

    // Contextual Lightbar flashes & Dynamic Trigger kicks!
    if (cfg.enableLightbar) {
        if (seId == 1719) hid_.FlashLightbar(255, 65, 25, 0.35f);       // SE_SYS_040_ENEMY_FOUND alert!
        else if (seId == 1117) hid_.FlashLightbar(255, 85, 225, 0.65f); // SE_BSY_008_DGMAX Dual Trigger ready!
        else if (seId == 1116) hid_.FlashLightbar(255, 215, 95, 0.32f); // SE_BSY_007_TPMAX
        else if (seId == 1210) hid_.FlashLightbar(235, 248, 255, 0.28f);// SE_ETC_001_PHOTO_MODE shutter flash
        else if (preset == HP_AURA_BREAK) hid_.FlashLightbar(255, 235, 110, 0.50f);
        else if (preset == HP_HIT_CRITICAL) hid_.FlashLightbar(255, 195, 40, 0.32f);
        else if (preset == HP_SUPPORT_GUARD || preset == HP_GUARD_BLOCK) hid_.FlashLightbar(60, 185, 255, 0.32f);
        else if (preset == HP_DUAL_TRIGGER_CLIMAX) hid_.FlashLightbar(255, 95, 235, 0.70f);
        else if (preset == HP_WEATHER_THUNDER || preset == HP_MAGIC_THUNDER) hid_.FlashLightbar(220, 195, 255, 0.28f);
        else if (preset == HP_MAGIC_FIRE) hid_.FlashLightbar(255, 85, 15, 0.36f);
        else if (preset == HP_MAGIC_ICE) hid_.FlashLightbar(95, 235, 255, 0.36f);
        else if (preset == HP_MAGIC_HEAL) hid_.FlashLightbar(80, 255, 135, 0.45f);
        else if (preset == HP_MIX_LINK || preset == HP_MIX_LVUP) hid_.FlashLightbar(255, 215, 85, 0.35f);
        else if (preset == HP_MIX_GREAT_SUCCESS || preset == HP_MIX_COMPLETE) hid_.FlashLightbar(255, 240, 120, 0.65f);
        else if (preset == HP_WEATHER_SWITCH) hid_.FlashLightbar(175, 230, 255, 0.55f);
    }

    // Track Dual Gauge >= 100% readiness (SE_BSY_008_DGMAX = 1117) and release upon Dual Trigger execution (42..121)
    if (seId == 1117) {
        dualGaugeArmed_.store(true, std::memory_order_relaxed);
        if (cfg.enableAdaptiveTriggers && cfg.triggerBattleDualTrigger) {
            TriggerProfile cock{TriggerMode::SectionClick, 30, 112, 225, 0};
            TriggerProfile off{};
            TestTriggerOverride(cock, off, 0.26f);
        }
    } else if (seId >= 42 && seId <= 121) {
        // Dual Trigger ultimate skill SEs (SE_BAL_043_DTSP_* .. SE_BAL_122_DTAO_*) consume DG
        dualGaugeArmed_.store(false, std::memory_order_relaxed);
        if (cfg.enableAdaptiveTriggers && cfg.triggerBattleDualTrigger) {
            TriggerProfile off{};
            TestTriggerOverride(off, off, 3.0f);
        }
    }

    if (cfg.enableAdaptiveTriggers && cfg.triggerCustomMinigameR2) {
        if (preset == HP_FISHING_BITE) {
            // Optional Steam Input custom R2 remap: high-tension fish struggle on R2
            TriggerProfile off{};
            TriggerProfile tug{TriggerMode::Vibration, 1, 7, 36, 0};
            TestTriggerOverride(off, tug, 0.55f);
        } else if (preset == HP_SLINGSHOT_PULL) {
            TriggerProfile off{};
            TriggerProfile bow{TriggerMode::BowElastic, 2, 7, 6, 5};
            TestTriggerOverride(off, bow, 1.5f);
        } else if (preset == HP_SLINGSHOT_FIRE) {
            TriggerProfile off{};
            TestTriggerOverride(off, off, 0.20f);
        }
    }

    LoggedEvent ev;
    ev.source = "SE";
    ev.seId = seId;
    ev.name = def.name;
    ev.category = cat;
    ev.preset = preset;
    ev.gain = finalGain;
    PushEvent(ev);
}

void HapticsEngine::TestFirePreset(HapticPreset preset, float gain, float pan) {
    synth_.TriggerPreset(preset, gain, pan);
    Config cfg = config_.Get();
    if (cfg.enableSpeaker && cfg.speakerVolume > 0.01f) {
        synth_.TriggerSpeakerPreset(preset, gain);
    }
    LoggedEvent ev;
    ev.source = "TEST";
    ev.name = (preset < HP_COUNT) ? kPresetNames[preset] : "Unknown";
    ev.preset = preset;
    ev.gain = gain;
    PushEvent(ev);
}

void HapticsEngine::TestTriggerOverride(const TriggerProfile& left, const TriggerProfile& right, float durationSec) {
    std::lock_guard<std::mutex> lk(trigMtx_);
    hasTempTrigger_ = true;
    tempLeft_ = left;
    tempRight_ = right;
    tempTriggerUntilMs_ = nowMs() + uint64_t(std::max(0.05f, durationSec) * 1000.0f);
}

void HapticsEngine::TestLightbarFlash(uint8_t r, uint8_t g, uint8_t b, float durationSec) {
    hid_.FlashLightbar(r, g, b, durationSec);
}

void HapticsEngine::UpdateContextOutputs(const Config& cfg) {
    GameMode m = mode_.load();
    WeatherType w = weather_.load();

    // 1. Ambient rain haptics on Field / PhotoMode when raining/thundering
    if (cfg.enabled && cfg.enableWeatherAmbience && cfg.categoryEnabled[CAT_WEATHER] &&
        (m == GameMode::Field || m == GameMode::PhotoMode || m == GameMode::Fishing || m == GameMode::Slingshot || m == GameMode::Unknown)) {
        if (w == WeatherType::Rain) synth_.SetRainAmbience(0.45f * cfg.categoryGain[CAT_WEATHER]);
        else if (w == WeatherType::Thunder) synth_.SetRainAmbience(0.75f * cfg.categoryGain[CAT_WEATHER]);
        else synth_.SetRainAmbience(0.0f);
    } else {
        synth_.SetRainAmbience(0.0f);
    }

    // 2. Dynamic Lightbar Color
    if (cfg.enabled && cfg.enableLightbar) {
        if (!cfg.lightbarDynamic) {
            hid_.SetTargetLightbar(cfg.customLightbarR, cfg.customLightbarG, cfg.customLightbarB, cfg.lightbarBrightness);
        } else {
            uint8_t r = 70, g = 175, b = 255;
            switch (m) {
                case GameMode::Battle:
                    if (dualGaugeArmed_.load(std::memory_order_relaxed)) {
                        r = 255; g = 45; b = 135; // Vivid Crimson-Magenta: Dual Trigger Armed!
                    } else {
                        r = 255; g = 35; b = 50;  // Vivid Battle Crimson
                    }
                    break;
                case GameMode::AlchemyMix: r = 255; g = 145; b = 20;  break; // Warm Alchemy Amber
                case GameMode::PhotoMode:  r = 205; g = 232; b = 255; break; // Crisp Camera Ice-White
                case GameMode::Fishing:    r = 25;  g = 225; b = 185; break; // Lakeside Teal
                case GameMode::Slingshot:  r = 70;  g = 240; b = 60;  break; // Aiming Emerald
                case GameMode::WeatherOp:  r = 185; g = 120; b = 255; break; // Dreamscape Crystal
                case GameMode::Title:      r = 90;  g = 185; b = 255; break; // Sophie Sky Blue
                default:
                    switch (w) {
                        case WeatherType::Sunny:   r = 255; g = 195; b = 55;  break; // Warm Sunlight Gold
                        case WeatherType::Cloudy:  r = 135; g = 170; b = 235; break; // Soft Periwinkle
                        case WeatherType::Rain:    r = 30;  g = 120; b = 255; break; // Vivid Rain Azure
                        case WeatherType::Thunder: r = 165; g = 55;  b = 255; break; // Electric Thunder Violet
                        case WeatherType::Snow:    r = 90;  g = 235; b = 255; break; // Snow Frost Cyan
                    }
                    break;
            }
            hid_.SetTargetLightbar(r, g, b, cfg.lightbarBrightness);
        }
    } else {
        hid_.SetTargetLightbar(0, 0, 0, 0.0f);
    }

    // 3. Context-Aware Adaptive Triggers (L2 / R2 — 100% aligned with verified Steam/PS4 controls!)
    TriggerProfile left{}, right{};
    bool useTemp = false;
    {
        std::lock_guard<std::mutex> lk(trigMtx_);
        if (hasTempTrigger_) {
            if (nowMs() < tempTriggerUntilMs_) {
                left = tempLeft_;
                right = tempRight_;
                useTemp = true;
            } else {
                hasTempTrigger_ = false;
            }
        }
    }

    if (!useTemp && cfg.enabled && cfg.enableAdaptiveTriggers) {
        switch (m) {
            case GameMode::Field:
                // Official controls: R1 = Sprint, L2/R2 = Camera Zoom Out/In (Off by default; optional symmetric optical zoom!)
                if (cfg.triggerFieldCameraZoom) {
                    left  = TriggerProfile{TriggerMode::FeedbackRamp, 2, 3, 0, 0};
                    right = TriggerProfile{TriggerMode::FeedbackRamp, 2, 3, 0, 0};
                }
                break;

            case GameMode::PhotoMode:
                // Official controls: L2/R2 = Camera Zoom Out/In -> symmetric smooth DSLR zoom-ring feel!
                if (cfg.triggerPhotoZoom) {
                    left  = TriggerProfile{TriggerMode::FeedbackRamp, 1, 4, 0, 0};
                    right = TriggerProfile{TriggerMode::FeedbackRamp, 1, 4, 0, 0};
                }
                break;

            case GameMode::AlchemyMix:
                // Official controls: L2 = Char Switch / Check Traits / Mirror Flip; R2 = Char Switch / Auto-Add / Mirror Flip
                // Symmetric light tactile detent (also guards R2 Auto-Add against accidental taps!)
                if (cfg.triggerAlchemyDetent) {
                    left  = TriggerProfile{TriggerMode::SectionClick, 42, 96, 105, 0};
                    right = TriggerProfile{TriggerMode::SectionClick, 42, 96, 105, 0};
                }
                break;

            case GameMode::Battle:
                // Official controls (Plan 4A): L2 = Dual Trigger (ultimate), R2 = unbound (always Off!).
                // Support Guard = face buttons, Twin Action = L1 + face buttons.
                if (cfg.triggerBattleDualTrigger) {
                    bool armed = dualGaugeArmed_.load(std::memory_order_relaxed);
                    if (armed) {
                        // DG >= 100%: firm cocked ultimate safety wall on L2!
                        left = TriggerProfile{TriggerMode::SectionClick, 40, 132, 215, 0};
                    } else if (!cfg.triggerBattleDgOnly) {
                        // Baseline battle: crisp medium safety detent on L2
                        left = TriggerProfile{TriggerMode::SectionClick, 55, 118, 135, 0};
                    }
                }
                break;

            case GameMode::Slingshot:
                // Official minigames use Left Stick + Confirm (not R2); only enable if player custom-remapped R2!
                if (cfg.triggerCustomMinigameR2) {
                    right = TriggerProfile{TriggerMode::BowElastic, 2, 7, 6, 5};
                }
                break;

            case GameMode::Fishing:
                if (cfg.triggerCustomMinigameR2) {
                    right = TriggerProfile{TriggerMode::Vibration, 2, 4, 24, 0};
                }
                break;

            case GameMode::Hammer:
            case GameMode::Sickle:
                if (cfg.triggerCustomMinigameR2) {
                    right = TriggerProfile{TriggerMode::SectionClick, 45, 115, 175, 0};
                }
                break;

            default:
                break;
        }
    }

    hid_.SetTriggerScale(cfg.enabled && cfg.enableAdaptiveTriggers ? cfg.triggerStrength : 0.0f);
    hid_.SetTriggers(left, right);
}

void HapticsEngine::TickLoop() {
    while (running_.load()) {
        bool hdActive = synth_.IsUsbHdAudioActive();
        hid_.SetUsbHdAudioActive(hdActive);

        // Feed dual-band synthesized envelopes into DualSense HID motors (automatically used on BT or HID mode!)
        float eL = 0, eR = 0, eLow = 0, eHigh = 0;
        synth_.GetEnvelopes(eL, eR, eLow, eHigh);
        hid_.SetHidRumble(eLow, eHigh);

        Config cfg = config_.Get();
        bool suppress = cfg.enabled && cfg.suppressNativeXInputRumble &&
                        (hid_.IsConnected() || hdActive);
        suppressNativeCached_.store(suppress, std::memory_order_relaxed);
        UpdateContextOutputs(cfg);

        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

EngineTelemetry HapticsEngine::GetTelemetry() const {
    EngineTelemetry t;
    t.ds = hid_.GetStatus();
    t.audioEndpoint = synth_.GetEndpointName();
    t.mode = mode_.load();
    t.weather = weather_.load();
    synth_.GetEnvelopes(t.envLeft, t.envRight, t.envLow, t.envHigh);
    t.totalEventsCaptured = totalCaptured_.load();
    t.hooksActive = hooksActive_.load();
    t.dualGaugeArmed = dualGaugeArmed_.load(std::memory_order_relaxed);
    return t;
}

std::deque<LoggedEvent> HapticsEngine::PopNewEvents(uint64_t afterSeq, size_t maxCount) const {
    std::lock_guard<std::mutex> lk(logMtx_);
    std::deque<LoggedEvent> out;
    for (const auto& ev : eventLog_) {
        if (ev.seq > afterSeq) {
            out.push_back(ev);
            if (out.size() >= maxCount) break;
        }
    }
    return out;
}

} // namespace s2ds
