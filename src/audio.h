#pragma once

#include "common.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Single-producer / single-consumer ring of interleaved float samples.
class SampleRing {
public:
    void reset(size_t capacitySamples);
    size_t write(const float* src, size_t count);
    size_t read(float* dst, size_t count);
    size_t available() const;
    // Drops everything currently buffered; used while demo mode ignores audio.
    size_t discard();
    uint64_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    std::vector<float> buffer_;
    size_t mask_ = 0;
    std::atomic<uint64_t> write_{ 0 };
    std::atomic<uint64_t> read_{ 0 };
    std::atomic<uint64_t> dropped_{ 0 };
};

class AudioCapture {
public:
    AudioCapture() = default;
    ~AudioCapture();

    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    static std::vector<DeviceInfo> enumerate();

    bool start(const std::string& deviceId, std::string& error);
    void stop();

    bool running() const { return running_.load(std::memory_order_acquire); }
    int sampleRate() const { return sampleRate_; }
    int channels() const { return channels_; }
    uint32_t channelMask() const { return channelMask_; }
    std::string deviceName() const;
    SampleRing& ring() { return ring_; }

private:
    void threadMain(std::string deviceId);
    void publishReady(bool ok, const std::string& error);

    std::thread thread_;
    std::atomic<bool> stop_{ false };
    std::atomic<bool> running_{ false };

    mutable std::mutex initMutex_;
    std::condition_variable initCv_;
    bool ready_ = false;
    std::string error_;
    std::string deviceName_;
    int sampleRate_ = 0;
    int channels_ = 0;
    uint32_t channelMask_ = 0;

    SampleRing ring_;
};
