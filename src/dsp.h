#pragma once

#include "audio.h"
#include "classifier.h"
#include "common.h"

#include <array>
#include <vector>

class Fft {
public:
    explicit Fft(int n);

    int size() const { return n_; }
    void transform(float* re, float* im) const;

private:
    int n_ = 0;
    std::vector<int> reversed_;
    std::vector<float> cosTable_;
    std::vector<float> sinTable_;
};

class Analyzer {
public:
    Analyzer();

    void configure(int sampleRate, int channels, uint32_t channelMask);
    void setMode(ChannelMode mode);
    void reset();

    // Drains the ring, analyzes complete hops, ages indicators, and publishes
    // the snapshot. `demo` synthesizes events instead of reading audio.
    void process(SampleRing& ring, const Settings& settings, double now, bool demo);

    const RadarSnapshot& snapshot() const { return snap_; }

    // Fires the anti-flash warning immediately, as if a flash sound cue had
    // been detected at angleDeg (0 = front). Used by the "Test warning" button.
    void testAntiFlash(double now, float angleDeg);

private:
    struct AbilityChain {
        uint32_t id = 0;
        double start = 0.0;
        float angleDeg = 0.0f;
        AbilityType type = AbilityType::Generic;
        bool effectSeen = false;
    };

    struct DemoPending {
        bool active = false;
        double at = 0.0;
        uint32_t chainId = 0;
        float anchorAngle = 0.0f;
        float effectAngle = 0.0f;
        AbilityType type = AbilityType::Generic;
    };

    // An onset is classified one or two hops later, once more of the transient
    // sits inside the analysis window. Early windowing smears the spectrum and
    // would otherwise turn every sharp cue into a broadband gunshot.
    struct PendingOnset {
        bool active = false;
        int hopsLeft = 0;
        SoundEvent event;
        // Energy-weighted circular accumulation of the cue's direction across
        // the onset frame and the two deferred frames. DirX/DirY are sin/cos
        // sums, dirWeight the total energy that voted.
        float dirX = 0.0f;
        float dirY = 0.0f;
        float dirWeight = 0.0f;
        // Maximum positive flux (frame-to-frame level jump) seen during the
        // pending window, per band. A true impulsive onset has huge flux in
        // multiple bands; sustained cues have modest flux.
        std::array<float, kBandCount> peakFlux{};
    };

    // Energy-weighted direction of the currently active bands for this frame
    // (enabled bands above the gate within 25 dB of the loudest band).
    // Multichannel: per-channel power vectors summed over the spectrum; stereo:
    // (R-L)/(R+L) on left/right amplitudes summed over those bands.
    // Rotation/inversion are applied.
    bool estimateDirection(const Settings& settings, float& outAngleDeg, float& outWeight) const;

    // Normalised band-energy shares of the current frame. Returns false when
    // the frame carries no usable energy. Used both to seed an event's profile
    // and to match live frames to the indicator they belong to.
    bool bandProfile(std::array<float, kBandCount>& out) const;

    // Keeps each audible indicator's measured bearing locked to the live mix,
    // so turning the camera slides the indicator instead of leaving it printed
    // at the old angle. Only the newest matching event is steered per frame.
    void trackLiveDirection(const Settings& settings, float frameDirAngle,
                            bool hasFrameDir, bool freshOnset);

    // Eases every event's rendered bearing toward its measured bearing along
    // the shortest arc, at control-loop rate, for a continuous glide.
    void advanceGlides(double dt);

    void analyzeFrame(const float* interleaved, const Settings& settings, double now);
    void synthesize(const Settings& settings, double now);
    void prune(double now, const Settings& settings);
    void decayHeat(double dt);
    Features frameFeatures() const;
    void finalizePendingOnset(const Settings& settings, double now);
    void handleEvent(SoundEvent e, const Settings& settings, double now);

    void triggerAntiFlash(float displayAngle, float checkAngle, double now, const Settings& settings);
    bool isFlashLike(AbilityType type, const Settings& settings) const;
    bool spawnOrMerge(const SoundEvent& raw, const Settings& settings, double now);
    SoundEvent* findAnchor(uint32_t chainId);
    void refreshAnchor(AbilityChain& chain, const SoundEvent& cue, const Settings& settings, double now);
    void pruneChains(double now, const Settings& settings);
    void publishAntiFlash(double now);
    void spawnDemoEvent(const SoundEvent& raw, const Settings& settings, double now);
    void updateDemoPending(const Settings& settings, double now);

    int sampleRate_ = 48000;
    int channels_ = 2;
    uint32_t channelMask_ = 0;
    ChannelMode mode_ = ChannelMode::Auto;
    bool multi_ = false;

    Fft fft_;
    std::vector<float> window_;
    std::vector<float> pending_;
    size_t pendingFrames_ = 0;

    std::array<std::array<float, 1024>, kMaxChannels> power_{};
    std::array<std::array<float, kBandCount>, kMaxChannels> bandChannelPower_{};
    std::array<float, kBandCount> bandDb_{};
    std::array<float, kBandCount> bandBins_{};
    std::array<float, kBandCount> prevBandDb_{};
    std::array<float, kBandCount> baselineDb_{};
    std::array<double, kBandCount> lastOnset_{};
    std::array<float, kBandCount> bandAngle_{};
    std::array<bool, kBandCount> bandValid_{};
    std::array<float, kMaxChannels> channelAngle_{};
    std::array<bool, kMaxChannels> channelValid_{};
    std::array<float, kBandCount> onsetFlux_{};  // flux captured at onset detection time

    PendingOnset pendingOnset_;

    // Gunshot origin tracking (bullet whiz / impact suppression).
    double lastGunshotTime_ = -10.0;
    float lastGunshotAngle_ = 0.0f;
    bool lastGunshotValid_ = false;

    // Ability origin chains (thrower anchor).
    std::vector<AbilityChain> chains_;
    uint32_t nextChainId_ = 1;
    uint64_t nextEventId_ = 1;

    // Anti-flash warning state.
    AntiFlashState antiFlash_;
    double antiFlashSeqTime_ = -10.0;

    RadarSnapshot snap_;
    Settings lastSettings_;
    bool hasSettings_ = false;
    double lastDemo_ = -10.0;
    double lastNow_ = 0.0;
    uint32_t demoSeed_ = 0x9e3779b9u;
    int demoStep_ = 0;
    float demoYaw_ = 0.0f;
    DemoPending demoPending_;
};
