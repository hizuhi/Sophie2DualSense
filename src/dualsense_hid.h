#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <windows.h>

namespace s2ds {

enum class ConnectionType : uint8_t {
    Disconnected = 0,
    USB = 1,
    Bluetooth = 2
};

enum class TriggerMode : uint8_t {
    Off = 0,
    Continuous = 1,     // Smooth resistance from startPos (0..255), force (0..255)
    SectionClick = 2,   // Tactile click/wall between startPos..endPos, force (0..255)
    BowElastic = 3,     // Elastic slingshot/bow pull: startZone(2..7), endZone(3..8), force(0..7), snap(0..7)
    FeedbackRamp = 4,   // Progressive 10-zone ramp starting at startZone(0..9) up to maxStrength(1..7)
    Vibration = 5       // Oscillating trigger vibration: startPos(0..255), amplitude(0..255), freqHz(1..255)
};

struct TriggerProfile {
    TriggerMode mode = TriggerMode::Off;
    uint8_t p0 = 0; // startPos / startZone
    uint8_t p1 = 0; // endPos / endZone / force
    uint8_t p2 = 0; // force / freqHz
    uint8_t p3 = 0; // snapForce
    bool operator==(const TriggerProfile& o) const {
        return mode == o.mode && p0 == o.p0 && p1 == o.p1 && p2 == o.p2 && p3 == o.p3;
    }
    bool operator!=(const TriggerProfile& o) const { return !(*this == o); }
};

struct DualSenseStatus {
    ConnectionType conn = ConnectionType::Disconnected;
    bool isEdge = false;
    bool usbHdAudioActive = false;
    uint8_t lightR = 0, lightG = 0, lightB = 0;
    uint8_t desiredLightR = 0, desiredLightG = 0, desiredLightB = 0;
    TriggerProfile leftTrigger;
    TriggerProfile rightTrigger;
    uint8_t hidMotorLeft = 0;
    uint8_t hidMotorRight = 0;
};

class DualSenseHid {
public:
    DualSenseHid();
    ~DualSenseHid();

    void Start();
    void Stop();

    void SetUsbHdAudioActive(bool active);
    void SetTriggerScale(float scale);
    void SetTriggers(const TriggerProfile& left, const TriggerProfile& right);
    void SetTargetLightbar(uint8_t r, uint8_t g, uint8_t b, float brightness);
    void FlashLightbar(uint8_t r, uint8_t g, uint8_t b, float durationSec);
    void SetSpeakerRouting(bool enabled, float volume);
    void SetHidRumble(float leftLow, float rightHigh);

    ConnectionType GetConnectionType() const { return connType_.load(); }
    bool IsConnected() const { return connType_.load() != ConnectionType::Disconnected; }
    DualSenseStatus GetStatus() const;

private:
    void WorkerLoop();
    bool TryConnect();
    bool TryConnectWin32();
    bool TryConnectNt();
    bool WriteReport(const uint8_t* data, DWORD len);
    void CloseDevice();
    void AdvanceLightbar(float dt, uint8_t& outR, uint8_t& outG, uint8_t& outB);
    bool SendReport(bool forceAll);
    static void EncodeTrigger(const TriggerProfile& prof, float scale, uint8_t out[11]);
    static uint32_t ComputeBtCrc32(const uint8_t* data, size_t len);

    std::atomic<bool> running_{false};
    std::atomic<ConnectionType> connType_{ConnectionType::Disconnected};
    std::atomic<bool> isEdge_{false};
    std::atomic<bool> usbHdAudioActive_{false};
    std::thread worker_;

    HANDLE hDev_ = INVALID_HANDLE_VALUE;
    bool useNtIo_ = false;
    bool preferWin32Connect_ = false;
    uint16_t outputReportLen_ = 0;
    uint8_t btSeq_ = 0;
    bool needInitPacket_ = true;

    mutable std::mutex stateMtx_;
    TriggerProfile targetLeft_{};
    TriggerProfile targetRight_{};
    TriggerProfile lastSentLeft_{};
    TriggerProfile lastSentRight_{};
    float triggerScale_ = 0.8f;
    float lastSentTrigScale_ = -1.0f;
    uint32_t keepAliveTicks_ = 0;

    float curR_ = 90.0f, curG_ = 180.0f, curB_ = 255.0f;
    float dstR_ = 90.0f, dstG_ = 180.0f, dstB_ = 255.0f;
    float lightBright_ = 0.75f;
    float flashR_ = 0.0f, flashG_ = 0.0f, flashB_ = 0.0f;
    float flashRemain_ = 0.0f;
    float flashTotal_ = 0.25f;

    uint8_t lastLightR_ = 0, lastLightG_ = 0, lastLightB_ = 0;
    uint8_t desiredR_ = 0, desiredG_ = 0, desiredB_ = 0;
    bool speakerEnabled_ = true;
    float speakerVolume_ = 0.65f;
    bool lastSentSpeakerEn_ = false;
    uint8_t lastSentSpeakerVol_ = 255;
    float hidMotorL_ = 0.0f;
    float hidMotorR_ = 0.0f;
    uint8_t lastMotorL_ = 0, lastMotorR_ = 0;
    bool prevLegacyRumbleSent_ = false;
};

} // namespace s2ds
