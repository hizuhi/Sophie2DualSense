#include "ipc_server.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <windows.h>

namespace s2ds {

static const wchar_t* kPipeName = L"\\\\.\\pipe\\Sophie2DualSense";

static std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out;
}

static std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(size_t(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

static bool getJsonStr(const std::string& j, const char* key, std::string& out) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if (p == std::string::npos) return false;
    p = j.find(':', p + k.size());
    if (p == std::string::npos) return false;
    size_t q1 = j.find('"', p + 1);
    if (q1 == std::string::npos) return false;
    size_t q2 = j.find('"', q1 + 1);
    if (q2 == std::string::npos) return false;
    out = j.substr(q1 + 1, q2 - q1 - 1);
    return true;
}

static bool getJsonInt(const std::string& j, const char* key, int64_t& out) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if (p == std::string::npos) return false;
    p = j.find(':', p + k.size());
    if (p == std::string::npos) return false;
    ++p;
    while (p < j.size() && (j[p] == ' ' || j[p] == '\t')) ++p;
    char* end = nullptr;
    long long v = std::strtoll(j.c_str() + p, &end, 10);
    if (end == j.c_str() + p) return false;
    out = int64_t(v);
    return true;
}

static bool getJsonFloat(const std::string& j, const char* key, float& out) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if (p == std::string::npos) return false;
    p = j.find(':', p + k.size());
    if (p == std::string::npos) return false;
    ++p;
    while (p < j.size() && (j[p] == ' ' || j[p] == '\t')) ++p;
    char* end = nullptr;
    float v = std::strtof(j.c_str() + p, &end);
    if (end == j.c_str() + p) return false;
    out = v;
    return true;
}

static bool getJsonBool(const std::string& j, const char* key, bool& out) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if (p == std::string::npos) return false;
    p = j.find(':', p + k.size());
    if (p == std::string::npos) return false;
    ++p;
    while (p < j.size() && (j[p] == ' ' || j[p] == '\t')) ++p;
    if (j.compare(p, 4, "true") == 0) { out = true; return true; }
    if (j.compare(p, 5, "false") == 0) { out = false; return true; }
    return false;
}

IpcServer::IpcServer(HapticsEngine& engine) : engine_(engine) {}
IpcServer::~IpcServer() { Stop(); }

void IpcServer::Start() {
    if (running_.exchange(true)) return;
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread_ = std::thread(&IpcServer::ServerLoop, this);
}

void IpcServer::Stop() {
    if (!running_.exchange(false)) return;
    if (stopEvent_) SetEvent(static_cast<HANDLE>(stopEvent_));
    if (thread_.joinable()) thread_.join();
    if (stopEvent_) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
    }
}

std::string IpcServer::BuildPollJson(uint64_t afterSeq, bool includeConfig) {
    EngineTelemetry t = engine_.GetTelemetry();
    auto evs = engine_.PopNewEvents(afterSeq, 64);

    std::ostringstream os;
    os.precision(3);
    os << std::fixed;
    os << "{";
    os << "\"ok\":true";
    os << ",\"conn\":" << int(t.ds.conn);
    os << ",\"isEdge\":" << (t.ds.isEdge ? "true" : "false");
    os << ",\"hdAudio\":" << (t.ds.usbHdAudioActive ? "true" : "false");
    os << ",\"endpoint\":\"" << jsonEscape(wideToUtf8(t.audioEndpoint)) << "\"";
    os << ",\"hooksActive\":" << (t.hooksActive ? "true" : "false");
    os << ",\"dgArmed\":" << (t.dualGaugeArmed ? "true" : "false");
    os << ",\"mode\":" << int(t.mode);
    os << ",\"modeName\":\"" << HapticsEngine::GameModeName(t.mode) << "\"";
    os << ",\"weather\":" << int(t.weather);
    os << ",\"weatherName\":\"" << HapticsEngine::WeatherName(t.weather) << "\"";
    os << ",\"envL\":" << t.envLeft << ",\"envR\":" << t.envRight;
    os << ",\"envLow\":" << t.envLow << ",\"envHigh\":" << t.envHigh;
    uint8_t lr = (t.ds.conn != ConnectionType::Disconnected) ? t.ds.lightR : t.ds.desiredLightR;
    uint8_t lg = (t.ds.conn != ConnectionType::Disconnected) ? t.ds.lightG : t.ds.desiredLightG;
    uint8_t lb = (t.ds.conn != ConnectionType::Disconnected) ? t.ds.lightB : t.ds.desiredLightB;
    os << ",\"lightR\":" << int(lr) << ",\"lightG\":" << int(lg) << ",\"lightB\":" << int(lb);
    os << ",\"leftTrigMode\":" << int(t.ds.leftTrigger.mode) << ",\"rightTrigMode\":" << int(t.ds.rightTrigger.mode);
    os << ",\"lTrig\":[" << int(t.ds.leftTrigger.mode) << "," << int(t.ds.leftTrigger.p0) << "," << int(t.ds.leftTrigger.p1) << "," << int(t.ds.leftTrigger.p2) << "," << int(t.ds.leftTrigger.p3) << "]";
    os << ",\"rTrig\":[" << int(t.ds.rightTrigger.mode) << "," << int(t.ds.rightTrigger.p0) << "," << int(t.ds.rightTrigger.p1) << "," << int(t.ds.rightTrigger.p2) << "," << int(t.ds.rightTrigger.p3) << "]";
    Config curCfg = engine_.GetConfigStore().Get();
    os << ",\"trigScale\":" << (curCfg.enabled && curCfg.enableAdaptiveTriggers ? curCfg.triggerStrength : 0.0f);
    os << ",\"lightBright\":" << (curCfg.enabled && curCfg.enableLightbar ? curCfg.lightbarBrightness : 0.0f);
    os << ",\"spkEn\":" << ((curCfg.enabled && curCfg.enableSpeaker) ? "true" : "false");
    os << ",\"spkVol\":" << curCfg.speakerVolume;
    os << ",\"totalEvents\":" << t.totalEventsCaptured;

    os << ",\"events\":[";
    for (size_t i = 0; i < evs.size(); ++i) {
        const auto& e = evs[i];
        if (i) os << ",";
        os << "{\"seq\":" << e.seq
           << ",\"ts\":" << e.timestampMs
           << ",\"src\":\"" << jsonEscape(e.source) << "\""
           << ",\"seId\":" << e.seId
           << ",\"name\":\"" << jsonEscape(e.name) << "\""
           << ",\"cat\":" << int(e.category)
           << ",\"catName\":\"" << (e.category < CAT_COUNT ? kCategoryNames[e.category] : "None") << "\""
           << ",\"preset\":" << int(e.preset)
           << ",\"presetName\":\"" << (e.preset < HP_COUNT ? kPresetNames[e.preset] : "HP_NONE") << "\""
           << ",\"gain\":" << e.gain
           << ",\"sup\":" << (e.suppressed ? "true" : "false")
           << "}";
    }
    os << "]";

    if (includeConfig) {
        std::string cfgJ = engine_.GetConfigStore().ToJson();
        // Compact newlines for single-line NDJSON framing
        std::string flat;
        flat.reserve(cfgJ.size());
        for (char c : cfgJ) {
            if (c != '\n' && c != '\r') flat.push_back(c);
        }
        os << ",\"config\":" << flat;
    }

    os << "}";
    return os.str();
}

std::string IpcServer::HandleCommand(const std::string& line) {
    std::string cmd;
    if (!getJsonStr(line, "cmd", cmd)) {
        return "{\"ok\":false,\"err\":\"missing cmd\"}";
    }

    if (cmd == "poll" || cmd == "get_status") {
        int64_t afterSeq = 0;
        getJsonInt(line, "afterSeq", afterSeq);
        return BuildPollJson(uint64_t(std::max<int64_t>(0, afterSeq)), cmd == "get_status");
    }

    if (cmd == "set_config") {
        size_t pos = line.find("\"config\"");
        std::string sub = (pos != std::string::npos) ? line.substr(pos) : line;
        engine_.GetConfigStore().ApplyJsonPatch(sub);
        engine_.ApplyConfigNow();
        bool save = false;
        if (getJsonBool(line, "save", save) && save) {
            engine_.GetConfigStore().SaveToFile(L"");
        }
        return "{\"ok\":true}";
    }

    if (cmd == "save_config") {
        bool ok = engine_.GetConfigStore().SaveToFile(L"");
        return ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"save failed\"}";
    }

    if (cmd == "set_override") {
        int64_t seId = -1, preset = 0;
        bool en = true;
        float gain = 0.8f;
        getJsonInt(line, "seId", seId);
        getJsonInt(line, "preset", preset);
        getJsonBool(line, "enabled", en);
        getJsonFloat(line, "gain", gain);
        if (seId >= 0 && seId < SE_TABLE_COUNT && preset >= 0 && preset < HP_COUNT) {
            SeOverride ov{en, static_cast<HapticPreset>(preset), gain};
            engine_.GetConfigStore().SetOverride(int(seId), ov);
            engine_.GetConfigStore().SaveToFile(L"");
            return "{\"ok\":true}";
        }
        return "{\"ok\":false,\"err\":\"invalid seId/preset\"}";
    }

    if (cmd == "clear_override") {
        int64_t seId = -1;
        getJsonInt(line, "seId", seId);
        if (seId >= 0) {
            engine_.GetConfigStore().ClearOverride(int(seId));
            engine_.GetConfigStore().SaveToFile(L"");
        }
        return "{\"ok\":true}";
    }

    if (cmd == "test_preset") {
        int64_t preset = 0;
        float gain = 0.85f, pan = 0.0f;
        getJsonInt(line, "preset", preset);
        getJsonFloat(line, "gain", gain);
        getJsonFloat(line, "pan", pan);
        if (preset > 0 && preset < HP_COUNT) {
            engine_.TestFirePreset(static_cast<HapticPreset>(preset), gain, pan);
        }
        return "{\"ok\":true}";
    }

    if (cmd == "test_trigger") {
        int64_t lm = 0, l0 = 0, l1 = 0, l2 = 0, l3 = 0;
        int64_t rm = 0, r0 = 0, r1 = 0, r2 = 0, r3 = 0;
        float dur = 4.0f;
        getJsonInt(line, "leftMode", lm); getJsonInt(line, "l0", l0); getJsonInt(line, "l1", l1); getJsonInt(line, "l2", l2); getJsonInt(line, "l3", l3);
        getJsonInt(line, "rightMode", rm); getJsonInt(line, "r0", r0); getJsonInt(line, "r1", r1); getJsonInt(line, "r2", r2); getJsonInt(line, "r3", r3);
        getJsonFloat(line, "duration", dur);
        TriggerProfile lp{static_cast<TriggerMode>(lm), uint8_t(l0), uint8_t(l1), uint8_t(l2), uint8_t(l3)};
        TriggerProfile rp{static_cast<TriggerMode>(rm), uint8_t(r0), uint8_t(r1), uint8_t(r2), uint8_t(r3)};
        engine_.TestTriggerOverride(lp, rp, dur);
        return "{\"ok\":true}";
    }

    if (cmd == "test_lightbar") {
        int64_t r = 255, g = 200, b = 80;
        float dur = 1.5f;
        getJsonInt(line, "r", r); getJsonInt(line, "g", g); getJsonInt(line, "b", b);
        getJsonFloat(line, "duration", dur);
        engine_.TestLightbarFlash(uint8_t(r), uint8_t(g), uint8_t(b), dur);
        return "{\"ok\":true}";
    }

    if (cmd == "simulate_se") {
        int64_t seId = -1;
        getJsonInt(line, "seId", seId);
        if (seId >= 0 && seId < SE_TABLE_COUNT) {
            engine_.OnSoundEvent(int(seId), 1.0f, 0.0f);
        }
        return "{\"ok\":true}";
    }

    if (cmd == "simulate_mode") {
        int64_t m = 0;
        getJsonInt(line, "mode", m);
        if (m >= 0 && m <= int(GameMode::PhotoMode)) {
            engine_.OnModeChanged(static_cast<GameMode>(m), "StudioSim");
        }
        return "{\"ok\":true}";
    }

    return "{\"ok\":false,\"err\":\"unknown cmd\"}";
}

void IpcServer::ServerLoop() {
    HANDLE hIoEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE hStop = static_cast<HANDLE>(stopEvent_);
    if (!hIoEvent || !hStop) {
        if (hIoEvent) CloseHandle(hIoEvent);
        return;
    }

    auto waitOv = [&](HANDLE hPipe, OVERLAPPED& ov, DWORD* outBytes) -> bool {
        HANDLE handles[2] = { ov.hEvent, hStop };
        DWORD wr = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (wr == WAIT_OBJECT_0) {
            DWORD dummy = 0;
            return GetOverlappedResult(hPipe, &ov, outBytes ? outBytes : &dummy, FALSE) != FALSE;
        }
        CancelIoEx(hPipe, &ov);
        DWORD dummy = 0;
        GetOverlappedResult(hPipe, &ov, &dummy, TRUE);
        return false;
    };

    while (running_.load()) {
        HANDLE hPipe = CreateNamedPipeW(
            kPipeName,
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            4,
            65536,
            65536,
            100,
            nullptr
        );
        if (hPipe == INVALID_HANDLE_VALUE) {
            if (WaitForSingleObject(hStop, 500) == WAIT_OBJECT_0) break;
            continue;
        }

        OVERLAPPED ovConn{};
        ovConn.hEvent = hIoEvent;
        ResetEvent(hIoEvent);

        bool connected = false;
        if (ConnectNamedPipe(hPipe, &ovConn)) {
            connected = true;
        } else {
            DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connected = true;
            } else if (err == ERROR_IO_PENDING) {
                connected = waitOv(hPipe, ovConn, nullptr);
            }
        }

        if (!running_.load()) {
            CloseHandle(hPipe);
            break;
        }

        if (connected) {
            std::string recvBuf;
            char chunk[4096];
            while (running_.load()) {
                OVERLAPPED ovRead{};
                ovRead.hEvent = hIoEvent;
                ResetEvent(hIoEvent);
                DWORD bytesRead = 0;
                BOOL ok = ReadFile(hPipe, chunk, sizeof(chunk), &bytesRead, &ovRead);
                if (!ok) {
                    DWORD err = GetLastError();
                    if (err == ERROR_IO_PENDING) {
                        if (!waitOv(hPipe, ovRead, &bytesRead)) break;
                    } else {
                        break;
                    }
                }
                if (bytesRead == 0) break;
                recvBuf.append(chunk, bytesRead);

                size_t nl = 0;
                while ((nl = recvBuf.find('\n')) != std::string::npos) {
                    std::string line = recvBuf.substr(0, nl);
                    recvBuf.erase(0, nl + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty()) continue;

                    std::string resp = HandleCommand(line);
                    resp.push_back('\n');

                    OVERLAPPED ovWrite{};
                    ovWrite.hEvent = hIoEvent;
                    ResetEvent(hIoEvent);
                    DWORD written = 0;
                    BOOL wok = WriteFile(hPipe, resp.data(), DWORD(resp.size()), &written, &ovWrite);
                    if (!wok) {
                        DWORD werr = GetLastError();
                        if (werr == ERROR_IO_PENDING) {
                            if (!waitOv(hPipe, ovWrite, &written)) goto disconnect;
                        } else {
                            goto disconnect;
                        }
                    }
                }
            }
        }
disconnect:
        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
    }

    CloseHandle(hIoEvent);
}

} // namespace s2ds
