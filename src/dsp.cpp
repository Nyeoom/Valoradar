#include "dsp.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <windows.h>
#include <mmreg.h>

namespace {

constexpr int kFftSize = 2048;
constexpr int kHop = 512;
constexpr int kHalf = kFftSize / 2;
constexpr double kPi = 3.14159265358979323846;

// Band edges in Hz; six bands need seven edges.
constexpr float kBandEdges[kBandCount + 1] = { 20.0f, 120.0f, 400.0f, 1500.0f, 4000.0f, 10000.0f, 20000.0f };

float clampf(float v, float lo, float hi) {
    return std::clamp(v, lo, hi);
}

float normDeg(float deg) {
    float a = std::fmod(deg, 360.0f);
    if (a < 0.0f) a += 360.0f;
    return a;
}

float angleDelta(float a, float b) {
    float d = std::fabs(normDeg(a) - normDeg(b));
    return d > 180.0f ? 360.0f - d : d;
}

// Signed shortest-arc difference from `from` to `to`, in (-180, 180].
float signedAngleDelta(float to, float from) {
    float d = normDeg(to - from);
    if (d > 180.0f) d -= 360.0f;
    return d;
}

// Time constant of the rendered bearing glide. Short enough to feel locked to
// the crosshair, long enough that a hop-rate update never reads as a reprint.
constexpr float kGlideTau = 0.055f;

// Circular mean of the band directions up to maxBand, weighted by each
// band's total linear energy (per-bin power times the number of bins so wide
// bands count in proportion to the energy they actually carry). Bands without
// a valid direction (mono, LFE, or no geometry) are skipped so silent bands
// cannot pull the result toward front.
bool averageBandAngle(const std::array<float, kBandCount>& angles,
                      const std::array<bool, kBandCount>& valid,
                      const std::array<float, kBandCount>& levelsDb,
                      const std::array<float, kBandCount>& bins, int maxBand,
                      float& outDeg) {
    float sx = 0.0f;
    float sy = 0.0f;
    float weightSum = 0.0f;
    for (int b = 0; b <= maxBand && b < kBandCount; ++b) {
        if (!valid[static_cast<size_t>(b)]) continue;
        const float db = clampf(levelsDb[static_cast<size_t>(b)], -100.0f, 60.0f);
        const float w = std::pow(10.0f, db / 10.0f) * std::max(1.0f, bins[static_cast<size_t>(b)]);
        if (!(w > 1e-11f)) continue;
        float rad = angles[static_cast<size_t>(b)] * static_cast<float>(kPi) / 180.0f;
        sx += std::sin(rad) * w;
        sy += std::cos(rad) * w;
        weightSum += w;
    }
    if (weightSum <= 1e-11f) return false;
    if (std::fabs(sx) < weightSum * 1e-4f && std::fabs(sy) < weightSum * 1e-4f) return false;
    outDeg = normDeg(std::atan2(sx, sy) * 180.0f / static_cast<float>(kPi));
    return true;
}

float speakerAngle(uint32_t flag) {
    switch (flag) {
        case SPEAKER_FRONT_LEFT: return 315.0f;
        case SPEAKER_FRONT_RIGHT: return 45.0f;
        case SPEAKER_FRONT_CENTER: return 0.0f;
        case SPEAKER_LOW_FREQUENCY: return -1.0f;
        case SPEAKER_BACK_LEFT: return 225.0f;
        case SPEAKER_BACK_RIGHT: return 135.0f;
        case SPEAKER_FRONT_LEFT_OF_CENTER: return 300.0f;
        case SPEAKER_FRONT_RIGHT_OF_CENTER: return 60.0f;
        case SPEAKER_BACK_CENTER: return 180.0f;
        case SPEAKER_SIDE_LEFT: return 270.0f;
        case SPEAKER_SIDE_RIGHT: return 90.0f;
        default: return -1.0f;
    }
}

void buildChannelMap(int channels, uint32_t mask, std::array<float, kMaxChannels>& angles,
                     std::array<bool, kMaxChannels>& valid) {
    angles.fill(0.0f);
    valid.fill(false);

    if (mask != 0) {
        int ch = 0;
        for (int bit = 0; bit < 32 && ch < channels; ++bit) {
            uint32_t flag = 1u << bit;
            if (!(mask & flag)) continue;
            float angle = speakerAngle(flag);
            if (angle >= 0.0f) {
                angles[ch] = angle;
                valid[ch] = true;
            }
            ++ch;
        }
        return;
    }

    // No channel mask: assume the standard WASAPI speaker order for the count.
    if (channels == 1) {
        angles[0] = 0.0f;
        valid[0] = true;
    } else if (channels == 2) {
        angles[0] = 315.0f;
        angles[1] = 45.0f;
        valid[0] = valid[1] = true;
    } else if (channels == 4) {
        const float a[4] = { 315.0f, 45.0f, 225.0f, 135.0f };
        for (int i = 0; i < 4; ++i) { angles[i] = a[i]; valid[i] = true; }
    } else if (channels == 6) {
        const float a[6] = { 315.0f, 45.0f, 0.0f, -1.0f, 225.0f, 135.0f };
        for (int i = 0; i < 6; ++i) { angles[i] = a[i]; valid[i] = a[i] >= 0.0f; }
    } else if (channels == 8) {
        const float a[8] = { 315.0f, 45.0f, 0.0f, -1.0f, 225.0f, 135.0f, 270.0f, 90.0f };
        for (int i = 0; i < 8; ++i) { angles[i] = a[i]; valid[i] = a[i] >= 0.0f; }
    }
}

} // namespace

Fft::Fft(int n) : n_(n) {
    reversed_.resize(static_cast<size_t>(n_));
    int bits = 0;
    while ((1 << bits) < n_) ++bits;
    for (int i = 0; i < n_; ++i) {
        int r = 0;
        for (int b = 0; b < bits; ++b) {
            if (i & (1 << b)) r |= 1 << (bits - 1 - b);
        }
        reversed_[static_cast<size_t>(i)] = r;
    }
    cosTable_.resize(static_cast<size_t>(n_ / 2));
    sinTable_.resize(static_cast<size_t>(n_ / 2));
    for (int i = 0; i < n_ / 2; ++i) {
        double phase = 2.0 * kPi * static_cast<double>(i) / static_cast<double>(n_);
        cosTable_[static_cast<size_t>(i)] = static_cast<float>(std::cos(phase));
        sinTable_[static_cast<size_t>(i)] = static_cast<float>(std::sin(phase));
    }
}

void Fft::transform(float* re, float* im) const {
    for (int i = 0; i < n_; ++i) {
        int j = reversed_[static_cast<size_t>(i)];
        if (j > i) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for (int len = 2; len <= n_; len <<= 1) {
        const int half = len >> 1;
        const int step = n_ / len;
        for (int base = 0; base < n_; base += len) {
            for (int j = 0; j < half; ++j) {
                const float wr = cosTable_[static_cast<size_t>(j * step)];
                const float wi = -sinTable_[static_cast<size_t>(j * step)];
                const int a = base + j;
                const int b = a + half;
                const float tr = re[b] * wr - im[b] * wi;
                const float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }
}

Analyzer::Analyzer() : fft_(kFftSize) {
    window_.resize(kFftSize);
    for (int i = 0; i < kFftSize; ++i) {
        window_[static_cast<size_t>(i)] =
            0.5f - 0.5f * std::cos(2.0f * static_cast<float>(kPi) * static_cast<float>(i) /
                                   static_cast<float>(kFftSize - 1));
    }
    reset();
}

void Analyzer::reset() {
    pending_.clear();
    pendingFrames_ = 0;
    bandDb_.fill(-100.0f);
    prevBandDb_.fill(-100.0f);
    baselineDb_.fill(-90.0f);
    lastOnset_.fill(-10.0);
    bandAngle_.fill(0.0f);
    bandValid_.fill(false);
    onsetFlux_.fill(0.0f);
    channelAngle_.fill(0.0f);
    channelValid_.fill(false);
    for (auto& p : power_) p.fill(0.0f);
    lastGunshotTime_ = -10.0;
    lastGunshotAngle_ = 0.0f;
    lastGunshotValid_ = false;
    chains_.clear();
    nextChainId_ = 1;
    nextEventId_ = 1;
    antiFlash_ = AntiFlashState{};
    antiFlashSeqTime_ = -10.0;
    pendingOnset_ = PendingOnset{};
    demoStep_ = 0;
    demoYaw_ = 0.0f;
    demoPending_ = DemoPending{};
    snap_ = RadarSnapshot{};
    snap_.sampleRate = sampleRate_;
    snap_.channels = channels_;
    snap_.multichannel = multi_;
    lastNow_ = 0.0;
    lastDemo_ = -10.0;
}

void Analyzer::configure(int sampleRate, int channels, uint32_t channelMask) {
    sampleRate_ = std::max(8000, sampleRate);
    channels_ = std::clamp(channels, 1, kMaxChannels);
    channelMask_ = channelMask;
    multi_ = channels_ >= 4 && mode_ != ChannelMode::Stereo;
    reset(); // clears the old map, so build the new map afterwards
    buildChannelMap(channels_, channelMask_, channelAngle_, channelValid_);
}

void Analyzer::setMode(ChannelMode mode) {
    if (mode == mode_) return;
    mode_ = mode;
    const bool wantMulti = channels_ >= 4 && mode != ChannelMode::Stereo;
    if (wantMulti != multi_) {
        multi_ = wantMulti;
        bandValid_.fill(false);
        snap_.multichannel = multi_;
    }
}

void Analyzer::decayHeat(double dt) {
    float factor = static_cast<float>(std::pow(0.5, std::max(0.0, dt) / 0.40));
    for (float& h : snap_.heat) h *= factor;
}

void Analyzer::prune(double now, const Settings& settings) {
    auto& events = snap_.events;
    const float life = std::max(0.2f, settings.lifetime);
    events.erase(std::remove_if(events.begin(), events.end(),
                                [&](const SoundEvent& e) { return now - e.born > life; }),
                 events.end());
    while (static_cast<int>(events.size()) > settings.maxEvents) {
        events.erase(events.begin());
    }
}

bool Analyzer::estimateDirection(const Settings& settings, float& outAngleDeg, float& outWeight) const {
    // Use every enabled band that still carries the cue: within 25 dB of the
    // loudest enabled band and above the noise gate. Restricting to the single
    // strongest band (the old behaviour) threw away most of the spatial
    // evidence and jittered with whichever band happened to peak first.
    float peakDb = -200.0f;
    for (int b = 0; b < kBandCount; ++b) {
        if (!settings.bandEnabled[b] || !bandValid_[static_cast<size_t>(b)]) continue;
        peakDb = std::max(peakDb, bandDb_[static_cast<size_t>(b)]);
    }
    if (peakDb < -150.0f) return false;
    const float floorDb = std::max(peakDb - 25.0f, settings.noiseGateDb);

    auto bandEnergy = [&](int b) {
        float p = 0.0f;
        for (int c = 0; c < channels_; ++c) p += bandChannelPower_[static_cast<size_t>(c)][static_cast<size_t>(b)];
        return p;
    };

    if (channels_ == 1) {
        float weight = 0.0f;
        for (int b = 0; b < kBandCount; ++b) {
            if (!settings.bandEnabled[b] || !bandValid_[static_cast<size_t>(b)]) continue;
            if (bandDb_[static_cast<size_t>(b)] < floorDb) continue;
            weight += bandEnergy(b);
        }
        if (!(weight > 1e-12f)) return false;
        float angle = 0.0f;
        if (settings.invertLR) angle = -angle;
        angle += static_cast<float>(settings.rotateDeg);
        outAngleDeg = normDeg(angle);
        outWeight = weight;
        return true;
    }

    if (multi_) {
        // Speaker-geometry vector: sum every active band's per-channel power
        // along that channel's unit vector. Equivalent to a bin-level vector
        // sum over the chosen bands, without any per-band angle quantisation.
        float sx = 0.0f;
        float sy = 0.0f;
        float weight = 0.0f;
        for (int b = 0; b < kBandCount; ++b) {
            if (!settings.bandEnabled[b] || !bandValid_[static_cast<size_t>(b)]) continue;
            if (bandDb_[static_cast<size_t>(b)] < floorDb) continue;
            for (int c = 0; c < channels_; ++c) {
                if (!channelValid_[static_cast<size_t>(c)]) continue;
                const float w = bandChannelPower_[static_cast<size_t>(c)][static_cast<size_t>(b)];
                if (!(w > 0.0f)) continue;
                const float rad = channelAngle_[static_cast<size_t>(c)] * static_cast<float>(kPi) / 180.0f;
                sx += std::sin(rad) * w;
                sy += std::cos(rad) * w;
                weight += w;
            }
        }
        if (!(weight > 1e-12f)) return false;
        if (settings.invertLR) sx = -sx;
        if (settings.rotateDeg != 0) {
            const float r = static_cast<float>(settings.rotateDeg) * static_cast<float>(kPi) / 180.0f;
            const float cs = std::cos(r);
            const float sn = std::sin(r);
            const float nx = sx * cs + sy * sn;
            const float ny = sy * cs - sx * sn;
            sx = nx;
            sy = ny;
        }
        if (std::fabs(sx) < weight * 1e-5f && std::fabs(sy) < weight * 1e-5f) return false;
        outAngleDeg = normDeg(std::atan2(sx, sy) * 180.0f / static_cast<float>(kPi));
        outWeight = weight;
        return true;
    }

    // Stereo: fold left/right linear amplitudes summed over the active bands
    // and take the inter-channel balance (R-L)/(R+L). Using amplitudes rather
    // than squared power tracks the speaker bearing far more faithfully:
    // equal channels map to 0 and a one-sided cue to +/-90 without the
    // squared-ratio bias that pushed angled cues toward the extremes.
    float pL = 0.0f;
    float pR = 0.0f;
    float weight = 0.0f;
    for (int b = 0; b < kBandCount; ++b) {
        if (!settings.bandEnabled[b] || !bandValid_[static_cast<size_t>(b)]) continue;
        if (bandDb_[static_cast<size_t>(b)] < floorDb) continue;
        if (channels_ == 2) {
            pL += bandChannelPower_[0][static_cast<size_t>(b)];
            pR += bandChannelPower_[1][static_cast<size_t>(b)];
        } else {
            for (int c = 0; c < channels_; ++c) {
                const float p = bandChannelPower_[static_cast<size_t>(c)][static_cast<size_t>(b)];
                if (!(p > 0.0f)) continue;
                if (!channelValid_[static_cast<size_t>(c)]) {
                    pL += p * 0.5f;
                    pR += p * 0.5f;
                    continue;
                }
                const float sx = std::sin(channelAngle_[static_cast<size_t>(c)] * static_cast<float>(kPi) / 180.0f);
                if (sx < -0.1f) pL += p;
                else if (sx > 0.1f) pR += p;
                else {
                    pL += p * 0.5f;
                    pR += p * 0.5f;
                }
            }
        }
        weight += bandEnergy(b);
    }
    if (!(weight > 1e-12f)) return false;
    const float ampL = std::sqrt(std::max(0.0f, pL));
    const float ampR = std::sqrt(std::max(0.0f, pR));
    if (!(ampL + ampR > 1e-9f)) return false;
    float angle = (ampR - ampL) / (ampL + ampR) * 90.0f;
    if (settings.invertLR) angle = -angle;
    angle += static_cast<float>(settings.rotateDeg);
    outAngleDeg = normDeg(angle);
    outWeight = weight;
    return true;
}

bool Analyzer::bandProfile(std::array<float, kBandCount>& out) const {
    out.fill(0.0f);
    float total = 0.0f;
    for (int b = 0; b < kBandCount; ++b) {
        const float db = clampf(bandDb_[static_cast<size_t>(b)], -120.0f, 60.0f);
        const float energy = std::pow(10.0f, db / 10.0f) * std::max(1.0f, bandBins_[static_cast<size_t>(b)]);
        out[static_cast<size_t>(b)] = energy;
        total += energy;
    }
    if (!(total > 1e-20f)) return false;
    for (float& v : out) v /= total;
    return true;
}

void Analyzer::trackLiveDirection(const Settings& settings, float frameDirAngle,
                                  bool hasFrameDir, bool freshOnset) {
    if (!hasFrameDir) return;
    std::array<float, kBandCount> live{};
    if (!bandProfile(live)) return;
    float liveNormSq = 0.0f;
    for (float v : live) liveNormSq += v * v;
    const float liveNorm = std::sqrt(liveNormSq);
    if (!(liveNorm > 1e-6f)) return;

    SoundEvent* best = nullptr;
    for (SoundEvent& e : snap_.events) {
        float evNormSq = 0.0f;
        float dot = 0.0f;
        for (int b = 0; b < kBandCount; ++b) {
            const float p = e.profile[static_cast<size_t>(b)];
            evNormSq += p * p;
            dot += p * live[static_cast<size_t>(b)];
        }
        if (!(evNormSq > 1e-12f)) continue; // demo/synthetic events never match live audio
        const float sim = dot / (std::sqrt(evNormSq) * liveNorm);

        // Decaying tails shed their high bands, so a strict cosine test would
        // stop tracking halfway through a gunshot. A live frame whose energy
        // sits inside the onset's active bands still belongs to the same sound.
        bool relaxed = false;
        if (sim < 0.82f) {
            float outside = 0.0f;
            for (int b = 0; b < kBandCount; ++b) {
                if (e.profile[static_cast<size_t>(b)] < 0.03f) {
                    outside += live[static_cast<size_t>(b)];
                }
            }
            relaxed = outside <= 0.12f;
            if (!relaxed) continue;
        }
        // A loose match during a fresh onset is more likely the new sound than
        // the old one; let its own event take over in a couple of hops.
        if (freshOnset && relaxed) continue;

        // A thrower anchor keeps the cast bearing; later effect audio must not
        // drag it to the detonation position. Before the effect merges, follow
        // only small continuous changes (the cast sound panning with a turn).
        if (e.castAnchor && settings.abilityThrowerAnchor && e.abilityEffect) continue;

        // Newest matching cue wins: repeated footsteps should not drag older
        // blocks, and a sustained source only ever has one current event.
        if (!best || e.born > best->born || (e.born == best->born && e.id > best->id)) {
            best = &e;
        }
    }
    if (!best) return;

    float target = frameDirAngle;
    if (best->cls == SoundClass::Gunshot && settings.gunshotShooterOnly) {
        float muzzle = 0.0f;
        if (averageBandAngle(bandAngle_, bandValid_, bandDb_, bandBins_,
                             std::clamp(settings.gunshotDirBandMax, 0, kBandCount - 1),
                             muzzle)) {
            target = muzzle;
        }
    }

    const float diff = signedAngleDelta(target, best->angleDeg);
    const bool anchor = best->castAnchor && settings.abilityThrowerAnchor;
    const float maxStep = anchor ? 12.0f : 30.0f;
    if (std::fabs(diff) > maxStep) return;

    // Light target smoothing removes hop-rate jitter. The render-side glide
    // supplies the visible continuous motion between analysis frames.
    const float step = diff * 0.65f;
    best->angleDeg = normDeg(best->angleDeg + step);

    // In a discrete multichannel mix a change in a playing source's speaker
    // bearing is a camera turn, so every other visible bearing (anchored
    // abilities included) turns with it. Stereo's folded pan law is not a
    // linear angle, so it only steers the matched indicator.
    if (multi_) {
        for (SoundEvent& e : snap_.events) {
            if (&e == best) continue;
            e.angleDeg = normDeg(e.angleDeg + step);
        }
        for (AbilityChain& c : chains_) c.angleDeg = normDeg(c.angleDeg + step);
    }
}

void Analyzer::advanceGlides(double dt) {
    if (!(dt > 0.0)) return;
    const float k = 1.0f - std::exp(-static_cast<float>(dt) / kGlideTau);
    for (SoundEvent& e : snap_.events) {
        const float diff = signedAngleDelta(e.angleDeg, e.glideAngleDeg);
        if (std::fabs(diff) < 0.01f) {
            e.glideAngleDeg = e.angleDeg;
        } else {
            e.glideAngleDeg = normDeg(e.glideAngleDeg + diff * k);
        }
    }
}

// Demo camera: a slow, deterministic left/right scan so indicators visibly
// glide around the ring the way they do in game when the player turns.
float demoCameraYaw(double now) {
    constexpr double kPeriod = 6.5;
    constexpr float kAmplitude = 26.0f;
    return kAmplitude * std::sin(2.0 * kPi * now / kPeriod);
}

namespace demo {

struct Step {
    SoundClass cls;
    AbilityType ability;
    float angle;
    float effectAngle;
    bool hasEffect;
};

// One full tour of the indicator vocabulary. Hidden classes/subtypes are
// skipped, so smoke and bullet impacts only appear once enabled.
constexpr Step kSteps[] = {
    { SoundClass::Footstep, AbilityType::Generic, 300.0f, 0.0f, false },
    { SoundClass::Gunshot,  AbilityType::Generic, 45.0f, 0.0f, false },
    { SoundClass::Ability,  AbilityType::Flash, 20.0f, 70.0f, true },
    { SoundClass::Reload,   AbilityType::Generic, 100.0f, 0.0f, false },
    { SoundClass::Ability,  AbilityType::Pull, 230.0f, 250.0f, true },
    { SoundClass::Footstep, AbilityType::Generic, 120.0f, 0.0f, false },
    { SoundClass::Gunshot,  AbilityType::Generic, 270.0f, 0.0f, false },
    { SoundClass::Ability,  AbilityType::Blind, 350.0f, 32.0f, true },
    { SoundClass::Ability,  AbilityType::Molly, 180.0f, 200.0f, true },
    { SoundClass::Ability,  AbilityType::Concuss, 80.0f, 95.0f, true },
    { SoundClass::Ability,  AbilityType::Reveal, 330.0f, 345.0f, true },
    { SoundClass::Ability,  AbilityType::Heal, 210.0f, 0.0f, false },
    { SoundClass::Ability,  AbilityType::Barrier, 135.0f, 0.0f, false },
    { SoundClass::Ability,  AbilityType::Slow, 60.0f, 75.0f, true },
    { SoundClass::Ability,  AbilityType::Mobility, 285.0f, 0.0f, false },
    { SoundClass::Ability,  AbilityType::Smoke, 160.0f, 175.0f, true },
    { SoundClass::Ability,  AbilityType::Flash, 190.0f, 160.0f, true }, // behind: no anti-flash warning
    { SoundClass::Impact,   AbilityType::Generic, 90.0f, 0.0f, false },
    { SoundClass::Unknown,  AbilityType::Generic, 30.0f, 0.0f, false },
};
constexpr int kStepCount = static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));

} // namespace demo

bool Analyzer::isFlashLike(AbilityType type, const Settings& settings) const {
    if (type == AbilityType::Flash) return true;
    return settings.antiFlashIncludeBlind && type == AbilityType::Blind;
}

void Analyzer::triggerAntiFlash(float displayAngle, float checkAngle, double now, const Settings& settings) {
    if (!settings.antiFlashEnabled) return;
    if (settings.antiFlashRequireFront && angleDelta(checkAngle, 0.0f) > settings.antiFlashConeDeg) return;

    const double until = now + static_cast<double>(settings.antiFlashLeadMs) / 1000.0;
    const bool wasActive = antiFlash_.active && now <= antiFlash_.until;
    if (!wasActive) {
        antiFlash_.start = now;
        antiFlash_.seq++;
    } else if ((now - antiFlashSeqTime_) * 1000.0 >= static_cast<double>(settings.antiFlashMinIntervalMs)) {
        antiFlash_.seq++;
    }
    antiFlash_.active = true;
    antiFlash_.angleDeg = normDeg(displayAngle);
    antiFlash_.checkAngleDeg = normDeg(checkAngle);
    antiFlash_.until = std::max(antiFlash_.until, until);
    antiFlashSeqTime_ = now;
}

void Analyzer::publishAntiFlash(double now) {
    if (antiFlash_.active && now > antiFlash_.until) antiFlash_.active = false;
    snap_.antiFlash = antiFlash_;
}

void Analyzer::testAntiFlash(double now, float angleDeg) {
    Settings s = hasSettings_ ? lastSettings_ : Settings{};
    s.antiFlashEnabled = true;
    s.antiFlashRequireFront = false;
    s.antiFlashLeadMs = std::max(s.antiFlashLeadMs, 450);
    triggerAntiFlash(angleDeg, angleDeg, now, s);
    publishAntiFlash(now);
}

SoundEvent* Analyzer::findAnchor(uint32_t chainId) {
    if (chainId == 0) return nullptr;
    for (auto& e : snap_.events) {
        if (e.chainId == chainId && e.cls == SoundClass::Ability) return &e;
    }
    return nullptr;
}

void Analyzer::pruneChains(double now, const Settings& settings) {
    const double window = static_cast<double>(std::max(0.1f, settings.abilityChainMs)) / 1000.0;
    chains_.erase(std::remove_if(chains_.begin(), chains_.end(),
                                 [&](const AbilityChain& c) { return now - c.start > window; }),
                  chains_.end());
}

// How long a class of cue keeps refreshing the same indicator once it has
// stopped being detected. One indicator per ongoing source: a footstep cadence
// (250-600 ms), a gunfire burst (80-150 ms) and a sustained ability loop
// (50-100 ms between re-detections) all re-arm the same icon instead of
// stacking duplicates. The window ends before two genuinely separate sounds
// (someone walks away, another enemy starts firing elsewhere) share an icon.
double refreshWindowFor(SoundClass cls) {
    switch (cls) {
        case SoundClass::Footstep: return 0.65;  // walking cadence
        case SoundClass::Gunshot:  return 0.50;  // burst / spray
        case SoundClass::Reload:   return 1.10;  // magazine handling sequence
        case SoundClass::Ability:  return 0.90;  // sustained effect loops
        default:                   return 0.45;
    }
}

// Largest bearing jump that still counts as the same ongoing source. Footsteps
// get the widest window: a walking enemy, or a quick turn between steps, can
// move the next step far around the compass and it should slide the one icon
// there instead of printing a duplicate. Gunfire and reloads stay tight around
// a standing source; abilities also carry subtype and anchor-role checks.
float refreshMaxAngleFor(SoundClass cls) {
    switch (cls) {
        case SoundClass::Footstep: return 100.0f;
        case SoundClass::Gunshot:  return 60.0f;
        case SoundClass::Reload:   return 60.0f;
        default:                   return 45.0f;
    }
}

// Tier-2 refresh rules: can `raw` be another detection of the same ongoing
// source as `existing`? Same class always; abilities additionally need the
// same subtype (Generic matches any, so a mis-typed loop still consolidates)
// and the same anchor role, so a free effect cue can never drag a thrower
// anchor and a fresh cast can never hijack a free effect indicator.
bool canRefreshInto(const SoundEvent& existing, const SoundEvent& raw) {
    if (existing.cls != raw.cls) return false;
    if (raw.cls != SoundClass::Ability) return true;
    if (existing.ability != raw.ability &&
        existing.ability != AbilityType::Generic && raw.ability != AbilityType::Generic) return false;
    return existing.castAnchor == raw.castAnchor;
}

bool Analyzer::spawnOrMerge(const SoundEvent& raw, const Settings& settings, double now) {
    if (!eventVisible(settings, raw.cls, raw.ability)) return false;
    float rawProfileNorm = 0.0f;
    for (float v : raw.profile) rawProfileNorm += v * v;

    SoundEvent* refresh = nullptr; // newest tier-2 candidate: same ongoing source
    for (auto& existing : snap_.events) {
        if (existing.cls != raw.cls) continue;

        const float dAng = angleDelta(existing.angleDeg, raw.angleDeg);
        const double age = now - existing.born;

        // Tier 1: rapid re-detections of a single transient.
        if (raw.chainId != 0 && existing.chainId != raw.chainId) continue;
        if (age < static_cast<double>(settings.mergeMs) / 1000.0 && dAng < 32.0f) {
            existing.angleDeg = normDeg(existing.angleDeg * 0.6f + raw.angleDeg * 0.4f);
            existing.intensity = std::max(existing.intensity, raw.intensity);
            existing.loudnessDb = std::max(existing.loudnessDb, raw.loudnessDb);
            existing.born = now;
            existing.cls = raw.cls;
            // Keep the live tracker current when a repeated onset refreshes
            // the same cue (footstep cadence, gunfire bursts).
            if (rawProfileNorm > 1e-12f) {
                for (int b = 0; b < kBandCount; ++b) {
                    existing.profile[static_cast<size_t>(b)] =
                        existing.profile[static_cast<size_t>(b)] * 0.7f +
                        raw.profile[static_cast<size_t>(b)] * 0.3f;
                }
            }
            if (raw.cls == SoundClass::Ability) existing.ability = raw.ability;
            existing.castAnchor = existing.castAnchor || raw.castAnchor;
            existing.abilityEffect = existing.abilityEffect || raw.abilityEffect;
            return false;
        }

        // Tier 2: the same ongoing source detected again (cadence / burst /
        // sustain). One indicator slides with the source instead of reprinting.
        if (!canRefreshInto(existing, raw)) continue;
        if (age < refreshWindowFor(raw.cls) && dAng < refreshMaxAngleFor(raw.cls)) {
            if (!refresh || existing.born > refresh->born) refresh = &existing;
        }
    }
    if (refresh) {
        const float refreshDelta = angleDelta(refresh->angleDeg, raw.angleDeg);
        if (refreshDelta > 25.0f) {
            // A wide jump is a re-anchor (turn / moving source): take the fresh
            // measurement as the target and let the rendered glide slide there
            // smoothly, rather than blending and settling short of the bearing.
            refresh->angleDeg = raw.angleDeg;
        } else {
            refresh->angleDeg = normDeg(refresh->angleDeg * 0.6f + raw.angleDeg * 0.4f);
        }
        refresh->intensity = std::max(refresh->intensity, raw.intensity);
        refresh->loudnessDb = std::max(refresh->loudnessDb, raw.loudnessDb);
        refresh->born = now;
        refresh->cls = raw.cls;
        if (rawProfileNorm > 1e-12f) {
            for (int b = 0; b < kBandCount; ++b) {
                refresh->profile[static_cast<size_t>(b)] =
                    refresh->profile[static_cast<size_t>(b)] * 0.7f +
                    raw.profile[static_cast<size_t>(b)] * 0.3f;
            }
        }
        if (raw.cls == SoundClass::Ability) {
            refresh->ability = raw.ability;
            // A re-detected cast (new chain id for the same sustained source)
            // moves the anchor onto the newest chain so later effect cues of
            // that chain still find it.
            if (raw.chainId != 0) refresh->chainId = raw.chainId;
        }
        refresh->castAnchor = refresh->castAnchor || raw.castAnchor;
        refresh->abilityEffect = refresh->abilityEffect || raw.abilityEffect;
        return false;
    }

    SoundEvent added = raw;
    added.id = nextEventId_++;
    added.glideAngleDeg = added.angleDeg;
    snap_.events.push_back(added);
    snap_.totalEvents++;
    return true;
}

void Analyzer::refreshAnchor(AbilityChain& chain, const SoundEvent& cue, const Settings& settings, double now) {
    if (cue.ability != AbilityType::Generic) chain.type = cue.ability;
    chain.effectSeen = true;

    // The anchor keeps the thrower's angle even though the effect cue arrived
    // from somewhere else. Only intensity/type/lifetime are refreshed.
    if (!eventVisible(settings, SoundClass::Ability, chain.type)) {
        if (findAnchor(chain.id)) {
            auto& events = snap_.events;
            events.erase(std::remove_if(events.begin(), events.end(),
                                        [&](const SoundEvent& x) { return x.chainId == chain.id; }),
                         events.end());
        }
        return;
    }
    if (SoundEvent* anchor = findAnchor(chain.id)) {
        anchor->born = now;
        anchor->intensity = std::max(anchor->intensity, cue.intensity);
        anchor->loudnessDb = std::max(anchor->loudnessDb, cue.loudnessDb);
        anchor->ability = chain.type;
        anchor->abilityEffect = true;
    } else {
        SoundEvent fresh = cue;
        fresh.angleDeg = chain.angleDeg;
        fresh.cls = SoundClass::Ability;
        fresh.ability = chain.type;
        fresh.castAnchor = true;
        fresh.abilityEffect = true;
        fresh.chainId = chain.id;
        fresh.born = now;
        fresh.uncertaintyDeg = std::max(cue.uncertaintyDeg, 3.0f);
        fresh.id = nextEventId_++;
        fresh.glideAngleDeg = fresh.angleDeg;
        snap_.events.push_back(fresh);
        snap_.totalEvents++;
    }
}

void Analyzer::updateDemoPending(const Settings& settings, double now) {
    if (!demoPending_.active || now < demoPending_.at) return;
    const DemoPending pending = demoPending_;
    demoPending_.active = false;
    auto it = std::find_if(chains_.begin(), chains_.end(),
                           [&](const AbilityChain& c) { return c.id == pending.chainId; });
    if (it == chains_.end()) return;

    SoundEvent cue;
    cue.born = now;
    const float effectDisplay = normDeg(pending.effectAngle - demoYaw_);
    cue.angleDeg = effectDisplay;
    cue.cls = SoundClass::Ability;
    cue.ability = pending.type;
    cue.intensity = 0.82f;
    cue.loudnessDb = -27.0f;
    cue.uncertaintyDeg = 2.5f;
    cue.stereo = false;
    refreshAnchor(*it, cue, settings, now);
    if (isFlashLike(pending.type, settings)) {
        triggerAntiFlash(it->angleDeg, effectDisplay, now, settings);
    }
    if (!settings.abilitySuppressEffects) {
        SoundEvent extra = cue;
        extra.abilityEffect = true;
        spawnOrMerge(extra, settings, now);
    }
    const int bin = static_cast<int>(it->angleDeg / (360.0f / kHeatBins)) % kHeatBins;
    snap_.heat[static_cast<size_t>(bin)] = std::min(1.0f, snap_.heat[static_cast<size_t>(bin)] + 0.5f);
}

void Analyzer::synthesize(const Settings& settings, double now) {
    demoSeed_ = demoSeed_ * 1664525u + 1013904223u;
    const float interval = 0.50f + static_cast<float>(demoSeed_ % 300u) / 1000.0f;

    auto publishMeters = [&]() {
        for (int b = 0; b < kBandCount; ++b) {
            float wobble = static_cast<float>((demoSeed_ >> (b + 3)) % 100) / 100.0f;
            snap_.bandLevel[static_cast<size_t>(b)] = 0.25f + 0.6f * wobble;
        }
        for (int c = 0; c < kMaxChannels; ++c) {
            snap_.channelLevel[static_cast<size_t>(c)] = c < channels_
                ? 0.15f + 0.7f * static_cast<float>((demoSeed_ >> (c + 5)) % 100) / 100.0f : 0.0f;
        }
        for (int i = 0; i < kSpectrumBins; ++i) {
            float v = static_cast<float>((demoSeed_ >> (i % 24)) % 100) / 100.0f;
            snap_.spectrum[static_cast<size_t>(i)] = 0.2f + 0.55f * v;
        }
        snap_.peakDb = -24.0f;
        snap_.sampleRate = sampleRate_;
        snap_.channels = channels_;
        snap_.multichannel = multi_;
        snap_.captureActive = true;
    };

    if (now - lastDemo_ < interval) {
        publishMeters();
        return;
    }
    lastDemo_ = now;

    const demo::Step* step = nullptr;
    for (int tries = 0; tries < demo::kStepCount; ++tries) {
        const demo::Step& cand = demo::kSteps[demoStep_ % demo::kStepCount];
        demoStep_++;
        if (eventVisible(settings, cand.cls, cand.ability)) {
            step = &cand;
            break;
        }
    }
    publishMeters();
    if (!step) return;

    SoundEvent e;
    float worldAngle = normDeg(step->angle + static_cast<float>(demoSeed_ % 17u) - 8.0f);
    if (step->cls == SoundClass::Ability && step->hasEffect) worldAngle = step->angle;
    e.angleDeg = normDeg(worldAngle - demoYaw_);
    e.uncertaintyDeg = 2.5f;
    e.intensity = 0.55f + static_cast<float>((demoSeed_ >> 8) % 45) / 100.0f;
    e.loudnessDb = -34.0f + static_cast<float>((demoSeed_ >> 12) % 18);
    e.cls = step->cls;
    e.ability = step->cls == SoundClass::Ability ? step->ability : AbilityType::Generic;
    e.born = now;
    e.stereo = false;

    if (e.cls == SoundClass::Ability && settings.abilityThrowerAnchor) {
        AbilityChain chain;
        chain.id = nextChainId_++;
        chain.start = now;
        chain.angleDeg = e.angleDeg;
        chain.type = e.ability;
        chains_.push_back(chain);

        e.castAnchor = true;
        e.chainId = chain.id;
        if (spawnOrMerge(e, settings, now) && isFlashLike(chain.type, settings) &&
            settings.antiFlashTriggerOnCast) {
            triggerAntiFlash(chain.angleDeg, chain.angleDeg, now, settings);
        }
        if (step->hasEffect) {
            demoPending_.active = true;
            demoPending_.at = now + 0.16;
            demoPending_.chainId = chain.id;
            demoPending_.anchorAngle = chain.angleDeg;
            demoPending_.effectAngle = step->effectAngle;
            demoPending_.type = step->ability;
        }
    } else {
        if (e.cls == SoundClass::Ability && isFlashLike(e.ability, settings)) {
            triggerAntiFlash(e.angleDeg, e.angleDeg, now, settings);
        }
        spawnOrMerge(e, settings, now);
    }

    const int bin = static_cast<int>(e.angleDeg / (360.0f / kHeatBins)) % kHeatBins;
    snap_.heat[static_cast<size_t>(bin)] = std::min(1.0f, snap_.heat[static_cast<size_t>(bin)] + 0.8f);
    const int neighbor = (bin + 1) % kHeatBins;
    snap_.heat[static_cast<size_t>(neighbor)] = std::min(1.0f, snap_.heat[static_cast<size_t>(neighbor)] + 0.35f);
    prune(now, settings);
}

void Analyzer::analyzeFrame(const float* interleaved, const Settings& settings, double now) {
    const float gain = settings.masterGain;
    std::array<std::array<float, kBandCount>, kMaxChannels> bandPower{};
    std::array<float, kBandCount> combinedPower{};
    std::array<float, kMaxChannels> rms{};
    std::array<float, kFftSize> re{};
    std::array<float, kFftSize> im{};

    for (int c = 0; c < channels_; ++c) {
        double sumSq = 0.0;
        for (int i = 0; i < kFftSize; ++i) {
            float s = interleaved[static_cast<size_t>(i) * static_cast<size_t>(channels_) + static_cast<size_t>(c)] * gain;
            sumSq += static_cast<double>(s) * s;
            re[static_cast<size_t>(i)] = s * window_[static_cast<size_t>(i)];
            im[static_cast<size_t>(i)] = 0.0f;
        }
        rms[static_cast<size_t>(c)] = static_cast<float>(std::sqrt(sumSq / kFftSize));
        fft_.transform(re.data(), im.data());
        auto& spec = power_[static_cast<size_t>(c)];
        for (int k = 0; k < kHalf; ++k) {
            spec[static_cast<size_t>(k)] =
                re[static_cast<size_t>(k)] * re[static_cast<size_t>(k)] +
                im[static_cast<size_t>(k)] * im[static_cast<size_t>(k)];
        }
    }

    // Band energies.
    for (auto& row : bandChannelPower_) row.fill(0.0f);
    for (int b = 0; b < kBandCount; ++b) {
        const int k0 = std::clamp(static_cast<int>(kBandEdges[b] * kFftSize / sampleRate_), 0, kHalf - 1);
        const int k1 = std::clamp(static_cast<int>(kBandEdges[b + 1] * kFftSize / sampleRate_), k0 + 1, kHalf);
        bandBins_[static_cast<size_t>(b)] = static_cast<float>(k1 - k0);
        const float gainLin = settings.bandGain[b] * settings.bandGain[b];
        float total = 0.0f;
        for (int c = 0; c < channels_; ++c) {
            float sum = 0.0f;
            const auto& spec = power_[static_cast<size_t>(c)];
            for (int k = k0; k < k1; ++k) sum += spec[static_cast<size_t>(k)];
            float p = sum / static_cast<float>(k1 - k0) * gainLin;
            bandPower[static_cast<size_t>(c)][static_cast<size_t>(b)] = p;
            bandChannelPower_[static_cast<size_t>(c)][static_cast<size_t>(b)] = p;
            total += p;
        }
        combinedPower[static_cast<size_t>(b)] = total;
    }

    float peak = -100.0f;
    for (int b = 0; b < kBandCount; ++b) {
        float db = 10.0f * std::log10(combinedPower[static_cast<size_t>(b)] + 1e-12f);
        bandDb_[static_cast<size_t>(b)] = db;
        peak = std::max(peak, db);

        if (baselineDb_[static_cast<size_t>(b)] < -95.0f) {
            baselineDb_[static_cast<size_t>(b)] = db;
        } else {
            float diff = db - baselineDb_[static_cast<size_t>(b)];
            float rate = diff < 4.0f ? 0.08f : 0.0015f;
            baselineDb_[static_cast<size_t>(b)] += diff * rate;
        }
        baselineDb_[static_cast<size_t>(b)] = std::clamp(baselineDb_[static_cast<size_t>(b)], -100.0f, -5.0f);

        // Direction for this band.
        bool valid = false;
        float angle = 0.0f;
        if (channels_ == 1) {
            angle = 0.0f;
            valid = true;
        } else if (multi_) {
            float x = 0.0f;
            float y = 0.0f;
            float weightSum = 0.0f;
            for (int c = 0; c < channels_; ++c) {
                if (!channelValid_[static_cast<size_t>(c)]) continue;
                float w = bandPower[static_cast<size_t>(c)][static_cast<size_t>(b)];
                if (w <= 0.0f) continue;
                float rad = channelAngle_[static_cast<size_t>(c)] * static_cast<float>(kPi) / 180.0f;
                x += std::sin(rad) * w;
                y += std::cos(rad) * w;
                weightSum += w;
            }
            if (weightSum > 1e-9f) {
                angle = std::atan2(x, y) * 180.0f / static_cast<float>(kPi);
                valid = true;
            }
        } else if (channels_ >= 2) {
            // Stereo panning. With more than two channels (forced stereo mode)
            // every speaker is folded into left, right, or an even center share.
            float pl = 0.0f;
            float pr = 0.0f;
            if (channels_ == 2) {
                pl = bandPower[0][static_cast<size_t>(b)];
                pr = bandPower[1][static_cast<size_t>(b)];
            } else {
                for (int c = 0; c < channels_; ++c) {
                    float p = bandPower[static_cast<size_t>(c)][static_cast<size_t>(b)];
                    if (!channelValid_[static_cast<size_t>(c)]) {
                        pl += p * 0.5f;
                        pr += p * 0.5f;
                        continue;
                    }
                    float sx = std::sin(channelAngle_[static_cast<size_t>(c)] * static_cast<float>(kPi) / 180.0f);
                    if (sx < -0.1f) pl += p;
                    else if (sx > 0.1f) pr += p;
                    else { pl += p * 0.5f; pr += p * 0.5f; }
                }
            }
            // Inter-channel balance on linear amplitudes: equal channels give
            // 0, one-sided cues give +/-90, and intermediate pans track the
            // inter-speaker bearing instead of overshooting on a power ratio.
            const float ampL = std::sqrt(std::max(0.0f, pl));
            const float ampR = std::sqrt(std::max(0.0f, pr));
            const float pan = (ampR - ampL) / (ampR + ampL + 1e-12f);
            angle = pan * 90.0f;
            valid = true;
        }

        if (valid) {
            if (settings.invertLR) angle = -angle;
            angle += static_cast<float>(settings.rotateDeg);
            bandAngle_[static_cast<size_t>(b)] = normDeg(angle);
        }
        bandValid_[static_cast<size_t>(b)] = valid;
    }
    snap_.peakDb = peak;

    // High-precision direction for this frame from all bands that carry the cue.
    float frameDirAngle = 0.0f;
    float frameDirWeight = 0.0f;
    const bool hasFrameDir = estimateDirection(settings, frameDirAngle, frameDirWeight);

    // Onsets: one event per frame, from the strongest band over its floor.
    int bestBand = -1;
    float bestScore = 0.0f;
    for (int b = 0; b < kBandCount; ++b) {
        if (!settings.bandEnabled[b]) {
            onsetFlux_[static_cast<size_t>(b)] = 0.0f;
            prevBandDb_[static_cast<size_t>(b)] = bandDb_[static_cast<size_t>(b)];
            continue;
        }
        float db = bandDb_[static_cast<size_t>(b)];
        float flux = db - prevBandDb_[static_cast<size_t>(b)];
        float threshold = baselineDb_[static_cast<size_t>(b)] + std::clamp(9.0f / std::max(0.15f, settings.sensitivity), 4.0f, 30.0f);
        bool hot = db > threshold && db > settings.noiseGateDb && flux > 2.5f;
        if (hot && now - lastOnset_[static_cast<size_t>(b)] > 0.09) {
            float score = (db - baselineDb_[static_cast<size_t>(b)]) + flux * 0.35f;
            if (score > bestScore) {
                bestScore = score;
                bestBand = b;
            }
        }
        // Store flux for potential pending onset capture (before prevBandDb updates).
        onsetFlux_[static_cast<size_t>(b)] = flux;
        prevBandDb_[static_cast<size_t>(b)] = db;
    }

    auto accumulatePendingDirection = [&]() {
        if (!pendingOnset_.active || !hasFrameDir || !(frameDirWeight > 1e-12f)) return;
        const float rad = frameDirAngle * static_cast<float>(kPi) / 180.0f;
        pendingOnset_.dirX += std::sin(rad) * frameDirWeight;
        pendingOnset_.dirY += std::cos(rad) * frameDirWeight;
        pendingOnset_.dirWeight += frameDirWeight;
    };

    // Track the maximum positive flux each band sees during the pending window.
    // onsetFlux_ still holds this hop's jump (prevBandDb_ has already been
    // advanced above). An impulsive onset (gunshot crack) produces a huge
    // positive jump; a sustained tone or music has modest flux.
    auto accumulatePendingPeaks = [&]() {
        if (!pendingOnset_.active) return;
        for (int b = 0; b < kBandCount; ++b) {
            pendingOnset_.peakFlux[static_cast<size_t>(b)] =
                std::max(pendingOnset_.peakFlux[static_cast<size_t>(b)],
                         onsetFlux_[static_cast<size_t>(b)]);
        }
    };

    // Advance a deferred onset before looking for a new one. Classification
    // uses this later frame, where the transient fills more of the window, and
    // the direction is accumulated across all frames the cue spans.
    if (pendingOnset_.active) {
        accumulatePendingDirection();
        accumulatePendingPeaks();
        pendingOnset_.hopsLeft--;
        if (pendingOnset_.hopsLeft <= 0) {
            finalizePendingOnset(settings, now);
            pendingOnset_.active = false;
        }
    }

    if (bestBand >= 0) {
        lastOnset_[static_cast<size_t>(bestBand)] = now;
        SoundEvent e;
        e.born = now;
        e.loudnessDb = bandDb_[static_cast<size_t>(bestBand)];
        e.stereo = !multi_;
        e.uncertaintyDeg = multi_ ? 1.8f : 3.2f;
        if (hasFrameDir) {
            e.angleDeg = frameDirAngle;
        } else if (bandValid_[static_cast<size_t>(bestBand)]) {
            e.angleDeg = bandAngle_[static_cast<size_t>(bestBand)];
        } else {
            e.angleDeg = 0.0f;
        }
        float span = std::max(8.0f, bandDb_[static_cast<size_t>(bestBand)] - settings.noiseGateDb);
        e.intensity = clampf(0.25f + span / 50.0f, 0.25f, 1.0f);

        if (settings.classify) {
            // One deferred onset at a time: bands rising together during the
            // same transient belong to the same event.
            if (!pendingOnset_.active) {
                pendingOnset_.active = true;
                pendingOnset_.hopsLeft = 2;
                pendingOnset_.event = e;
                pendingOnset_.dirX = 0.0f;
                pendingOnset_.dirY = 0.0f;
                pendingOnset_.dirWeight = 0.0f;
                // Capture the onset frame's flux (the jump from silence to signal),
                // saved before prevBandDb was updated.
                for (int b = 0; b < kBandCount; ++b) {
                    pendingOnset_.peakFlux[static_cast<size_t>(b)] = std::max(0.0f, onsetFlux_[static_cast<size_t>(b)]);
                }
                accumulatePendingDirection();
            }
        } else {
            std::array<float, kBandCount> profile{};
            if (bandProfile(profile)) e.profile = profile;
            handleEvent(e, settings, now);
        }
    }

    // Follow the live mix: when a playing cue pans as the camera turns, its
    // newest matching indicator glides to the new bearing instead of staying
    // printed at the onset angle.
    const bool freshOnset = bestBand >= 0 || pendingOnset_.active;
    trackLiveDirection(settings, frameDirAngle, hasFrameDir, freshOnset);

    // Heat: directional glow, accumulated per band above the gate.
    for (int b = 0; b < kBandCount; ++b) {
        if (!bandValid_[static_cast<size_t>(b)]) continue;
        float db = bandDb_[static_cast<size_t>(b)];
        if (db <= settings.noiseGateDb) continue;
        float w = std::pow(10.0f, (db - settings.noiseGateDb) / 20.0f);
        w = clampf(w * 0.20f * settings.heatStrength, 0.0f, 1.0f);
        float binF = bandAngle_[static_cast<size_t>(b)] / (360.0f / kHeatBins);
        int bin = static_cast<int>(std::floor(binF)) % kHeatBins;
        float frac = binF - std::floor(binF);
        snap_.heat[static_cast<size_t>(bin)] = std::min(1.0f, snap_.heat[static_cast<size_t>(bin)] + w * (1.0f - frac));
        int next = (bin + 1) % kHeatBins;
        snap_.heat[static_cast<size_t>(next)] = std::min(1.0f, snap_.heat[static_cast<size_t>(next)] + w * frac);
    }

    // Meter and spectrum data for the control window.
    for (int b = 0; b < kBandCount; ++b) {
        float db = bandDb_[static_cast<size_t>(b)];
        snap_.bandLevel[static_cast<size_t>(b)] = clampf((db - settings.noiseGateDb) / 45.0f, 0.0f, 1.0f);
    }
    for (int c = 0; c < kMaxChannels; ++c) {
        snap_.channelLevel[static_cast<size_t>(c)] =
            c < channels_ ? clampf((20.0f * std::log10(rms[static_cast<size_t>(c)] + 1e-6f) + 60.0f) / 60.0f, 0.0f, 1.0f) : 0.0f;
    }

    for (int i = 0; i < kSpectrumBins; ++i) {
        float f0 = 30.0f * std::pow(18000.0f / 30.0f, static_cast<float>(i) / kSpectrumBins);
        float f1 = 30.0f * std::pow(18000.0f / 30.0f, static_cast<float>(i + 1) / kSpectrumBins);
        int k0 = std::clamp(static_cast<int>(f0 * kFftSize / sampleRate_), 0, kHalf - 1);
        int k1 = std::clamp(static_cast<int>(f1 * kFftSize / sampleRate_), k0 + 1, kHalf);
        float sum = 0.0f;
        for (int c = 0; c < channels_; ++c) {
            for (int k = k0; k < k1; ++k) sum += power_[static_cast<size_t>(c)][static_cast<size_t>(k)];
        }
        float avg = sum / static_cast<float>((k1 - k0) * channels_);
        float db = 10.0f * std::log10(avg + 1e-12f);
        float v = clampf((db + 80.0f) / 80.0f, 0.0f, 1.0f);
        snap_.spectrum[static_cast<size_t>(i)] =
            snap_.spectrum[static_cast<size_t>(i)] * 0.65f + v * 0.35f;
    }

    snap_.sampleRate = sampleRate_;
    snap_.channels = channels_;
    snap_.multichannel = multi_;
    snap_.captureActive = true;
}

Features Analyzer::frameFeatures() const {
    Features f;
    float lin[kBandCount];
    float total = 0.0f;
    float peakBandDb = -100.0f;
    for (int b = 0; b < kBandCount; ++b) {
        peakBandDb = std::max(peakBandDb, bandDb_[static_cast<size_t>(b)]);
        // bandDb_ is power per FFT bin averaged over the band; scale by the
        // number of bins so ratios reflect total band energy.
        lin[b] = std::pow(10.0f, bandDb_[static_cast<size_t>(b)] / 10.0f) *
                 bandBins_[static_cast<size_t>(b)];
        total += lin[b];
    }
    total += 1e-12f;
    const float low = (lin[0] + lin[1] + lin[2]) / total;
    const float high = (lin[3] + lin[4] + lin[5]) / total;
    const float air = (lin[4] + lin[5]) / total;
    const float centroid = (lin[1] * 1.0f + lin[2] * 2.0f + lin[3] * 3.0f +
                            lin[4] * 4.0f + lin[5] * 5.0f) / total;
    // Normalised spectral entropy: 0 = all energy in one band, 1 = flat.
    float entropy = 0.0f;
    for (int b = 0; b < kBandCount; ++b) {
        const float p = lin[b] / total;
        if (p > 1e-6f) entropy -= p * std::log(p);
    }
    entropy /= std::log(static_cast<float>(kBandCount));
    f.centroid = centroid;
    f.flatness = clampf(entropy, 0.0f, 1.0f);
    f.lowRatio = low;
    f.airRatio = air;
    f.highRatio = high;
    f.peakDb = peakBandDb;
    return f;
}

void Analyzer::finalizePendingOnset(const Settings& settings, double now) {
    SoundEvent e = pendingOnset_.event;
    Features f = frameFeatures();
    std::array<float, kBandCount> profile{};
    if (bandProfile(profile)) e.profile = profile;

    // Combine the direction votes of the onset frame and the deferred frames.
    // The circular mean cancels frame-to-frame jitter, and the mean resultant
    // length gives an honest angular spread used for the rendered block width.
    if (pendingOnset_.dirWeight > 1e-12f) {
        const float rx = pendingOnset_.dirX;
        const float ry = pendingOnset_.dirY;
        const float r = std::sqrt(rx * rx + ry * ry);
        if (r > 1e-12f) {
            e.angleDeg = normDeg(std::atan2(rx, ry) * 180.0f / static_cast<float>(kPi));
            const float coherence = clampf(r / pendingOnset_.dirWeight, 0.05f, 1.0f);
            const float spreadDeg = std::sqrt(-2.0f * std::log(coherence)) * 180.0f / static_cast<float>(kPi);
            // Pinpoint blocks: a few degrees wide. 7.1 cues settle to ~2-3 deg
            // half-width; stereo keeps a little extra room for panning noise.
            e.uncertaintyDeg = multi_
                ? clampf(1.5f + spreadDeg * 0.35f, 1.5f, 5.0f)
                : clampf(2.8f + spreadDeg * 0.55f, 2.8f, 9.0f);
        }
    }

    const bool afterGunshot = lastGunshotValid_ &&
        (now - lastGunshotTime_) * 1000.0 <= static_cast<double>(settings.impactSuppressMs) &&
        now >= lastGunshotTime_;
    // Peak onset flux: the maximum positive frame-to-frame jump in the bands
    // that carried the cue. Impulsive gunshots jump far in a single hop;
    // sustained cues rise slowly.
    float maxFlux = 0.0f;
    for (int b = 0; b < kBandCount; ++b) {
        if (pendingOnset_.peakFlux[static_cast<size_t>(b)] < 2.0f) continue;
        maxFlux = std::max(maxFlux, pendingOnset_.peakFlux[static_cast<size_t>(b)]);
    }
    f.onsetFluxDb = maxFlux;
    const Classification cls = classifySound(f, settings.noiseGateDb, afterGunshot);
    e.cls = cls.cls;
    e.ability = cls.cls == SoundClass::Ability ? cls.ability : AbilityType::Generic;
    handleEvent(e, settings, now);
}

void Analyzer::handleEvent(SoundEvent e, const Settings& settings, double now) {
    if (e.cls == SoundClass::Gunshot) {
        // Muzzle report: low/mid bands carry the shooter position. High
        // bands may carry the crack of a round passing by; they are left
        // out of the direction so the indicator points at the shooter.
        if (settings.gunshotShooterOnly) {
            float muzzleAngle = 0.0f;
            if (averageBandAngle(bandAngle_, bandValid_, bandDb_, bandBins_,
                                 std::clamp(settings.gunshotDirBandMax, 0, kBandCount - 1),
                                 muzzleAngle)) {
                e.angleDeg = muzzleAngle;
            }
        }
        lastGunshotTime_ = e.born;
        lastGunshotAngle_ = e.angleDeg;
        lastGunshotValid_ = true;
    }

    if (e.cls == SoundClass::Ability) {
        const bool flashLike = isFlashLike(e.ability, settings);
        if (settings.abilityThrowerAnchor) {
            pruneChains(now, settings);
            const double window = static_cast<double>(std::max(0.1f, settings.abilityChainMs)) / 1000.0;
            AbilityChain* chain = nullptr;
            for (auto& c : chains_) {
                if (c.effectSeen || now - c.start > window) continue;
                if (c.type == e.ability || c.type == AbilityType::Generic ||
                    e.ability == AbilityType::Generic) {
                    chain = &c;
                    break;
                }
            }
            if (chain) {
                // Later cue of the same cast: this is the effect landing or
                // detonating. Keep the thrower's angle on the anchor.
                if (flashLike) triggerAntiFlash(e.angleDeg, e.angleDeg, now, settings);
                refreshAnchor(*chain, e, settings, now);
                if (!settings.abilitySuppressEffects) {
                    SoundEvent effect = e;
                    effect.castAnchor = false;
                    effect.abilityEffect = true;
                    effect.chainId = 0;
                    spawnOrMerge(effect, settings, now);
                }
            } else {
                // First cue of a cast: anchor it at the thrower.
                if (flashLike && settings.antiFlashTriggerOnCast) {
                    triggerAntiFlash(e.angleDeg, e.angleDeg, now, settings);
                }
                AbilityChain created;
                created.id = nextChainId_++;
                created.start = now;
                created.angleDeg = e.angleDeg;
                created.type = e.ability;
                chains_.push_back(created);
                e.castAnchor = true;
                e.chainId = created.id;
                spawnOrMerge(e, settings, now);
            }
        } else {
            if (flashLike) triggerAntiFlash(e.angleDeg, e.angleDeg, now, settings);
            spawnOrMerge(e, settings, now);
        }
    } else {
        spawnOrMerge(e, settings, now);
    }
}

void Analyzer::process(SampleRing& ring, const Settings& settings, double now, bool demo) {
    lastSettings_ = settings;
    hasSettings_ = true;
    double dt = std::clamp(now - lastNow_, 0.0, 0.25);
    lastNow_ = now;
    setMode(settings.mode);

    if (demo) {
        // Demo ignores audio. Keep the live ring drained and forget any
        // partially buffered frames so leaving demo never replays stale sound.
        ring.discard();
        pending_.clear();
        pendingFrames_ = 0;
        pendingOnset_ = PendingOnset{};

        // Simulated camera scan: fixed world sounds shift the opposite way in
        // listener space, which is exactly the glide the live tracker produces
        // when the player turns. Existing indicators slide, not reprint.
        const float yaw = demoCameraYaw(now);
        const float turn = yaw - demoYaw_;
        if (turn != 0.0f) {
            for (SoundEvent& e : snap_.events) e.angleDeg = normDeg(e.angleDeg - turn);
            for (AbilityChain& c : chains_) c.angleDeg = normDeg(c.angleDeg - turn);
        }
        demoYaw_ = yaw;
        snap_.cameraYawDeg = demoYaw_;

        decayHeat(dt);
        updateDemoPending(settings, now);
        synthesize(settings, now);
        pruneChains(now, settings);
        prune(now, settings);
        advanceGlides(dt);
        publishAntiFlash(now);
        return;
    }
    snap_.cameraYawDeg = 0.0f;

    const size_t stride = static_cast<size_t>(channels_);
    size_t avail = ring.available();
    if (avail > 0) {
        size_t oldSamples = pendingFrames_ * stride;
        pending_.resize(oldSamples + avail);
        size_t got = ring.read(pending_.data() + oldSamples, avail);
        pendingFrames_ += got / stride;
    }

    if (pendingFrames_ > static_cast<size_t>(kFftSize) * 12) {
        size_t keep = kFftSize;
        size_t drop = pendingFrames_ - keep;
        std::memmove(pending_.data(), pending_.data() + drop * stride, keep * stride * sizeof(float));
        pendingFrames_ = keep;
    }

    bool processed = false;
    while (pendingFrames_ >= static_cast<size_t>(kFftSize)) {
        analyzeFrame(pending_.data(), settings, now);
        size_t remaining = pendingFrames_ - kHop;
        if (remaining > 0) {
            std::memmove(pending_.data(), pending_.data() + static_cast<size_t>(kHop) * stride,
                         remaining * stride * sizeof(float));
        }
        pendingFrames_ = remaining;
        decayHeat(static_cast<double>(kHop) / static_cast<double>(sampleRate_));
        processed = true;
    }

    if (!processed) decayHeat(dt);
    pruneChains(now, settings);
    prune(now, settings);
    advanceGlides(dt);
    publishAntiFlash(now);
}
