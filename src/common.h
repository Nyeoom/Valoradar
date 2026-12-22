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
    Impact,     // bullet whiz / landing crack, hidden by default
    Unknown,
    Count
};

// Ability subclasses identified from the sound signature of the cue.
enum class AbilityType : int {
    Flash = 0,
    Blind,
    Pull,
    Smoke,
    Molly,
    Concuss,
    Reveal,
    Heal,
    Barrier,
    Slow,
    Mobility,
    Generic,
    Count
};

inline const char* soundClassName(SoundClass c) {
    switch (c) {
        case SoundClass::Footstep: return "Footstep";
        case SoundClass::Gunshot:  return "Gunshot";
        case SoundClass::Reload:   return "Reload";
        case SoundClass::Ability:  return "Ability";
        case SoundClass::Impact:   return "Bullet whiz / impact";
        default:                   return "Unknown";
    }
}

inline const char* soundClassLetter(SoundClass c) {
    switch (c) {
        case SoundClass::Footstep: return "F";
        case SoundClass::Gunshot:  return "G";
        case SoundClass::Reload:   return "R";
        case SoundClass::Ability:  return "A";
        case SoundClass::Impact:   return "I";
        default:                   return "?";
    }
}

inline const char* abilityTypeName(AbilityType a) {
    switch (a) {
        case AbilityType::Flash:    return "Flash";
        case AbilityType::Blind:    return "Blind";
        case AbilityType::Pull:     return "Pull";
        case AbilityType::Smoke:    return "Smoke";
        case AbilityType::Molly:    return "Molly / fire";
        case AbilityType::Concuss:  return "Concuss";
        case AbilityType::Reveal:   return "Reveal";
        case AbilityType::Heal:     return "Heal";
        case AbilityType::Barrier:  return "Barrier";
        case AbilityType::Slow:     return "Slow";
        case AbilityType::Mobility: return "Mobility";
        default:                    return "Generic ability";
    }
}

struct SoundEvent {
    uint64_t id = 0;              // stable per-indicator identity (live bearing tracking)
    float angleDeg = 0.0f;        // 0 = front, 90 = right, 180 = back, 270 = left
    float glideAngleDeg = 0.0f;   // rendered bearing; eases toward angleDeg so turns glide
    float uncertaintyDeg = 3.0f;  // half-width of the rendered block (measured spread)
    float intensity = 0.0f;       // 0..1, drives size and opacity
    float loudnessDb = -90.0f;
    // Normalised band-energy profile captured at the onset. Live frames are
    // matched against it so only the sound that is still playing steers this
    // indicator when the player turns (0 = synthetic/demo event, never matched).
    std::array<float, kBandCount> profile{};
    SoundClass cls = SoundClass::Unknown;
    AbilityType ability = AbilityType::Generic;
    bool castAnchor = false;      // ability origin (thrower) anchor, not the effect location
    bool abilityEffect = false;   // at least one effect cue was merged into this anchor
    uint32_t chainId = 0;         // ability cast chain identifier (0 = none)
    double born = 0.0;            // seconds on the app clock
    bool stereo = false;          // true when front/back could not be resolved
};

struct AntiFlashState {
    bool active = false;
    float angleDeg = 0.0f;        // direction of the flash source (warning arrow)
    float checkAngleDeg = 0.0f;   // direction tested against the screen cone
    double start = 0.0;
    double until = 0.0;
    uint32_t seq = 0;             // increments every time a warning (re)triggers
};

struct RadarSnapshot {
    std::vector<SoundEvent> events;
    AntiFlashState antiFlash;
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
    // Demo only: the simulated camera has turned this many degrees to the
    // right, so world bearing = event bearing + cameraYawDeg. Live bearings are
    // already relative to the listener, so this stays 0 outside demo mode.
    float cameraYawDeg = 0.0f;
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
    // Footstep, Gunshot, Reload, Ability, Impact (off), Unknown
    bool classEnabled[static_cast<int>(SoundClass::Count)] = { true, true, true, true, false, true };
    // Flash, Blind, Pull, Smoke (off), Molly, Concuss, Reveal, Heal, Barrier, Slow, Mobility, Generic
    bool abilityEnabled[static_cast<int>(AbilityType::Count)] = {
        true, true, true, false, true, true, true, true, true, true, true, true
    };

    // Gunshot origin: point at the shooter's muzzle, not at the whiz / landing crack.
    bool gunshotShooterOnly = true;
    int gunshotDirBandMax = 2;     // bands 0..N feed the muzzle direction (0..4)
    float impactSuppressMs = 450.0f;

    // Ability origin: the first cue anchors the thrower; later effect cues merge into it.
    bool abilityThrowerAnchor = true;
    bool abilitySuppressEffects = true;
    float abilityChainMs = 900.0f;

    // Anti-flash warning fired from the sound cue, only when the flash is in the front cone.
    bool antiFlashEnabled = true;
    bool antiFlashIncludeBlind = true;
    bool antiFlashTriggerOnCast = true;
    bool antiFlashRequireFront = true;
    float antiFlashConeDeg = 75.0f;
    int antiFlashLeadMs = 450;
    int antiFlashMinIntervalMs = 200;
    bool antiFlashBanner = true;
    bool antiFlashEdge = true;
    bool antiFlashPulse = true;
    float antiFlashScale = 1.0f;

    int style = 1;             // 0 = disc, 1 = crosshair compass (transparent)
    int radarSize = 300;
    int rings = 1;
    int bgAlpha = 0;           // disc style only; compass style is always transparent
    int ringAlpha = 90;
    bool sweep = false;
    float sweepSpeed = 80.0f;
    bool ticks = false;
    bool labels = false;
    bool icons = true;         // draw the sound icon on each indicator
    int iconStyle = 0;         // 0 = coloured badge + dark glyph, 1 = glyph only
    float iconScale = 1.0f;
    float indicatorWidth = 1.0f;   // scales the rendered block width; 1.0 = pinpoint default
    bool indicatorNeedle = true;   // bright centre needle + rim arrow at the exact angle
    bool heat = false;
    float heatStrength = 0.55f;
    bool invertLR = false;
    int rotateDeg = 0;

    float colFootstep[4] = { 0.36f, 0.86f, 1.00f, 1.0f };
    float colGunshot[4]  = { 1.00f, 0.33f, 0.30f, 1.0f };
    float colReload[4]   = { 1.00f, 0.78f, 0.26f, 1.0f };
    float colImpact[4]   = { 0.95f, 0.55f, 0.45f, 1.0f };
    float colUnknown[4]  = { 0.75f, 0.78f, 0.84f, 1.0f };
    float colAbilityType[static_cast<int>(AbilityType::Count)][4] = {
        { 1.00f, 0.88f, 0.30f, 1.0f }, // Flash
        { 0.80f, 0.42f, 1.00f, 1.0f }, // Blind
        { 0.48f, 0.42f, 1.00f, 1.0f }, // Pull
        { 0.62f, 0.67f, 0.72f, 1.0f }, // Smoke
        { 1.00f, 0.48f, 0.16f, 1.0f }, // Molly
        { 0.30f, 0.78f, 1.00f, 1.0f }, // Concuss
        { 0.22f, 0.92f, 0.82f, 1.0f }, // Reveal
        { 0.34f, 0.92f, 0.46f, 1.0f }, // Heal
        { 0.42f, 0.70f, 1.00f, 1.0f }, // Barrier
        { 0.66f, 0.90f, 1.00f, 1.0f }, // Slow
        { 1.00f, 0.44f, 0.74f, 1.0f }, // Mobility
        { 0.72f, 0.46f, 1.00f, 1.0f }, // Generic
    };
    float colRing[4]     = { 0.85f, 0.90f, 1.00f, 0.60f };
    float colAccent[4]   = { 1.00f, 0.28f, 0.34f, 1.0f };
    float colAntiFlash[4] = { 1.00f, 0.72f, 0.16f, 1.0f };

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

inline bool eventVisible(const Settings& s, SoundClass cls, AbilityType ability) {
    if (!s.classEnabled[static_cast<int>(cls)]) return false;
    if (cls == SoundClass::Ability && !s.abilityEnabled[static_cast<int>(ability)]) return false;
    return true;
}

Settings defaultSettings();
