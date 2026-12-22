#include "config.h"
#include "json.h"

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <sstream>
#include <windows.h>

Settings defaultSettings() {
    return Settings{};
}

namespace config {
namespace {

std::filesystem::path appDataRoot() {
    wchar_t buffer[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", buffer, static_cast<DWORD>(std::size(buffer)));
    if (n > 0 && n < std::size(buffer)) {
        return std::filesystem::path(std::wstring(buffer, n)) / L"Valoradar";
    }
    return std::filesystem::current_path() / L"ValoradarData";
}

double getNumber(const json::Value& obj, const char* key, double fallback) {
    const json::Value* v = obj.find(key);
    return (v && v->type == json::Value::Type::Number) ? v->number : fallback;
}

bool getBool(const json::Value& obj, const char* key, bool fallback) {
    const json::Value* v = obj.find(key);
    return (v && v->type == json::Value::Type::Bool) ? v->boolean : fallback;
}

std::string getString(const json::Value& obj, const char* key, const std::string& fallback) {
    const json::Value* v = obj.find(key);
    return (v && v->type == json::Value::Type::String) ? v->string : fallback;
}

const json::Value* getObject(const json::Value& obj, const char* key) {
    const json::Value* v = obj.find(key);
    return (v && v->type == json::Value::Type::Object) ? v : nullptr;
}

float clamp01(double v) {
    return static_cast<float>(std::clamp(v, 0.0, 1.0));
}

void putColor(json::Value& parent, const char* key, const float c[4]) {
    json::Value arr = json::Value::makeArray();
    for (int i = 0; i < 4; ++i) arr.array.push_back(json::Value::makeNumber(c[i]));
    parent.object.emplace_back(key, std::move(arr));
}

void getColor(const json::Value& parent, const char* key, float c[4]) {
    const json::Value* v = parent.find(key);
    if (!v || v->type != json::Value::Type::Array || v->array.size() < 4) return;
    for (int i = 0; i < 4; ++i) {
        if (v->array[i].type == json::Value::Type::Number) {
            c[i] = clamp01(v->array[i].number);
        }
    }
}

void putBoolArray(json::Value& parent, const char* key, const bool* values, int count) {
    json::Value arr = json::Value::makeArray();
    for (int i = 0; i < count; ++i) arr.array.push_back(json::Value::makeBool(values[i]));
    parent.object.emplace_back(key, std::move(arr));
}

void getBoolArray(const json::Value& parent, const char* key, bool* values, int count) {
    const json::Value* v = parent.find(key);
    if (!v || v->type != json::Value::Type::Array) return;
    for (int i = 0; i < count && i < static_cast<int>(v->array.size()); ++i) {
        if (v->array[i].type == json::Value::Type::Bool) values[i] = v->array[i].boolean;
    }
}

void putFloatArray(json::Value& parent, const char* key, const float* values, int count) {
    json::Value arr = json::Value::makeArray();
    for (int i = 0; i < count; ++i) arr.array.push_back(json::Value::makeNumber(values[i]));
    parent.object.emplace_back(key, std::move(arr));
}

void getFloatArray(const json::Value& parent, const char* key, float* values, int count) {
    const json::Value* v = parent.find(key);
    if (!v || v->type != json::Value::Type::Array) return;
    for (int i = 0; i < count && i < static_cast<int>(v->array.size()); ++i) {
        if (v->array[i].type == json::Value::Type::Number) {
            values[i] = static_cast<float>(v->array[i].number);
        }
    }
}

json::Value toJson(const Settings& s) {
    json::Value root = json::Value::makeObject();
    root.object.emplace_back("version", json::Value::makeNumber(1));

    json::Value audio = json::Value::makeObject();
    audio.object.emplace_back("deviceId", json::Value::makeString(s.deviceId));
    audio.object.emplace_back("mode", json::Value::makeNumber(static_cast<int>(s.mode)));
    audio.object.emplace_back("masterGain", json::Value::makeNumber(s.masterGain));
    audio.object.emplace_back("autoStart", json::Value::makeBool(s.autoStart));
    root.object.emplace_back("audio", std::move(audio));

    json::Value detection = json::Value::makeObject();
    detection.object.emplace_back("sensitivity", json::Value::makeNumber(s.sensitivity));
    detection.object.emplace_back("noiseGateDb", json::Value::makeNumber(s.noiseGateDb));
    detection.object.emplace_back("mergeMs", json::Value::makeNumber(s.mergeMs));
    detection.object.emplace_back("lifetime", json::Value::makeNumber(s.lifetime));
    detection.object.emplace_back("maxEvents", json::Value::makeNumber(s.maxEvents));
    detection.object.emplace_back("classify", json::Value::makeBool(s.classify));
    putBoolArray(detection, "bandEnabled", s.bandEnabled, kBandCount);
    putFloatArray(detection, "bandGain", s.bandGain, kBandCount);
    putBoolArray(detection, "classEnabled", s.classEnabled, static_cast<int>(SoundClass::Count));
    putBoolArray(detection, "abilityEnabled", s.abilityEnabled, static_cast<int>(AbilityType::Count));
    detection.object.emplace_back("gunshotShooterOnly", json::Value::makeBool(s.gunshotShooterOnly));
    detection.object.emplace_back("gunshotDirBandMax", json::Value::makeNumber(s.gunshotDirBandMax));
    detection.object.emplace_back("impactSuppressMs", json::Value::makeNumber(s.impactSuppressMs));
    detection.object.emplace_back("abilityThrowerAnchor", json::Value::makeBool(s.abilityThrowerAnchor));
    detection.object.emplace_back("abilitySuppressEffects", json::Value::makeBool(s.abilitySuppressEffects));
    detection.object.emplace_back("abilityChainMs", json::Value::makeNumber(s.abilityChainMs));
    root.object.emplace_back("detection", std::move(detection));

    json::Value anti = json::Value::makeObject();
    anti.object.emplace_back("enabled", json::Value::makeBool(s.antiFlashEnabled));
    anti.object.emplace_back("includeBlind", json::Value::makeBool(s.antiFlashIncludeBlind));
    anti.object.emplace_back("triggerOnCast", json::Value::makeBool(s.antiFlashTriggerOnCast));
    anti.object.emplace_back("requireFront", json::Value::makeBool(s.antiFlashRequireFront));
    anti.object.emplace_back("coneDeg", json::Value::makeNumber(s.antiFlashConeDeg));
    anti.object.emplace_back("leadMs", json::Value::makeNumber(s.antiFlashLeadMs));
    anti.object.emplace_back("minIntervalMs", json::Value::makeNumber(s.antiFlashMinIntervalMs));
    anti.object.emplace_back("banner", json::Value::makeBool(s.antiFlashBanner));
    anti.object.emplace_back("edge", json::Value::makeBool(s.antiFlashEdge));
    anti.object.emplace_back("pulse", json::Value::makeBool(s.antiFlashPulse));
    anti.object.emplace_back("scale", json::Value::makeNumber(s.antiFlashScale));
    root.object.emplace_back("antiFlash", std::move(anti));

    json::Value radar = json::Value::makeObject();
    radar.object.emplace_back("style", json::Value::makeNumber(s.style));
    radar.object.emplace_back("size", json::Value::makeNumber(s.radarSize));
    radar.object.emplace_back("rings", json::Value::makeNumber(s.rings));
    radar.object.emplace_back("bgAlpha", json::Value::makeNumber(s.bgAlpha));
    radar.object.emplace_back("ringAlpha", json::Value::makeNumber(s.ringAlpha));
    radar.object.emplace_back("sweep", json::Value::makeBool(s.sweep));
    radar.object.emplace_back("sweepSpeed", json::Value::makeNumber(s.sweepSpeed));
    radar.object.emplace_back("ticks", json::Value::makeBool(s.ticks));
    radar.object.emplace_back("labels", json::Value::makeBool(s.labels));
    radar.object.emplace_back("icons", json::Value::makeBool(s.icons));
    radar.object.emplace_back("iconStyle", json::Value::makeNumber(s.iconStyle));
    radar.object.emplace_back("iconScale", json::Value::makeNumber(s.iconScale));
    radar.object.emplace_back("indicatorWidth", json::Value::makeNumber(s.indicatorWidth));
    radar.object.emplace_back("indicatorNeedle", json::Value::makeBool(s.indicatorNeedle));
    radar.object.emplace_back("heat", json::Value::makeBool(s.heat));
    radar.object.emplace_back("heatStrength", json::Value::makeNumber(s.heatStrength));
    radar.object.emplace_back("invertLR", json::Value::makeBool(s.invertLR));
    radar.object.emplace_back("rotateDeg", json::Value::makeNumber(s.rotateDeg));
    root.object.emplace_back("radar", std::move(radar));

    json::Value colors = json::Value::makeObject();
    putColor(colors, "footstep", s.colFootstep);
    putColor(colors, "gunshot", s.colGunshot);
    putColor(colors, "reload", s.colReload);
    putColor(colors, "impact", s.colImpact);
    putColor(colors, "unknown", s.colUnknown);
    json::Value abilities = json::Value::makeArray();
    for (int i = 0; i < static_cast<int>(AbilityType::Count); ++i) {
        json::Value c = json::Value::makeArray();
        for (int k = 0; k < 4; ++k) c.array.push_back(json::Value::makeNumber(s.colAbilityType[i][k]));
        abilities.array.push_back(std::move(c));
    }
    colors.object.emplace_back("abilities", std::move(abilities));
    putColor(colors, "ring", s.colRing);
    putColor(colors, "accent", s.colAccent);
    putColor(colors, "antiFlash", s.colAntiFlash);
    root.object.emplace_back("colors", std::move(colors));

    json::Value overlay = json::Value::makeObject();
    overlay.object.emplace_back("enabled", json::Value::makeBool(s.overlayEnabled));
    overlay.object.emplace_back("clickThrough", json::Value::makeBool(s.clickThrough));
    overlay.object.emplace_back("monitor", json::Value::makeNumber(s.monitor));
    overlay.object.emplace_back("corner", json::Value::makeNumber(s.corner));
    overlay.object.emplace_back("offsetX", json::Value::makeNumber(s.offsetX));
    overlay.object.emplace_back("offsetY", json::Value::makeNumber(s.offsetY));
    overlay.object.emplace_back("customX", json::Value::makeNumber(s.customX));
    overlay.object.emplace_back("customY", json::Value::makeNumber(s.customY));
    overlay.object.emplace_back("fps", json::Value::makeNumber(s.overlayFps));
    root.object.emplace_back("overlay", std::move(overlay));

    json::Value ui = json::Value::makeObject();
    ui.object.emplace_back("demo", json::Value::makeBool(s.demo));
    root.object.emplace_back("ui", std::move(ui));

    return root;
}

void fromJson(const json::Value& root, Settings& s) {
    if (const json::Value* audio = getObject(root, "audio")) {
        s.deviceId = getString(*audio, "deviceId", s.deviceId);
        int mode = static_cast<int>(getNumber(*audio, "mode", static_cast<int>(s.mode)));
        s.mode = static_cast<ChannelMode>(std::clamp(mode, 0, 2));
        s.masterGain = static_cast<float>(std::clamp(getNumber(*audio, "masterGain", s.masterGain), 0.0, 4.0));
        s.autoStart = getBool(*audio, "autoStart", s.autoStart);
    }

    if (const json::Value* d = getObject(root, "detection")) {
        s.sensitivity = static_cast<float>(std::clamp(getNumber(*d, "sensitivity", s.sensitivity), 0.1, 4.0));
        s.noiseGateDb = static_cast<float>(std::clamp(getNumber(*d, "noiseGateDb", s.noiseGateDb), -90.0, -20.0));
        s.mergeMs = static_cast<float>(std::clamp(getNumber(*d, "mergeMs", s.mergeMs), 0.0, 500.0));
        s.lifetime = static_cast<float>(std::clamp(getNumber(*d, "lifetime", s.lifetime), 0.2, 6.0));
        s.maxEvents = std::clamp(static_cast<int>(getNumber(*d, "maxEvents", s.maxEvents)), 1, 48);
        s.classify = getBool(*d, "classify", s.classify);
        getBoolArray(*d, "bandEnabled", s.bandEnabled, kBandCount);
        getFloatArray(*d, "bandGain", s.bandGain, kBandCount);
        getBoolArray(*d, "classEnabled", s.classEnabled, static_cast<int>(SoundClass::Count));
        getBoolArray(*d, "abilityEnabled", s.abilityEnabled, static_cast<int>(AbilityType::Count));
        for (float& g : s.bandGain) g = std::clamp(g, 0.0f, 4.0f);
        s.gunshotShooterOnly = getBool(*d, "gunshotShooterOnly", s.gunshotShooterOnly);
        s.gunshotDirBandMax = std::clamp(static_cast<int>(getNumber(*d, "gunshotDirBandMax", s.gunshotDirBandMax)), 0, 4);
        s.impactSuppressMs = static_cast<float>(std::clamp(getNumber(*d, "impactSuppressMs", s.impactSuppressMs), 0.0, 2000.0));
        s.abilityThrowerAnchor = getBool(*d, "abilityThrowerAnchor", s.abilityThrowerAnchor);
        s.abilitySuppressEffects = getBool(*d, "abilitySuppressEffects", s.abilitySuppressEffects);
        s.abilityChainMs = static_cast<float>(std::clamp(getNumber(*d, "abilityChainMs", s.abilityChainMs), 100.0, 3000.0));
    }

    if (const json::Value* a = getObject(root, "antiFlash")) {
        s.antiFlashEnabled = getBool(*a, "enabled", s.antiFlashEnabled);
        s.antiFlashIncludeBlind = getBool(*a, "includeBlind", s.antiFlashIncludeBlind);
        s.antiFlashTriggerOnCast = getBool(*a, "triggerOnCast", s.antiFlashTriggerOnCast);
        s.antiFlashRequireFront = getBool(*a, "requireFront", s.antiFlashRequireFront);
        s.antiFlashConeDeg = static_cast<float>(std::clamp(getNumber(*a, "coneDeg", s.antiFlashConeDeg), 5.0, 180.0));
        s.antiFlashLeadMs = std::clamp(static_cast<int>(getNumber(*a, "leadMs", s.antiFlashLeadMs)), 50, 3000);
        s.antiFlashMinIntervalMs = std::clamp(static_cast<int>(getNumber(*a, "minIntervalMs", s.antiFlashMinIntervalMs)), 0, 3000);
        s.antiFlashBanner = getBool(*a, "banner", s.antiFlashBanner);
        s.antiFlashEdge = getBool(*a, "edge", s.antiFlashEdge);
        s.antiFlashPulse = getBool(*a, "pulse", s.antiFlashPulse);
        s.antiFlashScale = static_cast<float>(std::clamp(getNumber(*a, "scale", s.antiFlashScale), 0.5, 2.0));
    }

    if (const json::Value* r = getObject(root, "radar")) {
        s.style = std::clamp(static_cast<int>(getNumber(*r, "style", s.style)), 0, 1);
        s.radarSize = std::clamp(static_cast<int>(getNumber(*r, "size", s.radarSize)), 120, 800);
        s.rings = std::clamp(static_cast<int>(getNumber(*r, "rings", s.rings)), 0, 8);
        s.bgAlpha = std::clamp(static_cast<int>(getNumber(*r, "bgAlpha", s.bgAlpha)), 0, 255);
        s.ringAlpha = std::clamp(static_cast<int>(getNumber(*r, "ringAlpha", s.ringAlpha)), 0, 255);
        s.sweep = getBool(*r, "sweep", s.sweep);
        s.sweepSpeed = static_cast<float>(std::clamp(getNumber(*r, "sweepSpeed", s.sweepSpeed), 5.0, 360.0));
        s.ticks = getBool(*r, "ticks", s.ticks);
        s.labels = getBool(*r, "labels", s.labels);
        s.icons = getBool(*r, "icons", s.icons);
        s.iconStyle = std::clamp(static_cast<int>(getNumber(*r, "iconStyle", s.iconStyle)), 0, 1);
        s.iconScale = static_cast<float>(std::clamp(getNumber(*r, "iconScale", s.iconScale), 0.5, 2.0));
        s.indicatorWidth = static_cast<float>(std::clamp(getNumber(*r, "indicatorWidth", s.indicatorWidth), 0.5, 3.0));
        s.indicatorNeedle = getBool(*r, "indicatorNeedle", s.indicatorNeedle);
        s.heat = getBool(*r, "heat", s.heat);
        s.heatStrength = static_cast<float>(std::clamp(getNumber(*r, "heatStrength", s.heatStrength), 0.0, 1.5));
        s.invertLR = getBool(*r, "invertLR", s.invertLR);
        int rot = static_cast<int>(getNumber(*r, "rotateDeg", s.rotateDeg));
        s.rotateDeg = ((rot % 360) + 360) % 360;
        s.rotateDeg = (s.rotateDeg / 90) * 90;
    }

    if (const json::Value* c = getObject(root, "colors")) {
        getColor(*c, "footstep", s.colFootstep);
        getColor(*c, "gunshot", s.colGunshot);
        getColor(*c, "reload", s.colReload);
        getColor(*c, "impact", s.colImpact);
        getColor(*c, "unknown", s.colUnknown);
        if (const json::Value* ab = c->find("abilities");
            ab && ab->type == json::Value::Type::Array) {
            for (int i = 0; i < static_cast<int>(AbilityType::Count) &&
                            i < static_cast<int>(ab->array.size()); ++i) {
                const json::Value& row = ab->array[static_cast<size_t>(i)];
                if (row.type != json::Value::Type::Array) continue;
                for (int k = 0; k < 4 && k < static_cast<int>(row.array.size()); ++k) {
                    if (row.array[static_cast<size_t>(k)].type == json::Value::Type::Number) {
                        s.colAbilityType[i][k] = clamp01(row.array[static_cast<size_t>(k)].number);
                    }
                }
            }
        } else {
            // v1.0 settings had one shared ability colour; map it to Generic.
            float legacy[4] = { s.colAbilityType[static_cast<int>(AbilityType::Generic)][0], s.colAbilityType[static_cast<int>(AbilityType::Generic)][1],
                                s.colAbilityType[static_cast<int>(AbilityType::Generic)][2], s.colAbilityType[static_cast<int>(AbilityType::Generic)][3] };
            getColor(*c, "ability", legacy);
            for (int k = 0; k < 4; ++k) s.colAbilityType[static_cast<int>(AbilityType::Generic)][k] = legacy[k];
        }
        getColor(*c, "ring", s.colRing);
        getColor(*c, "accent", s.colAccent);
        getColor(*c, "antiFlash", s.colAntiFlash);
    }

    if (const json::Value* o = getObject(root, "overlay")) {
        s.overlayEnabled = getBool(*o, "enabled", s.overlayEnabled);
        s.clickThrough = getBool(*o, "clickThrough", s.clickThrough);
        s.monitor = std::max(0, static_cast<int>(getNumber(*o, "monitor", s.monitor)));
        s.corner = std::clamp(static_cast<int>(getNumber(*o, "corner", s.corner)), 0, 5);
        s.offsetX = static_cast<int>(std::clamp(getNumber(*o, "offsetX", s.offsetX), -4000.0, 4000.0));
        s.offsetY = static_cast<int>(std::clamp(getNumber(*o, "offsetY", s.offsetY), -4000.0, 4000.0));
        s.customX = static_cast<int>(getNumber(*o, "customX", s.customX));
        s.customY = static_cast<int>(getNumber(*o, "customY", s.customY));
        s.overlayFps = std::clamp(static_cast<int>(getNumber(*o, "fps", s.overlayFps)), 15, 144);
    }

    if (const json::Value* ui = getObject(root, "ui")) {
        s.demo = getBool(*ui, "demo", s.demo);
    }
}

bool readFile(const std::filesystem::path& path, std::string& out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::ostringstream ss;
    ss << file.rdbuf();
    if (!file.good() && !file.eof()) return false;
    out = ss.str();
    return true;
}

bool writeFileAtomic(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path tmp = path;
    tmp += L".tmp";
    {
        std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!file.good()) return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

std::string sanitizeName(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (std::isalnum(c) || c == ' ' || c == '-' || c == '_') {
            out.push_back(static_cast<char>(c));
        }
    }
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() > 48) out.resize(48);
    return out;
}

} // namespace

std::filesystem::path dataDir() {
    return appDataRoot();
}

std::filesystem::path settingsPath() {
    return dataDir() / L"settings.json";
}

std::filesystem::path presetsDir() {
    return dataDir() / L"presets";
}

bool load(Settings& settings, const std::filesystem::path& path) {
    std::string text;
    if (!readFile(path, text)) return false;
    try {
        json::Value root = json::parse(text);
        if (root.type != json::Value::Type::Object) return false;
        Settings loaded = settings;
        fromJson(root, loaded);
        settings = loaded;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool save(const Settings& settings, const std::filesystem::path& path) {
    try {
        return writeFileAtomic(path, json::serialize(toJson(settings)));
    } catch (const std::exception&) {
        return false;
    }
}

std::vector<std::string> listPresets() {
    std::vector<std::string> names;
    std::error_code ec;
    if (!std::filesystem::exists(presetsDir(), ec)) return names;
    for (const auto& entry : std::filesystem::directory_iterator(presetsDir(), ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() == L".json") {
            names.push_back(entry.path().stem().string());
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool loadPreset(Settings& settings, const std::string& name) {
    std::string safe = sanitizeName(name);
    if (safe.empty()) return false;
    return load(settings, presetsDir() / (safe + ".json"));
}

bool savePreset(const Settings& settings, const std::string& name) {
    std::string safe = sanitizeName(name);
    if (safe.empty()) return false;
    return save(settings, presetsDir() / (safe + ".json"));
}

bool deletePreset(const std::string& name) {
    std::string safe = sanitizeName(name);
    if (safe.empty()) return false;
    std::error_code ec;
    return std::filesystem::remove(presetsDir() / (safe + ".json"), ec);
}

} // namespace config
