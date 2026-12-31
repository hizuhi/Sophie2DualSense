// Standalone C-ABI DLL wrapper for Sophie2DualSense Studio Offline Preview Mode
#include "engine.h"
#include <cstring>
#include <memory>
#include <mutex>

static std::mutex g_apiMtx;
static std::unique_ptr<s2ds::HapticsEngine> g_engine;
static std::unique_ptr<s2ds::DualSenseHid> g_hidRelay;

extern "C" {

__declspec(dllexport) int s2ds_start(const wchar_t* configPath) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine) {
        g_engine = std::make_unique<s2ds::HapticsEngine>();
        g_engine->Start(configPath ? std::wstring(configPath) : L"");
    }
    return 1;
}

__declspec(dllexport) void s2ds_stop() {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (g_engine) {
        g_engine->Stop();
        g_engine.reset();
    }
}

__declspec(dllexport) void s2ds_apply_config_json(const char* json, int save) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine || !json) return;
    g_engine->GetConfigStore().ApplyJsonPatch(json);
    g_engine->ApplyConfigNow();
    if (save) g_engine->GetConfigStore().SaveToFile(L"");
}

__declspec(dllexport) int s2ds_get_config_json(char* outBuf, int bufLen) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine || !outBuf || bufLen <= 1) return 0;
    std::string j = g_engine->GetConfigStore().ToJson();
    int n = int(std::min<size_t>(j.size(), size_t(bufLen - 1)));
    std::memcpy(outBuf, j.data(), size_t(n));
    outBuf[n] = '\0';
    return n;
}

__declspec(dllexport) void s2ds_test_preset(int preset, float gain, float pan) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine) return;
    if (preset > 0 && preset < s2ds::HP_COUNT) {
        g_engine->TestFirePreset(static_cast<s2ds::HapticPreset>(preset), gain, pan);
    }
}

__declspec(dllexport) void s2ds_test_trigger(int lm, int l0, int l1, int l2, int l3,
                                             int rm, int r0, int r1, int r2, int r3, float dur) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine) return;
    s2ds::TriggerProfile lp{static_cast<s2ds::TriggerMode>(lm), uint8_t(l0), uint8_t(l1), uint8_t(l2), uint8_t(l3)};
    s2ds::TriggerProfile rp{static_cast<s2ds::TriggerMode>(rm), uint8_t(r0), uint8_t(r1), uint8_t(r2), uint8_t(r3)};
    g_engine->TestTriggerOverride(lp, rp, dur);
}

__declspec(dllexport) void s2ds_test_lightbar(int r, int g, int b, float dur) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine) return;
    g_engine->TestLightbarFlash(uint8_t(r), uint8_t(g), uint8_t(b), dur);
}

__declspec(dllexport) void s2ds_simulate_se(int seId) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine) return;
    g_engine->OnSoundEvent(seId, 1.0f, 0.0f);
}

__declspec(dllexport) void s2ds_simulate_mode(int mode) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine) return;
    if (mode >= 0 && mode <= int(s2ds::GameMode::PhotoMode)) {
        g_engine->OnModeChanged(static_cast<s2ds::GameMode>(mode), "OfflineSim");
    }
}

struct CTelemetry {
    int conn;
    int isEdge;
    int hdAudio;
    int mode;
    int weather;
    float envL;
    float envR;
    int lightR, lightG, lightB;
    int leftTrigMode, rightTrigMode;
};

__declspec(dllexport) void s2ds_get_telemetry(CTelemetry* out) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_engine || !out) return;
    auto t = g_engine->GetTelemetry();
    out->conn = int(t.ds.conn);
    out->isEdge = t.ds.isEdge ? 1 : 0;
    out->hdAudio = t.ds.usbHdAudioActive ? 1 : 0;
    out->mode = int(t.mode);
    out->weather = int(t.weather);
    out->envL = t.envLeft;
    out->envR = t.envRight;
    out->lightR = t.ds.lightR;
    out->lightG = t.ds.lightG;
    out->lightB = t.ds.lightB;
    out->leftTrigMode = int(t.ds.leftTrigger.mode);
    out->rightTrigMode = int(t.ds.rightTrigger.mode);
}

// External HID-only Relay (used automatically by Studio when Steam Input cloaks HID inside the game process!)
__declspec(dllexport) void s2ds_hid_relay_start() {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_hidRelay) {
        g_hidRelay = std::make_unique<s2ds::DualSenseHid>();
        g_hidRelay->Start();
    }
}

__declspec(dllexport) void s2ds_hid_relay_stop() {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (g_hidRelay) {
        g_hidRelay->Stop();
        g_hidRelay.reset();
    }
}

__declspec(dllexport) void s2ds_hid_relay_update(
    int hdAudioActive, float trigScale,
    int lm, int l0, int l1, int l2, int l3,
    int rm, int r0, int r1, int r2, int r3,
    int r, int g, int b, float envLow, float envHigh,
    int spkEn, float spkVol) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_hidRelay) return;
    g_hidRelay->SetUsbHdAudioActive(hdAudioActive != 0);
    g_hidRelay->SetTriggerScale(trigScale);
    s2ds::TriggerProfile lp{static_cast<s2ds::TriggerMode>(lm), uint8_t(l0), uint8_t(l1), uint8_t(l2), uint8_t(l3)};
    s2ds::TriggerProfile rp{static_cast<s2ds::TriggerMode>(rm), uint8_t(r0), uint8_t(r1), uint8_t(r2), uint8_t(r3)};
    g_hidRelay->SetTriggers(lp, rp);
    g_hidRelay->SetTargetLightbar(uint8_t(r), uint8_t(g), uint8_t(b), 1.0f);
    g_hidRelay->SetSpeakerRouting(spkEn != 0, spkVol);
    g_hidRelay->SetHidRumble(envLow, envHigh);
}

__declspec(dllexport) int s2ds_hid_relay_get_conn(int* outIsEdge) {
    std::lock_guard<std::mutex> lk(g_apiMtx);
    if (!g_hidRelay) return 0;
    auto st = g_hidRelay->GetStatus();
    if (outIsEdge) *outIsEdge = st.isEdge ? 1 : 0;
    return int(st.conn);
}

} // extern "C"
