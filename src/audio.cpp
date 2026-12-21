#include "audio.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>

namespace {

const PROPERTYKEY kFriendlyName = {
    { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } },
    14
};

std::string narrow(const wchar_t* text) {
    if (!text) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), len);
    return out;
}

std::string hrText(const char* what, HRESULT hr) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s (0x%08lX)", what, static_cast<unsigned long>(hr));
    return buf;
}

std::string friendlyName(IMMDevice* device) {
    IPropertyStore* store = nullptr;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &store)) || !store) return {};
    PROPVARIANT var;
    PropVariantInit(&var);
    std::string name;
    if (SUCCEEDED(store->GetValue(kFriendlyName, &var)) && var.vt == VT_LPWSTR) {
        name = narrow(var.pwszVal);
    }
    PropVariantClear(&var);
    store->Release();
    return name;
}

struct FormatInfo {
    int sampleRate = 0;
    int channels = 0;
    int bits = 0;
    bool isFloat = false;
    uint32_t channelMask = 0;
};

FormatInfo describe(const WAVEFORMATEX* wfx) {
    FormatInfo info;
    info.sampleRate = static_cast<int>(wfx->nSamplesPerSec);
    info.channels = wfx->nChannels;
    info.bits = wfx->wBitsPerSample;
    info.isFloat = (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wfx->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        info.isFloat = IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        info.channelMask = ext->dwChannelMask;
    }
    return info;
}

} // namespace

void SampleRing::reset(size_t capacitySamples) {
    size_t cap = 1;
    while (cap < capacitySamples) cap <<= 1;
    buffer_.assign(cap, 0.0f);
    mask_ = cap - 1;
    write_.store(0, std::memory_order_relaxed);
    read_.store(0, std::memory_order_relaxed);
    dropped_.store(0, std::memory_order_relaxed);
}

size_t SampleRing::write(const float* src, size_t count) {
    const size_t cap = mask_ + 1;
    if (count > cap) count = cap;
    const uint64_t w = write_.load(std::memory_order_relaxed);
    const uint64_t r = read_.load(std::memory_order_acquire);
    const size_t used = static_cast<size_t>(w - r);
    if (used + count > cap) {
        dropped_.fetch_add(count, std::memory_order_relaxed);
        return 0;
    }
    size_t pos = static_cast<size_t>(w) & mask_;
    size_t first = std::min(count, cap - pos);
    std::memcpy(buffer_.data() + pos, src, first * sizeof(float));
    if (count > first) {
        std::memcpy(buffer_.data(), src + first, (count - first) * sizeof(float));
    }
    write_.store(w + count, std::memory_order_release);
    return count;
}

size_t SampleRing::read(float* dst, size_t count) {
    const uint64_t r = read_.load(std::memory_order_relaxed);
    const uint64_t w = write_.load(std::memory_order_acquire);
    const size_t used = static_cast<size_t>(w - r);
    if (count > used) count = used;
    if (count == 0) return 0;
    const size_t cap = mask_ + 1;
    size_t pos = static_cast<size_t>(r) & mask_;
    size_t first = std::min(count, cap - pos);
    std::memcpy(dst, buffer_.data() + pos, first * sizeof(float));
    if (count > first) {
        std::memcpy(dst + first, buffer_.data(), (count - first) * sizeof(float));
    }
    read_.store(r + count, std::memory_order_release);
    return count;
}

size_t SampleRing::available() const {
    const uint64_t w = write_.load(std::memory_order_acquire);
    const uint64_t r = read_.load(std::memory_order_acquire);
    return static_cast<size_t>(w - r);
}

size_t SampleRing::discard() {
    const uint64_t w = write_.load(std::memory_order_acquire);
    const uint64_t r = read_.load(std::memory_order_relaxed);
    const size_t used = static_cast<size_t>(w - r);
    if (used > 0) read_.store(w, std::memory_order_release);
    return used;
}

std::vector<DeviceInfo> AudioCapture::enumerate() {
    std::vector<DeviceInfo> devices;
    devices.push_back({ "", "System default output" });

    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool uninit = SUCCEEDED(co);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDeviceCollection* collection = nullptr;
    IMMDevice* defaultDevice = nullptr;
    std::string defaultId;

    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator),
                                   reinterpret_cast<void**>(&enumerator)))) {
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &defaultDevice)) && defaultDevice) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(defaultDevice->GetId(&id)) && id) {
                defaultId = narrow(id);
                CoTaskMemFree(id);
            }
        }
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) && collection) {
            UINT count = 0;
            collection->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* device = nullptr;
                if (FAILED(collection->Item(i, &device)) || !device) continue;
                LPWSTR id = nullptr;
                if (SUCCEEDED(device->GetId(&id)) && id) {
                    DeviceInfo info;
                    info.id = narrow(id);
                    CoTaskMemFree(id);
                    info.name = friendlyName(device);
                    if (info.name.empty()) info.name = "Audio device " + std::to_string(i + 1);
                    if (info.id == defaultId) info.name += "  (default)";
                    devices.push_back(std::move(info));
                }
                device->Release();
            }
            collection->Release();
        }
        enumerator->Release();
    }
    if (defaultDevice) defaultDevice->Release();
    if (uninit) CoUninitialize();
    return devices;
}

AudioCapture::~AudioCapture() {
    stop();
}

void AudioCapture::publishReady(bool ok, const std::string& error) {
    {
        std::lock_guard<std::mutex> lock(initMutex_);
        running_.store(ok, std::memory_order_release);
        error_ = error;
        ready_ = true;
    }
    initCv_.notify_all();
}

bool AudioCapture::start(const std::string& deviceId, std::string& error) {
    stop();
    {
        std::lock_guard<std::mutex> lock(initMutex_);
        ready_ = false;
        error_.clear();
        deviceName_.clear();
        sampleRate_ = 0;
        channels_ = 0;
        channelMask_ = 0;
    }
    stop_.store(false, std::memory_order_release);
    thread_ = std::thread(&AudioCapture::threadMain, this, deviceId);

    std::unique_lock<std::mutex> lock(initMutex_);
    if (!initCv_.wait_for(lock, std::chrono::seconds(5), [this] { return ready_; })) {
        lock.unlock();
        stop_.store(true, std::memory_order_release);
        if (thread_.joinable()) thread_.join();
        running_.store(false, std::memory_order_release);
        error = "audio device did not initialize within 5 seconds";
        return false;
    }
    if (!running_.load(std::memory_order_acquire)) {
        error = error_.empty() ? "audio capture failed to start" : error_;
        lock.unlock();
        if (thread_.joinable()) thread_.join();
        return false;
    }
    return true;
}

void AudioCapture::stop() {
    stop_.store(true, std::memory_order_release);
    if (thread_.joinable()) thread_.join();
    running_.store(false, std::memory_order_release);
}

std::string AudioCapture::deviceName() const {
    std::lock_guard<std::mutex> lock(initMutex_);
    return deviceName_;
}

void AudioCapture::threadMain(std::string deviceId) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool uninit = SUCCEEDED(co);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioCaptureClient* capture = nullptr;
    WAVEFORMATEX* mix = nullptr;
    HANDLE event = nullptr;

    std::string error;
    bool eventDriven = true;
    FormatInfo format;

    do {
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator),
                                      reinterpret_cast<void**>(&enumerator));
        if (FAILED(hr)) {
            error = hrText("CoCreateInstance(MMDeviceEnumerator) failed", hr);
            break;
        }

        if (!deviceId.empty()) {
            std::wstring wide = widen(deviceId);
            hr = enumerator->GetDevice(wide.c_str(), &device);
        } else {
            hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        }
        if (FAILED(hr) || !device) {
            error = hrText("could not open render device", hr);
            break;
        }

        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        if (FAILED(hr) || !client) {
            error = hrText("IAudioClient activation failed", hr);
            break;
        }

        hr = client->GetMixFormat(&mix);
        if (FAILED(hr) || !mix) {
            error = hrText("GetMixFormat failed", hr);
            break;
        }
        format = describe(mix);
        if (format.channels < 1 || format.channels > kMaxChannels) {
            error = "unsupported channel count from mix format";
            break;
        }
        const bool supportedFormat =
            (format.isFloat && (format.bits == 32 || format.bits == 64)) ||
            (!format.isFloat && (format.bits == 16 || format.bits == 24 || format.bits == 32));
        if (!supportedFormat) {
            error = "unsupported sample format (need float32/64 or PCM16/24/32)";
            break;
        }

        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event) {
            error = "could not create capture event";
            break;
        }

        DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, mix, nullptr);
        if (FAILED(hr)) {
            // Some drivers refuse event-driven loopback; polling still works.
            eventDriven = false;
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 0, 0, mix, nullptr);
            if (FAILED(hr)) {
                error = hrText("IAudioClient::Initialize failed", hr);
                break;
            }
        } else {
            hr = client->SetEventHandle(event);
            if (FAILED(hr)) {
                eventDriven = false;
                client->Release();
                client = nullptr;
                hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                      reinterpret_cast<void**>(&client));
                if (FAILED(hr) || !client) {
                    error = hrText("IAudioClient reactivation failed", hr);
                    break;
                }
                hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 0, 0, mix, nullptr);
                if (FAILED(hr)) {
                    error = hrText("IAudioClient::Initialize (polling) failed", hr);
                    break;
                }
            }
        }

        hr = client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture));
        if (FAILED(hr) || !capture) {
            error = hrText("IAudioCaptureClient unavailable", hr);
            break;
        }

        ring_.reset(static_cast<size_t>(format.sampleRate) * static_cast<size_t>(format.channels) * 2);

        {
            std::lock_guard<std::mutex> lock(initMutex_);
            sampleRate_ = format.sampleRate;
            channels_ = format.channels;
            channelMask_ = format.channelMask;
            deviceName_ = friendlyName(device);
            if (deviceName_.empty()) deviceName_ = "Render device";
        }

        hr = client->Start();
        if (FAILED(hr)) {
            error = hrText("IAudioClient::Start failed", hr);
            break;
        }
    } while (false);

    if (!error.empty()) {
        if (client && eventDriven) client->Stop();
        if (capture) capture->Release();
        if (client) client->Release();
        if (mix) CoTaskMemFree(mix);
        if (device) device->Release();
        if (enumerator) enumerator->Release();
        if (event) CloseHandle(event);
        publishReady(false, error);
        if (uninit) CoUninitialize();
        return;
    }

    publishReady(true, {});

    const int channels = format.channels;
    std::vector<float> converted;
    std::vector<float> silence;

    while (!stop_.load(std::memory_order_acquire)) {
        if (eventDriven) {
            DWORD wait = WaitForSingleObject(event, 200);
            if (wait != WAIT_OBJECT_0) continue;
        } else {
            Sleep(8);
        }

        UINT32 packet = 0;
        while (!stop_.load(std::memory_order_acquire) &&
               SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            HRESULT hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
            if (FAILED(hr)) {
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                    stop_.store(true, std::memory_order_release);
                }
                break;
            }
            if (frames > 0) {
                const size_t samples = static_cast<size_t>(frames) * static_cast<size_t>(channels);
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    silence.assign(samples, 0.0f);
                    ring_.write(silence.data(), samples);
                } else if (format.isFloat && format.bits == 32) {
                    ring_.write(reinterpret_cast<const float*>(data), samples);
                } else {
                    converted.resize(samples);
                    if (!format.isFloat && format.bits == 16) {
                        const auto* src = reinterpret_cast<const int16_t*>(data);
                        for (size_t i = 0; i < samples; ++i) converted[i] = src[i] / 32768.0f;
                    } else if (!format.isFloat && format.bits == 24) {
                        for (size_t i = 0; i < samples; ++i) {
                            int32_t v = data[i * 3] | (data[i * 3 + 1] << 8) | (data[i * 3 + 2] << 16);
                            if (v & 0x800000) v |= ~0xFFFFFF;
                            converted[i] = static_cast<float>(v) / 8388608.0f;
                        }
                    } else if (!format.isFloat && format.bits == 32) {
                        const auto* src = reinterpret_cast<const int32_t*>(data);
                        for (size_t i = 0; i < samples; ++i) converted[i] = static_cast<float>(src[i] / 2147483648.0);
                    } else {
                        const auto* src = reinterpret_cast<const double*>(data);
                        for (size_t i = 0; i < samples; ++i) converted[i] = static_cast<float>(src[i]);
                    }
                    ring_.write(converted.data(), samples);
                }
            }
            capture->ReleaseBuffer(frames);
        }
    }

    client->Stop();
    if (capture) capture->Release();
    if (client) client->Release();
    if (mix) CoTaskMemFree(mix);
    if (device) device->Release();
    if (enumerator) enumerator->Release();
    if (event) CloseHandle(event);
    running_.store(false, std::memory_order_release);
    if (uninit) CoUninitialize();
}
