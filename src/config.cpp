#include "config.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace s2ds {

static float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

Config ConfigStore::Get() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return cfg_;
}

void ConfigStore::Set(const Config& cfg) {
    std::lock_guard<std::mutex> lk(mtx_);
    cfg_ = cfg;
}

void ConfigStore::SetOverride(int seId, const SeOverride& ov) {
    std::lock_guard<std::mutex> lk(mtx_);
    cfg_.seOverrides[seId] = ov;
}

void ConfigStore::ClearOverride(int seId) {
    std::lock_guard<std::mutex> lk(mtx_);
    cfg_.seOverrides.erase(seId);
}

std::wstring ConfigStore::GetPath() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return path_;
}

void ConfigStore::SetPath(const std::wstring& path) {
    std::lock_guard<std::mutex> lk(mtx_);
    path_ = path;
}

std::string ConfigStore::ToJson() const {
    std::lock_guard<std::mutex> lk(mtx_);
    std::ostringstream os;
    os.precision(3);
    os << std::fixed;
    os << "{\n";
    os << "  \"enabled\": " << (cfg_.enabled ? "true" : "false") << ",\n";
    os << "  \"preferUsbHdAudio\": " << (cfg_.preferUsbHdAudio ? "true" : "false") << ",\n";
    os << "  \"suppressNativeXInputRumble\": " << (cfg_.suppressNativeXInputRumble ? "true" : "false") << ",\n";
    os << "  \"enableCameraQuake\": " << (cfg_.enableCameraQuake ? "true" : "false") << ",\n";
    os << "  \"enableAdaptiveTriggers\": " << (cfg_.enableAdaptiveTriggers ? "true" : "false") << ",\n";
    os << "  \"enableLightbar\": " << (cfg_.enableLightbar ? "true" : "false") << ",\n";
    os << "  \"enableSpeaker\": " << (cfg_.enableSpeaker ? "true" : "false") << ",\n";
    os << "  \"enableWeatherAmbience\": " << (cfg_.enableWeatherAmbience ? "true" : "false") << ",\n";
    os << "  \"enableStereoFootsteps\": " << (cfg_.enableStereoFootsteps ? "true" : "false") << ",\n";
    os << "  \"debugLogEvents\": " << (cfg_.debugLogEvents ? "true" : "false") << ",\n";
    os << "  \"masterGain\": " << cfg_.masterGain << ",\n";
    os << "  \"triggerStrength\": " << cfg_.triggerStrength << ",\n";
    os << "  \"lightbarBrightness\": " << cfg_.lightbarBrightness << ",\n";
    os << "  \"speakerVolume\": " << cfg_.speakerVolume << ",\n";
    os << "  \"cameraQuakeGain\": " << cfg_.cameraQuakeGain << ",\n";
    os << "  \"nativeRumbleGain\": " << cfg_.nativeRumbleGain << ",\n";
    os << "  \"triggerFieldCameraZoom\": " << (cfg_.triggerFieldCameraZoom ? "true" : "false") << ",\n";
    os << "  \"triggerPhotoZoom\": " << (cfg_.triggerPhotoZoom ? "true" : "false") << ",\n";
    os << "  \"triggerAlchemyDetent\": " << (cfg_.triggerAlchemyDetent ? "true" : "false") << ",\n";
    os << "  \"triggerBattleDualTrigger\": " << (cfg_.triggerBattleDualTrigger ? "true" : "false") << ",\n";
    os << "  \"triggerBattleDgOnly\": " << (cfg_.triggerBattleDgOnly ? "true" : "false") << ",\n";
    os << "  \"triggerCustomMinigameR2\": " << (cfg_.triggerCustomMinigameR2 ? "true" : "false") << ",\n";
    os << "  \"lightbarDynamic\": " << (cfg_.lightbarDynamic ? "true" : "false") << ",\n";
    os << "  \"customLightbarR\": " << int(cfg_.customLightbarR) << ",\n";
    os << "  \"customLightbarG\": " << int(cfg_.customLightbarG) << ",\n";
    os << "  \"customLightbarB\": " << int(cfg_.customLightbarB) << ",\n";

    os << "  \"categoryEnabled\": [";
    for (int i = 0; i < CAT_COUNT; ++i) {
        if (i) os << ", ";
        os << (cfg_.categoryEnabled[i] ? "true" : "false");
    }
    os << "],\n";

    os << "  \"categoryGain\": [";
    for (int i = 0; i < CAT_COUNT; ++i) {
        if (i) os << ", ";
        os << cfg_.categoryGain[i];
    }
    os << "],\n";

    os << "  \"seOverrides\": {";
    bool first = true;
    for (const auto& kv : cfg_.seOverrides) {
        if (!first) os << ",";
        first = false;
        os << "\n    \"" << kv.first << "\": {\"enabled\": "
           << (kv.second.enabled ? "true" : "false")
           << ", \"preset\": " << int(kv.second.preset)
           << ", \"gain\": " << kv.second.gain << "}";
    }
    if (!first) os << "\n  ";
    os << "}\n";
    os << "}\n";
    return os.str();
}

// Lightweight tolerant JSON key extractors (zero external dependencies)
static bool findKeyPos(const std::string& json, const char* key, size_t& valPos) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return false;
    p = json.find(':', p + needle.size());
    if (p == std::string::npos) return false;
    ++p;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
    valPos = p;
    return p < json.size();
}

static bool extractBool(const std::string& json, const char* key, bool& out) {
    size_t p = 0;
    if (!findKeyPos(json, key, p)) return false;
    if (json.compare(p, 4, "true") == 0) { out = true; return true; }
    if (json.compare(p, 5, "false") == 0) { out = false; return true; }
    return false;
}

static bool extractFloat(const std::string& json, const char* key, float& out) {
    size_t p = 0;
    if (!findKeyPos(json, key, p)) return false;
    char* end = nullptr;
    float v = std::strtof(json.c_str() + p, &end);
    if (end == json.c_str() + p) return false;
    out = v;
    return true;
}

static bool extractInt(const std::string& json, const char* key, int& out) {
    size_t p = 0;
    if (!findKeyPos(json, key, p)) return false;
    char* end = nullptr;
    long v = std::strtol(json.c_str() + p, &end, 10);
    if (end == json.c_str() + p) return false;
    out = int(v);
    return true;
}

bool ConfigStore::ApplyJsonPatch(const std::string& json) {
    std::lock_guard<std::mutex> lk(mtx_);
    extractBool(json, "enabled", cfg_.enabled);
    extractBool(json, "preferUsbHdAudio", cfg_.preferUsbHdAudio);
    extractBool(json, "suppressNativeXInputRumble", cfg_.suppressNativeXInputRumble);
    extractBool(json, "enableCameraQuake", cfg_.enableCameraQuake);
    extractBool(json, "enableAdaptiveTriggers", cfg_.enableAdaptiveTriggers);
    extractBool(json, "enableLightbar", cfg_.enableLightbar);
    extractBool(json, "enableSpeaker", cfg_.enableSpeaker);
    extractBool(json, "enableWeatherAmbience", cfg_.enableWeatherAmbience);
    extractBool(json, "enableStereoFootsteps", cfg_.enableStereoFootsteps);
    extractBool(json, "debugLogEvents", cfg_.debugLogEvents);

    if (extractFloat(json, "masterGain", cfg_.masterGain)) cfg_.masterGain = clampf(cfg_.masterGain, 0.0f, 2.0f);
    if (extractFloat(json, "triggerStrength", cfg_.triggerStrength)) cfg_.triggerStrength = clampf(cfg_.triggerStrength, 0.0f, 1.0f);
    if (extractFloat(json, "lightbarBrightness", cfg_.lightbarBrightness)) cfg_.lightbarBrightness = clampf(cfg_.lightbarBrightness, 0.0f, 1.0f);
    if (extractFloat(json, "speakerVolume", cfg_.speakerVolume)) cfg_.speakerVolume = clampf(cfg_.speakerVolume, 0.0f, 1.0f);
    if (extractFloat(json, "cameraQuakeGain", cfg_.cameraQuakeGain)) cfg_.cameraQuakeGain = clampf(cfg_.cameraQuakeGain, 0.0f, 2.0f);
    if (extractFloat(json, "nativeRumbleGain", cfg_.nativeRumbleGain)) cfg_.nativeRumbleGain = clampf(cfg_.nativeRumbleGain, 0.0f, 2.0f);

    extractBool(json, "triggerFieldCameraZoom", cfg_.triggerFieldCameraZoom);
    extractBool(json, "triggerPhotoZoom", cfg_.triggerPhotoZoom);
    extractBool(json, "triggerAlchemyDetent", cfg_.triggerAlchemyDetent);
    extractBool(json, "triggerBattleDualTrigger", cfg_.triggerBattleDualTrigger);
    extractBool(json, "triggerBattleDgOnly", cfg_.triggerBattleDgOnly);
    extractBool(json, "triggerCustomMinigameR2", cfg_.triggerCustomMinigameR2);

    extractBool(json, "lightbarDynamic", cfg_.lightbarDynamic);
    int iv = 0;
    if (extractInt(json, "customLightbarR", iv)) cfg_.customLightbarR = uint8_t(std::clamp(iv, 0, 255));
    if (extractInt(json, "customLightbarG", iv)) cfg_.customLightbarG = uint8_t(std::clamp(iv, 0, 255));
    if (extractInt(json, "customLightbarB", iv)) cfg_.customLightbarB = uint8_t(std::clamp(iv, 0, 255));

    size_t p = 0;
    if (findKeyPos(json, "categoryEnabled", p) && json[p] == '[') {
        size_t end = json.find(']', p);
        if (end != std::string::npos) {
            std::string arr = json.substr(p + 1, end - p - 1);
            size_t cur = 0;
            for (int i = 0; i < CAT_COUNT && cur < arr.size(); ++i) {
                while (cur < arr.size() && (arr[cur] == ' ' || arr[cur] == ',' || arr[cur] == '\n' || arr[cur] == '\r')) ++cur;
                if (arr.compare(cur, 4, "true") == 0) { cfg_.categoryEnabled[i] = true; cur += 4; }
                else if (arr.compare(cur, 5, "false") == 0) { cfg_.categoryEnabled[i] = false; cur += 5; }
                else break;
            }
        }
    }

    if (findKeyPos(json, "categoryGain", p) && json[p] == '[') {
        size_t end = json.find(']', p);
        if (end != std::string::npos) {
            std::string arr = json.substr(p + 1, end - p - 1);
            const char* s = arr.c_str();
            for (int i = 0; i < CAT_COUNT; ++i) {
                while (*s == ' ' || *s == ',' || *s == '\n' || *s == '\r') ++s;
                if (!*s) break;
                char* nxt = nullptr;
                float v = std::strtof(s, &nxt);
                if (nxt == s) break;
                cfg_.categoryGain[i] = clampf(v, 0.0f, 2.0f);
                s = nxt;
            }
        }
    }

    if (findKeyPos(json, "seOverrides", p) && json[p] == '{') {
        // Parse flat map of "seId": {"enabled":..., "preset":..., "gain":...}
        size_t cur = p + 1;
        size_t braceDepth = 1;
        size_t endObj = cur;
        while (endObj < json.size() && braceDepth > 0) {
            if (json[endObj] == '{') ++braceDepth;
            else if (json[endObj] == '}') --braceDepth;
            ++endObj;
        }
        std::string sub = json.substr(cur, (endObj > cur) ? (endObj - cur - 1) : 0);
        size_t pos = 0;
        while (pos < sub.size()) {
            size_t q1 = sub.find('"', pos);
            if (q1 == std::string::npos) break;
            size_t q2 = sub.find('"', q1 + 1);
            if (q2 == std::string::npos) break;
            int id = std::atoi(sub.substr(q1 + 1, q2 - q1 - 1).c_str());
            size_t ob = sub.find('{', q2);
            if (ob == std::string::npos) break;
            size_t cb = sub.find('}', ob);
            if (cb == std::string::npos) break;
            std::string entry = sub.substr(ob, cb - ob + 1);
            SeOverride ov;
            extractBool(entry, "enabled", ov.enabled);
            int pr = 0;
            if (extractInt(entry, "preset", pr) && pr >= 0 && pr < HP_COUNT) ov.preset = static_cast<HapticPreset>(pr);
            if (extractFloat(entry, "gain", ov.gain)) ov.gain = clampf(ov.gain, 0.0f, 2.0f);
            if (id >= 0 && id < SE_TABLE_COUNT) {
                cfg_.seOverrides[id] = ov;
            }
            pos = cb + 1;
        }
    }

    return true;
}

bool ConfigStore::LoadFromFile(const std::wstring& path) {
    SetPath(path);
    FILE* fp = _wfopen(path.c_str(), L"rb");
    if (!fp) return false;
    std::string content;
    char buf[4096];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), fp)) > 0) content.append(buf, n);
    std::fclose(fp);
    return ApplyJsonPatch(content);
}

bool ConfigStore::SaveToFile(const std::wstring& path) const {
    std::wstring target = path.empty() ? GetPath() : path;
    if (target.empty()) return false;
    std::string json = ToJson();
    FILE* fp = _wfopen(target.c_str(), L"wb");
    if (!fp) return false;
    std::fwrite(json.data(), 1, json.size(), fp);
    std::fclose(fp);
    return true;
}

} // namespace s2ds
