#include "engine.h"
#include <cstdio>
#include <windows.h>

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::printf("=== Sophie2DualSense Hardware Verification ===\n");
    s2ds::HapticsEngine eng;
    eng.Start(L"");

    // Wait up to 3s for USB HID + 4ch WASAPI HD Audio to attach
    for (int i = 0; i < 30; ++i) {
        auto t = eng.GetTelemetry();
        if (t.ds.conn != s2ds::ConnectionType::Disconnected && t.ds.usbHdAudioActive) {
            break;
        }
        Sleep(100);
    }

    auto t = eng.GetTelemetry();
    const char* connStr = (t.ds.conn == s2ds::ConnectionType::USB) ? "USB"
                        : (t.ds.conn == s2ds::ConnectionType::Bluetooth) ? "Bluetooth" : "Disconnected";
    std::printf("HID Connection : %s%s\n", connStr, t.ds.isEdge ? " (DualSense Edge)" : "");
    std::printf("USB HD Audio   : %s\n", t.ds.usbHdAudioActive ? "ACTIVE (4ch 48kHz WASAPI)" : "Inactive (HID Rumble Fallback)");
    if (!t.audioEndpoint.empty()) {
        std::wprintf(L"Audio Endpoint : %ls\n", t.audioEndpoint.c_str());
    }

    if (t.ds.conn != s2ds::ConnectionType::Disconnected || t.ds.usbHdAudioActive) {
        std::printf("\n[1/4] Testing Alchemy Link + Lightbar Amber...\n");
        eng.OnModeChanged(s2ds::GameMode::AlchemyMix, "HWTest");
        eng.TestFirePreset(s2ds::HP_MIX_PUT, 0.85f, 0.0f);
        Sleep(250);
        eng.TestFirePreset(s2ds::HP_MIX_LINK, 0.90f, 0.0f);
        Sleep(450);

        std::printf("[2/4] Testing Aura Break Shatter + Shockwave...\n");
        eng.OnModeChanged(s2ds::GameMode::Battle, "HWTest");
        eng.TestFirePreset(s2ds::HP_AURA_BREAK, 0.95f, 0.0f);
        Sleep(650);

        std::printf("[3/4] Testing Adaptive Trigger (R2 Slingshot Elastic Bow for 1.5s)...\n");
        eng.OnModeChanged(s2ds::GameMode::Slingshot, "HWTest");
        Sleep(1500);

        std::printf("[4/4] Resetting triggers & lightbar cleanly...\n");
        eng.OnModeChanged(s2ds::GameMode::Title, "HWTestDone");
        Sleep(200);
    }

    eng.Stop();
    std::printf("Done!\n");
    return 0;
}
