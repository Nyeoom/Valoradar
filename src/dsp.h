#pragma once

#include "audio.h"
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

private:
    void analyzeFrame(const float* interleaved, const Settings& settings, double now);
    void synthesize(const Settings& settings, double now);
    void prune(double now, const Settings& settings);
    void decayHeat(double dt);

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
    std::array<float, kBandCount> bandDb_{};
    std::array<float, kBandCount> prevBandDb_{};
    std::array<float, kBandCount> baselineDb_{};
    std::array<double, kBandCount> lastOnset_{};
    std::array<float, kBandCount> bandAngle_{};
    std::array<bool, kBandCount> bandValid_{};
    std::array<float, kMaxChannels> channelAngle_{};
    std::array<bool, kMaxChannels> channelValid_{};

    RadarSnapshot snap_;
    double lastDemo_ = -10.0;
    double lastNow_ = 0.0;
    uint32_t demoSeed_ = 0x9e3779b9u;
};
