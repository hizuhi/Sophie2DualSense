#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <windows.h>
#include "engine.h"
#include "ipc_server.h"
#include "game_hooks.h"

namespace {

struct XINPUT_VIBRATION_RAW {
    WORD wLeftMotorSpeed;
    WORD wRightMotorSpeed;
};

using FnXInputGetState = DWORD(WINAPI*)(DWORD, void*);
using FnXInputSetState = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION_RAW*);
using FnXInputGetCapabilities = DWORD(WINAPI*)(DWORD, DWORD, void*);
using FnXInputEnable = void(WINAPI*)(BOOL);
using FnXInputGetDSoundAudioDeviceGuids = DWORD(WINAPI*)(DWORD, GUID*, GUID*);
using FnXInputGetBatteryInformation = DWORD(WINAPI*)(DWORD, BYTE, void*);
using FnXInputGetKeystroke = DWORD(WINAPI*)(DWORD, DWORD, void*);
using FnXInputGetStateEx = DWORD(WINAPI*)(DWORD, void*);
using FnXInputWaitForGuideButton = DWORD(WINAPI*)(DWORD, DWORD, void*);
using FnXInputCancelGuideButtonWait = DWORD(WINAPI*)(DWORD);
using FnXInputPowerOffController = DWORD(WINAPI*)(DWORD);

HMODULE g_realXInput = nullptr;
FnXInputGetState pGetState = nullptr;
FnXInputSetState pSetState = nullptr;
FnXInputGetCapabilities pGetCaps = nullptr;
FnXInputEnable pEnable = nullptr;
FnXInputGetDSoundAudioDeviceGuids pGetDSound = nullptr;
FnXInputGetBatteryInformation pGetBattery = nullptr;
FnXInputGetKeystroke pGetKeystroke = nullptr;
FnXInputGetStateEx pGetStateEx = nullptr;
FnXInputWaitForGuideButton pWaitGuide = nullptr;
FnXInputCancelGuideButtonWait pCancelGuide = nullptr;
FnXInputPowerOffController pPowerOff = nullptr;

std::once_flag g_loadOnce;
HMODULE g_selfMod = nullptr;

std::unique_ptr<s2ds::HapticsEngine> g_engine;
std::atomic<s2ds::HapticsEngine*> g_enginePub{nullptr};
std::unique_ptr<s2ds::IpcServer> g_ipc;
HANDLE g_initThreadHandle = nullptr;
std::atomic<bool> g_shuttingDown{false};
std::atomic<bool> g_started{false};

void EnsureRealXInputLoaded() {
    std::call_once(g_loadOnce, []() {
        wchar_t sysDir[MAX_PATH]{};
        GetSystemDirectoryW(sysDir, MAX_PATH);
        std::wstring realPath = std::wstring(sysDir) + L"\\XINPUT1_3.dll";
        g_realXInput = LoadLibraryW(realPath.c_str());
        if (!g_realXInput) return;

        auto gp = [](int ord) -> void* {
            return reinterpret_cast<void*>(GetProcAddress(g_realXInput, MAKEINTRESOURCEA(ord)));
        };
        pGetState     = reinterpret_cast<FnXInputGetState>(gp(2));
        pSetState     = reinterpret_cast<FnXInputSetState>(gp(3));
        pGetCaps      = reinterpret_cast<FnXInputGetCapabilities>(gp(4));
        pEnable       = reinterpret_cast<FnXInputEnable>(gp(5));
        pGetDSound    = reinterpret_cast<FnXInputGetDSoundAudioDeviceGuids>(gp(6));
        pGetBattery   = reinterpret_cast<FnXInputGetBatteryInformation>(gp(7));
        pGetKeystroke = reinterpret_cast<FnXInputGetKeystroke>(gp(8));
        pGetStateEx   = reinterpret_cast<FnXInputGetStateEx>(gp(100));
        pWaitGuide    = reinterpret_cast<FnXInputWaitForGuideButton>(gp(101));
        pCancelGuide  = reinterpret_cast<FnXInputCancelGuideButtonWait>(gp(102));
        pPowerOff     = reinterpret_cast<FnXInputPowerOffController>(gp(103));
    });
}

std::wstring GetModDir() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(g_selfMod, path, MAX_PATH);
    std::wstring s(path);
    size_t pos = s.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? s.substr(0, pos) : L".";
}

std::wstring ResolveConfigPath() {
    std::wstring root = GetModDir();
    std::wstring rootCfg = root + L"\\Sophie2DualSense.json";
    if (GetFileAttributesW(rootCfg.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return rootCfg;
    }
    std::wstring subDir = root + L"\\Sophie2DualSense";
    DWORD attr = GetFileAttributesW(subDir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        return subDir + L"\\Sophie2DualSense.json";
    }
    // Pure standalone single-DLL mode (no Studio folder): keep config right next to XINPUT1_3.dll
    return rootCfg;
}

DWORD WINAPI InitThreadProc(LPVOID) {
    // Allow Windows loader lock and SteamStub startup to complete cleanly before COM/HID/threads
    Sleep(350);
    if (g_shuttingDown.load()) return 0;

    // Only activate full hooks when hosted inside Atelier_Sophie_2.exe
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring exeName(exePath);
    for (auto& c : exeName) c = towlower(c);
    if (exeName.find(L"atelier_sophie_2") == std::wstring::npos) {
        return 0;
    }

    std::wstring cfgPath = ResolveConfigPath();
    g_engine = std::make_unique<s2ds::HapticsEngine>();
    g_engine->Start(cfgPath);
    g_enginePub.store(g_engine.get(), std::memory_order_release);

    g_ipc = std::make_unique<s2ds::IpcServer>(*g_engine);
    g_ipc->Start();

    // Wait safely for SteamStub to finish unpacking .text, then install verified engine hooks!
    s2ds::InstallGameHooks(*g_engine, g_shuttingDown);
    return 0;
}

void KickoffInitOnce() {
    if (!g_started.exchange(true)) {
        g_initThreadHandle = CreateThread(nullptr, 0, InitThreadProc, nullptr, 0, nullptr);
    }
}

} // namespace

extern "C" {

DWORD WINAPI XInputGetState(DWORD dwUserIndex, void* pState) {
    EnsureRealXInputLoaded();
    KickoffInitOnce();
    return pGetState ? pGetState(dwUserIndex, pState) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputSetState(DWORD dwUserIndex, XINPUT_VIBRATION_RAW* pVibration) {
    EnsureRealXInputLoaded();
    s2ds::HapticsEngine* eng = g_enginePub.load(std::memory_order_acquire);
    if (pVibration && eng) {
        eng->OnXInputRumble(pVibration->wLeftMotorSpeed, pVibration->wRightMotorSpeed);
        if (eng->ShouldSuppressNativeRumble()) {
            XINPUT_VIBRATION_RAW zero{0, 0};
            return pSetState ? pSetState(dwUserIndex, &zero) : ERROR_SUCCESS;
        }
    }
    return pSetState ? pSetState(dwUserIndex, pVibration) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetCapabilities(DWORD dwUserIndex, DWORD dwFlags, void* pCapabilities) {
    EnsureRealXInputLoaded();
    return pGetCaps ? pGetCaps(dwUserIndex, dwFlags, pCapabilities) : ERROR_DEVICE_NOT_CONNECTED;
}

void WINAPI XInputEnable(BOOL enable) {
    EnsureRealXInputLoaded();
    if (pEnable) pEnable(enable);
}

DWORD WINAPI XInputGetDSoundAudioDeviceGuids(DWORD dwUserIndex, GUID* pDSoundRenderGuid, GUID* pDSoundCaptureGuid) {
    EnsureRealXInputLoaded();
    return pGetDSound ? pGetDSound(dwUserIndex, pDSoundRenderGuid, pDSoundCaptureGuid) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetBatteryInformation(DWORD dwUserIndex, BYTE devType, void* pBatteryInformation) {
    EnsureRealXInputLoaded();
    return pGetBattery ? pGetBattery(dwUserIndex, devType, pBatteryInformation) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetKeystroke(DWORD dwUserIndex, DWORD dwReserved, void* pKeystroke) {
    EnsureRealXInputLoaded();
    return pGetKeystroke ? pGetKeystroke(dwUserIndex, dwReserved, pKeystroke) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputGetStateEx(DWORD dwUserIndex, void* pState) {
    EnsureRealXInputLoaded();
    return pGetStateEx ? pGetStateEx(dwUserIndex, pState) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputWaitForGuideButton(DWORD dwUserIndex, DWORD dwFlag, void* pVoid) {
    EnsureRealXInputLoaded();
    return pWaitGuide ? pWaitGuide(dwUserIndex, dwFlag, pVoid) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputCancelGuideButtonWait(DWORD dwUserIndex) {
    EnsureRealXInputLoaded();
    return pCancelGuide ? pCancelGuide(dwUserIndex) : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI XInputPowerOffController(DWORD dwUserIndex) {
    EnsureRealXInputLoaded();
    return pPowerOff ? pPowerOff(dwUserIndex) : ERROR_DEVICE_NOT_CONNECTED;
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_selfMod = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        KickoffInitOnce();
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        g_shuttingDown.store(true);
        if (!lpvReserved) {
            if (g_initThreadHandle) {
                WaitForSingleObject(g_initThreadHandle, 1500);
                CloseHandle(g_initThreadHandle);
                g_initThreadHandle = nullptr;
            }
            g_enginePub.store(nullptr, std::memory_order_release);
            s2ds::UninstallGameHooks();
            if (g_ipc) { g_ipc->Stop(); g_ipc.reset(); }
            if (g_engine) { g_engine->Stop(); g_engine.reset(); }
            if (g_realXInput) { FreeLibrary(g_realXInput); g_realXInput = nullptr; }
        }
    }
    return TRUE;
}
