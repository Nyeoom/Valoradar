#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

constexpr int kBandCount = 6;
constexpr int kHeatBins = 36;
constexpr int kSpectrumBins = 64;
constexpr int kMaxChannels = 8;

enum class ChannelMode : int { Auto = 0, Stereo = 1, Multichannel = 2 };

enum class SoundClass : int {
    Footstep = 0,
    Gunshot,
    Reload,
    Ability,
    Unknown,
    Count
};

inline const char* soundClassName(SoundClass c) {
    switch (c) {
        case SoundClass::Footstep: return "Footstep";
        case SoundClass::Gunshot:  return "Gunshot";
        case SoundClass::Reload:   return "Reload";
        case SoundClass::Ability:  return "Ability";
        default:                   return "Unknown";
    }
}

inline const char* soundClassLetter(SoundClass c) {
    switch (c) {
        case SoundClass::Footstep: return "F";
        case SoundClass::Gunshot:  return "G";
        case SoundClass::Reload:   return "R";
        case SoundClass::Ability:  return "A";
        default:                   return "?";
    }
}

struct SoundEvent {
    float angleDeg = 0.0f;        // 0 = front, 90 = right, 180 = back, 270 = left
    float uncertaintyDeg = 12.0f; // half-width of the rendered wedge
    float intensity = 0.0f;       // 0..1, drives size and opacity
    float loudnessDb = -90.0f;
    SoundClass cls = SoundClass::Unknown;
    double born = 0.0;            // seconds on the app clock
    bool stereo = false;          // true when front/back could not be resolved
};

struct RadarSnapshot {
    std::vector<SoundEvent> events;
    std::array<float, kHeatBins> heat{};
    std::array<float, kBandCount> bandLevel{};
    std::array<float, kMaxChannels> channelLevel{};
    std::array<float, kSpectrumBins> spectrum{};
    float peakDb = -90.0f;
    uint64_t totalEvents = 0;
    int sampleRate = 0;
    int channels = 0;
    bool multichannel = false;
    bool captureActive = false;
};

struct DeviceInfo {
    std::string id;
    std::string name;
};

struct Settings {
    std::string deviceId;
    ChannelMode mode = ChannelMode::Auto;
    float masterGain = 1.0f;

    float sensitivity = 1.0f;
    float noiseGateDb = -55.0f;
    float mergeMs = 70.0f;
    float lifetime = 1.4f;
    int maxEvents = 12;
    bool classify = true;
    bool bandEnabled[kBandCount] = { true, true, true, true, true, true };
    float bandGain[kBandCount] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    bool classEnabled[static_cast<int>(SoundClass::Count)] = { true, true, true, true, true };

    int style = 1;             // 0 = disc, 1 = crosshair compass (transparent)
    int radarSize = 300;
    int rings = 1;
    int bgAlpha = 0;           // disc style only; compass style is always transparent
    int ringAlpha = 90;
    bool sweep = false;
    float sweepSpeed = 80.0f;
    bool ticks = false;
    bool labels = false;
    bool heat = false;
    float heatStrength = 0.55f;
    bool invertLR = false;
    int rotateDeg = 0;

    float colFootstep[4] = { 0.36f, 0.86f, 1.00f, 1.0f };
    float colGunshot[4]  = { 1.00f, 0.33f, 0.30f, 1.0f };
    float colReload[4]   = { 1.00f, 0.78f, 0.26f, 1.0f };
    float colAbility[4]  = { 0.72f, 0.46f, 1.00f, 1.0f };
    float colUnknown[4]  = { 0.75f, 0.78f, 0.84f, 1.0f };
    float colRing[4]     = { 0.85f, 0.90f, 1.00f, 0.60f };
    float colAccent[4]   = { 1.00f, 0.28f, 0.34f, 1.0f };

    bool overlayEnabled = true;
    bool clickThrough = true;
    int monitor = 0;
    int corner = 5;            // 0 TL, 1 TR, 2 BL, 3 BR, 4 custom, 5 crosshair center
    int offsetX = 0;
    int offsetY = 0;
    int customX = -1;
    int customY = -1;
    int overlayFps = 60;

    bool demo = false;
    bool autoStart = true;
};

Settings defaultSettings();
