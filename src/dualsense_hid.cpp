#include "dualsense_hid.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <vector>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>

namespace s2ds {

namespace {

// Minimal self-contained NT / CfgMgr32 definitions (zero WDK dependency, dynamic resolution!)
struct NtUnicodeString {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
};

struct NtObjectAttributes {
    ULONG Length;
    HANDLE RootDirectory;
    NtUnicodeString* ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
};

struct NtIoStatusBlock {
    union {
        LONG Status;
        PVOID Pointer;
    };
    ULONG_PTR Information;
};

using FnCmGetDevIfListSizeW = DWORD(WINAPI*)(ULONG* pulLen, const GUID* InterfaceClassGuid, LPCWSTR pszDeviceID, ULONG ulFlags);
using FnCmGetDevIfListW     = DWORD(WINAPI*)(const GUID* InterfaceClassGuid, LPCWSTR pszDeviceID, LPWSTR Buffer, ULONG BufferLen, ULONG ulFlags);
using FnNtCreateFile        = LONG(NTAPI*)(PHANDLE FileHandle, ACCESS_MASK DesiredAccess, NtObjectAttributes* ObjectAttributes,
                                           NtIoStatusBlock* IoStatusBlock, PLARGE_INTEGER AllocationSize, ULONG FileAttributes,
                                           ULONG ShareAccess, ULONG CreateDisposition, ULONG CreateOptions, PVOID EaBuffer, ULONG EaLength);
using FnNtWriteFile         = LONG(NTAPI*)(HANDLE FileHandle, HANDLE Event, PVOID ApcRoutine, PVOID ApcContext,
                                           NtIoStatusBlock* IoStatusBlock, PVOID Buffer, ULONG Length, PLARGE_INTEGER ByteOffset, PULONG Key);
using FnNtDeviceIoControl   = LONG(NTAPI*)(HANDLE FileHandle, HANDLE Event, PVOID ApcRoutine, PVOID ApcContext,
                                           NtIoStatusBlock* IoStatusBlock, ULONG IoControlCode, PVOID InputBuffer, ULONG InputBufferLength,
                                           PVOID OutputBuffer, ULONG OutputBufferLength);
using FnNtClose             = LONG(NTAPI*)(HANDLE Handle);

constexpr GUID kHidInterfaceGuid = {0x4D1E55B2, 0xF16F, 0x11CF, {0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};
constexpr ULONG kIoctlHidGetFeature = 0x000B0192u; // CTL_CODE(FILE_DEVICE_KEYBOARD, 100, METHOD_OUT_DIRECT, FILE_ANY_ACCESS)

struct NtHidApi {
    FnCmGetDevIfListSizeW cmListSize = nullptr;
    FnCmGetDevIfListW cmList = nullptr;
    FnNtCreateFile ntCreateFile = nullptr;
    FnNtWriteFile ntWriteFile = nullptr;
    FnNtDeviceIoControl ntDevIoctl = nullptr;
    FnNtClose ntClose = nullptr;
    std::once_flag once;

    void EnsureResolved() {
        std::call_once(once, [this]() {
            auto gp = [](HMODULE m, const char* name) -> void* {
                return reinterpret_cast<void*>(GetProcAddress(m, name));
            };
            if (HMODULE hCm = LoadLibraryW(L"cfgmgr32.dll")) {
                cmListSize = reinterpret_cast<FnCmGetDevIfListSizeW>(gp(hCm, "CM_Get_Device_Interface_List_SizeW"));
                cmList     = reinterpret_cast<FnCmGetDevIfListW>(gp(hCm, "CM_Get_Device_Interface_ListW"));
            }
            if (HMODULE hNt = GetModuleHandleW(L"ntdll.dll")) {
                ntCreateFile = reinterpret_cast<FnNtCreateFile>(gp(hNt, "NtCreateFile"));
                ntWriteFile  = reinterpret_cast<FnNtWriteFile>(gp(hNt, "NtWriteFile"));
                ntDevIoctl   = reinterpret_cast<FnNtDeviceIoControl>(gp(hNt, "NtDeviceIoControlFile"));
                ntClose      = reinterpret_cast<FnNtClose>(gp(hNt, "NtClose"));
            }
        });
    }
};

NtHidApi g_ntApi;

std::wstring toLowerW(const std::wstring& s) {
    std::wstring out = s;
    for (auto& c : out) c = static_cast<wchar_t>(std::towlower(c));
    return out;
}

} // namespace

static constexpr uint16_t SONY_VID = 0x054C;
static constexpr uint16_t DS5_PID = 0x0CE6;
static constexpr uint16_t DS5_EDGE_PID = 0x0DF2;

static uint32_t g_crcTable[256];
static bool g_crcReady = false;

static void initCrc32Table() {
    if (g_crcReady) return;
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        g_crcTable[i] = c;
    }
    g_crcReady = true;
}

uint32_t DualSenseHid::ComputeBtCrc32(const uint8_t* data, size_t len) {
    initCrc32Table();
    uint32_t crc = 0xFFFFFFFFu;
    // DualSense Bluetooth Output Report seed byte 0xA2
    crc = g_crcTable[(crc ^ 0xA2u) & 0xFFu] ^ (crc >> 8);
    for (size_t i = 0; i < len; ++i) {
        crc = g_crcTable[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

DualSenseHid::DualSenseHid() = default;

DualSenseHid::~DualSenseHid() {
    Stop();
}

void DualSenseHid::Start() {
    if (running_.exchange(true)) return;
    worker_ = std::thread(&DualSenseHid::WorkerLoop, this);
}

void DualSenseHid::Stop() {
    if (!running_.exchange(false)) return;
    if (worker_.joinable()) worker_.join();
    // Reset triggers & motors cleanly before closing
    if (hDev_ != INVALID_HANDLE_VALUE) {
        {
            std::lock_guard<std::mutex> lk(stateMtx_);
            targetLeft_ = TriggerProfile{};
            targetRight_ = TriggerProfile{};
            hidMotorL_ = 0.0f;
            hidMotorR_ = 0.0f;
        }
        SendReport(true);
        CloseDevice();
    }
}

void DualSenseHid::SetUsbHdAudioActive(bool active) {
    usbHdAudioActive_.store(active);
}

void DualSenseHid::SetTriggerScale(float scale) {
    std::lock_guard<std::mutex> lk(stateMtx_);
    triggerScale_ = std::clamp(scale, 0.0f, 1.0f);
}

void DualSenseHid::SetTriggers(const TriggerProfile& left, const TriggerProfile& right) {
    std::lock_guard<std::mutex> lk(stateMtx_);
    targetLeft_ = left;
    targetRight_ = right;
}

void DualSenseHid::SetTargetLightbar(uint8_t r, uint8_t g, uint8_t b, float brightness) {
    std::lock_guard<std::mutex> lk(stateMtx_);
    dstR_ = float(r);
    dstG_ = float(g);
    dstB_ = float(b);
    lightBright_ = std::clamp(brightness, 0.0f, 1.0f);
}

void DualSenseHid::FlashLightbar(uint8_t r, uint8_t g, uint8_t b, float durationSec) {
    std::lock_guard<std::mutex> lk(stateMtx_);
    flashR_ = float(r);
    flashG_ = float(g);
    flashB_ = float(b);
    flashTotal_ = std::max(0.05f, durationSec);
    flashRemain_ = flashTotal_;
}

void DualSenseHid::SetSpeakerRouting(bool enabled, float volume) {
    std::lock_guard<std::mutex> lk(stateMtx_);
    speakerEnabled_ = enabled;
    speakerVolume_ = std::clamp(volume, 0.0f, 1.0f);
}

void DualSenseHid::SetHidRumble(float leftLow, float rightHigh) {
    std::lock_guard<std::mutex> lk(stateMtx_);
    hidMotorL_ = std::clamp(leftLow, 0.0f, 1.0f);
    hidMotorR_ = std::clamp(rightHigh, 0.0f, 1.0f);
}

DualSenseStatus DualSenseHid::GetStatus() const {
    DualSenseStatus st;
    st.conn = connType_.load();
    st.isEdge = isEdge_.load();
    st.usbHdAudioActive = usbHdAudioActive_.load();
    std::lock_guard<std::mutex> lk(stateMtx_);
    st.lightR = lastLightR_;
    st.lightG = lastLightG_;
    st.lightB = lastLightB_;
    st.desiredLightR = desiredR_;
    st.desiredLightG = desiredG_;
    st.desiredLightB = desiredB_;
    st.leftTrigger = targetLeft_;
    st.rightTrigger = targetRight_;
    st.hidMotorLeft = lastMotorL_;
    st.hidMotorRight = lastMotorR_;
    return st;
}

void DualSenseHid::CloseDevice() {
    if (hDev_ != INVALID_HANDLE_VALUE) {
        if (useNtIo_ && g_ntApi.ntClose) {
            g_ntApi.ntClose(hDev_);
        } else {
            CloseHandle(hDev_);
        }
        hDev_ = INVALID_HANDLE_VALUE;
    }
    useNtIo_ = false;
    outputReportLen_ = 0;
    connType_.store(ConnectionType::Disconnected);
    isEdge_.store(false);
}

bool DualSenseHid::WriteReport(const uint8_t* data, DWORD len) {
    if (hDev_ == INVALID_HANDLE_VALUE || !data || len == 0) return false;
    if (useNtIo_ && g_ntApi.ntWriteFile) {
        NtIoStatusBlock iosb{};
        LONG st = g_ntApi.ntWriteFile(
            hDev_, nullptr, nullptr, nullptr, &iosb,
            const_cast<uint8_t*>(data), len, nullptr, nullptr);
        return st >= 0;
    }
    DWORD written = 0;
    return WriteFile(hDev_, data, len, &written, nullptr) != FALSE;
}

bool DualSenseHid::TryConnect() {
    // 1. Direct CfgMgr32 + NT I/O path first: immune to Steam Input SetupDi/CreateFileW hooks inside game processes!
    if (!preferWin32Connect_) {
        if (TryConnectNt()) return true;
        return TryConnectWin32();
    }
    if (TryConnectWin32()) return true;
    return TryConnectNt();
}

bool DualSenseHid::TryConnectWin32() {
    GUID hidGuid{};
    HidD_GetHidGuid(&hidGuid);

    HDEVINFO devInfo = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devInfo == INVALID_HANDLE_VALUE) return false;

    SP_DEVICE_INTERFACE_DATA ifData{};
    ifData.cbSize = sizeof(ifData);

    bool found = false;
    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(devInfo, nullptr, &hidGuid, idx, &ifData); ++idx) {
        DWORD reqSize = 0;
        SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, nullptr, 0, &reqSize, nullptr);
        if (reqSize == 0) continue;

        std::string detailBuf(reqSize, '\0');
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detailBuf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        if (!SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, detail, reqSize, nullptr, nullptr))
            continue;

        HANDLE h = CreateFileW(
            detail->DevicePath,
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr
        );
        if (h == INVALID_HANDLE_VALUE) continue;

        HIDD_ATTRIBUTES attrs{};
        attrs.Size = sizeof(attrs);
        if (HidD_GetAttributes(h, &attrs) &&
            attrs.VendorID == SONY_VID &&
            (attrs.ProductID == DS5_PID || attrs.ProductID == DS5_EDGE_PID)) {

            PHIDP_PREPARSED_DATA preparsed = nullptr;
            if (HidD_GetPreparsedData(h, &preparsed)) {
                HIDP_CAPS caps{};
                if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS && caps.OutputReportByteLength >= 48) {
                    hDev_ = h;
                    useNtIo_ = false;
                    outputReportLen_ = caps.OutputReportByteLength;
                    isEdge_.store(attrs.ProductID == DS5_EDGE_PID);
                    if (outputReportLen_ >= 78) {
                        connType_.store(ConnectionType::Bluetooth);
                        // Reading Feature Report 0x05 switches DualSense BT into Enhanced Mode (0x31)
                        uint8_t feat[41]{};
                        feat[0] = 0x05;
                        HidD_GetFeature(hDev_, feat, sizeof(feat));
                    } else {
                        connType_.store(ConnectionType::USB);
                    }
                    needInitPacket_ = true;
                    found = true;
                }
                HidD_FreePreparsedData(preparsed);
            }
        }
        if (found) break;
        CloseHandle(h);
    }

    SetupDiDestroyDeviceInfoList(devInfo);
    return found;
}

bool DualSenseHid::TryConnectNt() {
    g_ntApi.EnsureResolved();
    if (!g_ntApi.cmListSize || !g_ntApi.cmList || !g_ntApi.ntCreateFile || !g_ntApi.ntWriteFile || !g_ntApi.ntClose) {
        return false;
    }

    ULONG charCount = 0;
    if (g_ntApi.cmListSize(&charCount, &kHidInterfaceGuid, nullptr, 0) != 0 || charCount < 4) {
        return false;
    }

    std::vector<wchar_t> multiSz(charCount + 2, L'\0');
    if (g_ntApi.cmList(&kHidInterfaceGuid, nullptr, multiSz.data(), charCount, 0) != 0) {
        return false;
    }

    const wchar_t* cur = multiSz.data();
    while (*cur != L'\0') {
        std::wstring path(cur);
        cur += path.size() + 1;

        std::wstring lp = toLowerW(path);
        bool isUsbDs5  = (lp.find(L"vid_054c&pid_0ce6") != std::wstring::npos);
        bool isUsbEdge = (lp.find(L"vid_054c&pid_0df2") != std::wstring::npos);
        bool isBtHint  = (lp.find(L"00001124") != std::wstring::npos) || (lp.find(L"bth") != std::wstring::npos);
        bool isBtDs5   = isBtHint && (lp.find(L"054c") != std::wstring::npos) && (lp.find(L"0ce6") != std::wstring::npos);
        bool isBtEdge  = isBtHint && (lp.find(L"054c") != std::wstring::npos) && (lp.find(L"0df2") != std::wstring::npos);

        if (!isUsbDs5 && !isUsbEdge && !isBtDs5 && !isBtEdge) {
            continue;
        }

        bool isBt = isBtDs5 || isBtEdge;
        bool isEdgeDev = isUsbEdge || isBtEdge;

        std::wstring ntPath = (path.rfind(L"\\\\?\\", 0) == 0) ? (L"\\??\\" + path.substr(4)) : path;
        NtUnicodeString us{};
        us.Buffer = const_cast<PWSTR>(ntPath.c_str());
        us.Length = static_cast<USHORT>(ntPath.size() * sizeof(wchar_t));
        us.MaximumLength = static_cast<USHORT>((ntPath.size() + 1) * sizeof(wchar_t));

        NtObjectAttributes oa{};
        oa.Length = sizeof(NtObjectAttributes);
        oa.ObjectName = &us;
        oa.Attributes = 0x40; // OBJ_CASE_INSENSITIVE

        NtIoStatusBlock iosb{};
        HANDLE h = nullptr;
        LONG st = g_ntApi.ntCreateFile(
            &h,
            GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE,
            &oa,
            &iosb,
            nullptr,
            0,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            1,          // FILE_OPEN
            0x00000020, // FILE_SYNCHRONOUS_IO_NONALERT
            nullptr,
            0);
        if (st < 0 || !h || h == INVALID_HANDLE_VALUE) {
            continue;
        }

        uint16_t reportLen = isBt ? 78 : 48;
        bool skipInterface = false;
        PHIDP_PREPARSED_DATA preparsed = nullptr;
        if (HidD_GetPreparsedData(h, &preparsed)) {
            HIDP_CAPS caps{};
            if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
                if (caps.OutputReportByteLength < 48) {
                    skipInterface = true;
                } else {
                    reportLen = caps.OutputReportByteLength;
                }
            }
            HidD_FreePreparsedData(preparsed);
        }

        if (skipInterface) {
            g_ntApi.ntClose(h);
            continue;
        }

        hDev_ = h;
        useNtIo_ = true;
        outputReportLen_ = reportLen;
        isEdge_.store(isEdgeDev);

        if (isBt || outputReportLen_ >= 78) {
            connType_.store(ConnectionType::Bluetooth);
            uint8_t feat[41]{};
            feat[0] = 0x05;
            if (!HidD_GetFeature(hDev_, feat, sizeof(feat)) && g_ntApi.ntDevIoctl) {
                NtIoStatusBlock ioFeat{};
                g_ntApi.ntDevIoctl(hDev_, nullptr, nullptr, nullptr, &ioFeat,
                                   kIoctlHidGetFeature, nullptr, 0, feat, sizeof(feat));
            }
        } else {
            connType_.store(ConnectionType::USB);
        }

        needInitPacket_ = true;
        return true;
    }

    return false;
}

void DualSenseHid::EncodeTrigger(const TriggerProfile& prof, float scale, uint8_t out[11]) {
    std::memset(out, 0, 11);
    if (prof.mode == TriggerMode::Off || scale <= 0.01f) {
        out[0] = 0x05; // Off
        return;
    }

    auto scaleByte = [&](uint8_t v) -> uint8_t {
        int s = int(std::round(float(v) * scale));
        return uint8_t(std::clamp(s, 0, 255));
    };
    auto scaleZoneStrength = [&](uint8_t v) -> uint8_t {
        int s = int(std::round(float(v) * scale));
        return uint8_t(std::clamp(s, (v > 0) ? 1 : 0, 7));
    };

    switch (prof.mode) {
        case TriggerMode::Continuous:
            out[0] = 0x01;
            out[1] = prof.p0;             // startPos (0..255)
            out[2] = scaleByte(prof.p1);  // force (0..255)
            break;

        case TriggerMode::SectionClick:
            out[0] = 0x02;
            out[1] = prof.p0;             // startPos
            out[2] = std::max<uint8_t>(prof.p1, uint8_t(std::min<int>(255, int(prof.p0) + 12)));
            out[3] = scaleByte(prof.p2);  // force
            break;

        case TriggerMode::BowElastic: {
            // DualSense Mode 0x22 (Bow) — genuine elastic tension + snapback!
            uint8_t sz = std::clamp<uint8_t>(prof.p0, 1, 7);
            uint8_t ez = std::clamp<uint8_t>(prof.p1, uint8_t(sz + 1), 8);
            uint16_t mask = uint16_t((1u << sz) | (1u << ez));
            uint8_t f = scaleZoneStrength(prof.p2 ? prof.p2 : 5);
            uint8_t snap = scaleZoneStrength(prof.p3 ? prof.p3 : 4);
            out[0] = 0x22;
            out[1] = uint8_t(mask & 0xFF);
            out[2] = uint8_t((mask >> 8) & 0xFF);
            out[3] = uint8_t((f & 0x07) | ((snap & 0x07) << 3));
            break;
        }

        case TriggerMode::FeedbackRamp: {
            // DualSense Mode 0x21 (10-zone progressive feedback curve)
            uint8_t sz = std::clamp<uint8_t>(prof.p0, 0, 8);
            uint8_t maxStr = scaleZoneStrength(prof.p1 ? prof.p1 : 6);
            uint16_t mask = 0;
            uint32_t packed = 0;
            int span = std::max(1, 9 - int(sz));
            for (int z = sz; z < 10; ++z) {
                mask |= uint16_t(1u << z);
                float t = float(z - sz) / float(span);
                uint32_t st = uint32_t(std::clamp(int(std::round(1.0f + t * float(maxStr - 1))), 1, 7));
                packed |= (st << (3 * z));
            }
            out[0] = 0x21;
            out[1] = uint8_t(mask & 0xFF);
            out[2] = uint8_t((mask >> 8) & 0xFF);
            out[3] = uint8_t(packed & 0xFF);
            out[4] = uint8_t((packed >> 8) & 0xFF);
            out[5] = uint8_t((packed >> 16) & 0xFF);
            out[6] = uint8_t((packed >> 24) & 0xFF);
            break;
        }

        case TriggerMode::Vibration: {
            // DualSense Mode 0x26 (10-zone vibration — reliable across all firmwares!)
            uint8_t sz = std::clamp<uint8_t>(prof.p0, 0, 8);
            uint8_t amp = scaleZoneStrength(prof.p1 ? prof.p1 : 5);
            uint8_t freq = std::clamp<uint8_t>(prof.p2 ? prof.p2 : 24, 2, 120);
            uint16_t mask = 0;
            uint32_t packed = 0;
            for (int z = sz; z < 10; ++z) {
                mask |= uint16_t(1u << z);
                packed |= (uint32_t(amp & 0x07) << (3 * z));
            }
            out[0] = 0x26;
            out[1] = uint8_t(mask & 0xFF);
            out[2] = uint8_t((mask >> 8) & 0xFF);
            out[3] = uint8_t(packed & 0xFF);
            out[4] = uint8_t((packed >> 8) & 0xFF);
            out[5] = uint8_t((packed >> 16) & 0xFF);
            out[6] = uint8_t((packed >> 24) & 0xFF);
            out[9] = freq;
            break;
        }

        default:
            out[0] = 0x05;
            break;
    }
}

void DualSenseHid::AdvanceLightbar(float dt, uint8_t& outR, uint8_t& outG, uint8_t& outB) {
    constexpr float alpha = 0.20f;
    curR_ += (dstR_ - curR_) * alpha;
    curG_ += (dstG_ - curG_) * alpha;
    curB_ += (dstB_ - curB_) * alpha;

    float r = curR_, g = curG_, b = curB_;
    if (flashRemain_ > 0.0f) {
        float ft = std::clamp(flashRemain_ / flashTotal_, 0.0f, 1.0f);
        r = r * (1.0f - ft) + flashR_ * ft;
        g = g * (1.0f - ft) + flashG_ * ft;
        b = b * (1.0f - ft) + flashB_ * ft;
        flashRemain_ = std::max(0.0f, flashRemain_ - dt);
    }

    outR = uint8_t(std::clamp(int(std::round(r * lightBright_)), 0, 255));
    outG = uint8_t(std::clamp(int(std::round(g * lightBright_)), 0, 255));
    outB = uint8_t(std::clamp(int(std::round(b * lightBright_)), 0, 255));
    desiredR_ = outR;
    desiredG_ = outG;
    desiredB_ = outB;
}

bool DualSenseHid::SendReport(bool forceAll) {
    if (hDev_ == INVALID_HANDLE_VALUE) return false;
    ConnectionType ct = connType_.load();
    if (ct == ConnectionType::Disconnected) return false;

    bool useLegacyRumble = (ct == ConnectionType::Bluetooth) || (!usbHdAudioActive_.load());

    TriggerProfile leftP, rightP;
    float trigScale = 0.8f;
    uint8_t outR = 0, outG = 0, outB = 0;
    uint8_t mL = 0, mR = 0;
    bool spkEn = false;
    uint8_t spkVolByte = 0;
    bool trigChanged = false;
    bool lightChanged = false;
    bool motorChanged = false;
    bool speakerChanged = false;

    {
        std::lock_guard<std::mutex> lk(stateMtx_);
        leftP = targetLeft_;
        rightP = targetRight_;
        trigScale = triggerScale_;

        AdvanceLightbar(1.0f / 60.0f, outR, outG, outB);

        mL = useLegacyRumble ? uint8_t(std::clamp(int(std::round(hidMotorL_ * 255.0f)), 0, 255)) : 0;
        mR = useLegacyRumble ? uint8_t(std::clamp(int(std::round(hidMotorR_ * 255.0f)), 0, 255)) : 0;

        spkEn = (ct == ConnectionType::USB) && speakerEnabled_ && (speakerVolume_ > 0.01f);
        spkVolByte = spkEn ? uint8_t(std::clamp(int(std::round(speakerVolume_ * 100.0f)), 1, 100)) : 0;

        bool scaleChanged = std::abs(trigScale - lastSentTrigScale_) > 0.005f;
        bool hasActiveTrig = (leftP.mode != TriggerMode::Off || rightP.mode != TriggerMode::Off) && trigScale > 0.01f;
        bool periodicRefresh = (++keepAliveTicks_ >= 15); // ~240ms keepalive against Steam Input HID resets
        if (periodicRefresh) keepAliveTicks_ = 0;

        trigChanged = (leftP != lastSentLeft_) || (rightP != lastSentRight_) || scaleChanged ||
                      (periodicRefresh && hasActiveTrig) || forceAll || needInitPacket_;
        lightChanged = (outR != lastLightR_) || (outG != lastLightG_) || (outB != lastLightB_) ||
                       (periodicRefresh && (outR > 0 || outG > 0 || outB > 0)) || forceAll || needInitPacket_;
        speakerChanged = (ct == ConnectionType::USB) &&
                         ((spkEn != lastSentSpeakerEn_) || (spkVolByte != lastSentSpeakerVol_) ||
                          (periodicRefresh && spkEn) || forceAll || needInitPacket_);
        motorChanged = useLegacyRumble && ((mL != lastMotorL_) || (mR != lastMotorR_) || mL > 0 || mR > 0 || forceAll);

        // If we previously sent legacy rumble and now switched to USB HD audio, send one zero-rumble clear!
        if (!useLegacyRumble && prevLegacyRumbleSent_) {
            motorChanged = true;
            mL = 0;
            mR = 0;
        }
    }

    if (!trigChanged && !lightChanged && !motorChanged && !speakerChanged) {
        return true;
    }

    // On first connect, send a dedicated lightbar-pulse-clear packet BEFORE the first RGB packet
    // (sending LIGHT_OUT 0x02 in the same packet as RGB can cause some DualSense firmwares to fade out RGB!)
    if (needInitPacket_) {
        uint8_t initBuf[78]{};
        uint8_t* ip = nullptr;
        DWORD initLen = 0;
        if (ct == ConnectionType::USB) {
            initBuf[0] = 0x02;
            ip = &initBuf[1];
            initLen = (outputReportLen_ >= 48 && outputReportLen_ <= 64) ? outputReportLen_ : 48;
        } else {
            initBuf[0] = 0x31;
            initBuf[1] = uint8_t((btSeq_++ << 4) | 0x02);
            ip = &initBuf[2];
            initLen = 78;
        }
        ip[1] = 0x02 | 0x10; // POWER_SAVE (unmute) | PLAYER_INDICATOR
        ip[9] = 0x00;        // Do NOT mute haptics or speaker
        ip[38] = 0x01;       // LIGHTBAR_SETUP_CONTROL_ENABLE
        ip[41] = 0x02;       // LIGHTBAR_SETUP_LIGHT_OUT (disable boot blue fade)
        ip[43] = 0x04;       // Single center Player LED
        if (ct == ConnectionType::Bluetooth) {
            uint32_t crc = ComputeBtCrc32(initBuf, 74);
            initBuf[74] = uint8_t(crc & 0xFF);
            initBuf[75] = uint8_t((crc >> 8) & 0xFF);
            initBuf[76] = uint8_t((crc >> 16) & 0xFF);
            initBuf[77] = uint8_t((crc >> 24) & 0xFF);
        }
        WriteReport(initBuf, initLen);
        Sleep(10);
    }

    uint8_t buf[78]{};
    uint8_t* p = nullptr;
    DWORD writeLen = 0;

    if (ct == ConnectionType::USB) {
        buf[0] = 0x02;
        p = &buf[1];
        writeLen = (outputReportLen_ >= 48 && outputReportLen_ <= 64) ? outputReportLen_ : 48;
    } else {
        buf[0] = 0x31;
        buf[1] = uint8_t((btSeq_++ << 4) | 0x02);
        p = &buf[2];
        writeLen = 78;
    }

    uint8_t flag0 = 0;
    uint8_t flag1 = 0;
    uint8_t flag2 = 0;

    if (useLegacyRumble) {
        flag0 |= 0x03; // COMPATIBLE_VIBRATION | HAPTICS_SELECT
        flag2 |= 0x02; // COMPATIBLE_VIBRATION2 (DualSense smooth VCA emulation)
        p[2] = mR;
        p[3] = mL;
        prevLegacyRumbleSent_ = true;
    } else if (prevLegacyRumbleSent_) {
        flag0 |= 0x03;
        p[2] = 0;
        p[3] = 0;
        prevLegacyRumbleSent_ = false;
    }

    if (speakerChanged) {
        // Route USB Ch 0/1 to DualSense onboard mono speaker (OUTPUT_PATH_SEL = 0x30) & set speaker volume (0..100)
        flag0 |= 0x20 | 0x80; // SPEAKER_VOLUME_ENABLE | AUDIO_CONTROL_ENABLE
        flag1 |= 0x02;        // POWER_SAVE_CONTROL (ensure speaker & haptics unmuted)
        p[5] = spkVolByte;    // speaker_volume (0x00..0x64)
        p[7] = spkEn ? 0x30 : 0x00; // audio_control: 0x30 = onboard speaker, 0x00 = default headphones
        p[9] = 0x00;          // unmute speaker & haptics
        if (spkEn) {
            flag1 |= 0x80;    // AUDIO_CONTROL2_ENABLE
            p[37] = 0x02;     // gentle +6dB onboard speaker preamp gain
        }
    }

    if (trigChanged) {
        flag0 |= 0x04 | 0x08; // RIGHT_TRIGGER | LEFT_TRIGGER
        EncodeTrigger(rightP, trigScale, &p[10]);
        EncodeTrigger(leftP, trigScale, &p[21]);
    }

    if (lightChanged) {
        flag1 |= 0x04;        // LIGHTBAR_CONTROL_ENABLE (strict hid-playstation.c bitmask)
        p[42] = 0x00;         // Full LED brightness (0x00=High)
        p[44] = outR;
        p[45] = outG;
        p[46] = outB;
    }

    p[0] = flag0;
    p[1] = flag1;
    p[38] = flag2;

    if (ct == ConnectionType::Bluetooth) {
        uint32_t crc = ComputeBtCrc32(buf, 74);
        buf[74] = uint8_t(crc & 0xFF);
        buf[75] = uint8_t((crc >> 8) & 0xFF);
        buf[76] = uint8_t((crc >> 16) & 0xFF);
        buf[77] = uint8_t((crc >> 24) & 0xFF);
    }

    if (!WriteReport(buf, writeLen)) {
        preferWin32Connect_ = useNtIo_;
        CloseDevice();
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(stateMtx_);
        if (trigChanged) {
            lastSentLeft_ = leftP;
            lastSentRight_ = rightP;
            lastSentTrigScale_ = trigScale;
        }
        if (lightChanged) {
            lastLightR_ = outR;
            lastLightG_ = outG;
            lastLightB_ = outB;
        }
        if (speakerChanged) {
            lastSentSpeakerEn_ = spkEn;
            lastSentSpeakerVol_ = spkVolByte;
        }
        lastMotorL_ = mL;
        lastMotorR_ = mR;
        needInitPacket_ = false;
    }
    return true;
}

void DualSenseHid::WorkerLoop() {
    auto lastProbe = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    while (running_.load()) {
        if (hDev_ == INVALID_HANDLE_VALUE) {
            // Keep lightbar interpolation & flashes advancing even when HID is cloaked (Steam Input relay mode!)
            {
                std::lock_guard<std::mutex> lk(stateMtx_);
                uint8_t r = 0, g = 0, b = 0;
                AdvanceLightbar(1.0f / 60.0f, r, g, b);
            }
            auto now = std::chrono::steady_clock::now();
            if (now - lastProbe >= std::chrono::milliseconds(1000)) {
                lastProbe = now;
                if (TryConnect()) {
                    SendReport(true);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }

        SendReport(false);
        std::this_thread::sleep_for(std::chrono::milliseconds(16)); // ~60Hz smooth HID & lightbar updates
    }
}

} // namespace s2ds
