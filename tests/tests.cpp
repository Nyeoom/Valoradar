// Headless regression tests for Valoradar.
// Run build\ValoradarTests.exe; exit code 0 means every check passed.

#include "audio.h"
#include "classifier.h"
#include "common.h"
#include "config.h"
#include "dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <windows.h>
#include <mmreg.h>

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr int kSampleRate = 48000;

// Raised-cosine attack/release so synthetic cues start and stop like real
// audio instead of producing a broadband gate click at either edge.
float cueEnv(double lt, double len, double attack, double release) {
    float g = 1.0f;
    if (attack > 0.0 && lt < attack) {
        float x = static_cast<float>(lt / attack);
        g *= x * x * (3.0f - 2.0f * x);
    }
    if (release > 0.0 && lt > len - release) {
        float x = static_cast<float>((len - lt) / release);
        x = std::clamp(x, 0.0f, 1.0f);
        g *= x * x * (3.0f - 2.0f * x);
    }
    return g;
}

float shortCue(double lt, double len, float (*gen)(double)) {
    return gen(lt) * cueEnv(lt, len, 0.005, std::min(0.05, len * 0.4));
}

int g_checks = 0;
int g_failed = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("  FAIL: %s\n", what.c_str());
    }
}

bool nearf(float a, float b, float tol = 1e-4f) {
    return std::fabs(a - b) <= tol;
}

float normDeg(float d) {
    d = std::fmod(d, 360.0f);
    if (d < 0.0f) d += 360.0f;
    return d;
}

float angleDelta(float a, float b) {
    const float d = std::fabs(normDeg(a) - normDeg(b));
    return d > 180.0f ? 360.0f - d : d;
}

Features featuresOf(float centroid, float flatness, float lowRatio, float airRatio) {
    Features f;
    f.centroid = centroid;
    f.flatness = flatness;
    f.lowRatio = lowRatio;
    f.airRatio = airRatio;
    f.highRatio = std::clamp(1.0f - lowRatio, 0.0f, 1.0f);
    f.peakDb = -20.0f;
    return f;
}

// ---------------------------------------------------------------------------
// Classifier
// ---------------------------------------------------------------------------

void testClassifierProfiles() {
    std::printf("classifier: ability profiles / routes\n");
    struct Profile {
        AbilityType type;
        float centroid; // normalised 0..1
        float flatness;
        float low;
        float air;
    };
    const Profile profiles[] = {
        { AbilityType::Flash,    0.84f, 0.50f, 0.18f, 0.62f },
        { AbilityType::Blind,    0.56f, 0.20f, 0.10f, 0.08f },
        { AbilityType::Pull,     0.40f, 0.55f, 0.50f, 0.02f },
        { AbilityType::Smoke,    0.88f, 0.70f, 0.02f, 0.78f },
        { AbilityType::Molly,    0.52f, 0.55f, 0.24f, 0.18f },
        { AbilityType::Concuss,  0.52f, 0.35f, 0.10f, 0.06f },
        { AbilityType::Reveal,   0.80f, 0.05f, 0.03f, 0.50f },
        { AbilityType::Heal,     0.54f, 0.04f, 0.05f, 0.04f },
        { AbilityType::Barrier,  0.42f, 0.05f, 0.45f, 0.02f },
        { AbilityType::Slow,     0.70f, 0.62f, 0.04f, 0.45f },
        { AbilityType::Mobility, 0.56f, 0.55f, 0.06f, 0.14f },
    };
    for (const Profile& p : profiles) {
        const Features f = featuresOf(p.centroid * 5.0f, p.flatness, p.low, p.air);
        const AbilityType got = classifyAbilityProfile(f);
        check(got == p.type, std::string("profile -> ") + abilityTypeName(p.type) + " (got " +
                                 abilityTypeName(got) + ")");
    }

    const float gate = -55.0f;
    {
        const Classification c = classifySound(featuresOf(2.7f, 0.7f, 0.45f, 0.30f), gate, false);
        check(c.cls == SoundClass::Gunshot, "broadband low+high transient -> Gunshot");
    }
    {
        const Classification c = classifySound(featuresOf(1.0f, 0.15f, 0.92f, 0.01f), gate, false);
        check(c.cls == SoundClass::Footstep, "low thump -> Footstep");
    }
    {
        const Classification c = classifySound(featuresOf(1.0f, 0.2f, 0.9f, 0.01f), gate, true);
        check(c.cls == SoundClass::Footstep, "footstep after gunshot is not an Impact");
    }
    {
        const Classification c = classifySound(featuresOf(3.6f, 0.45f, 0.08f, 0.20f), gate, false);
        check(c.cls == SoundClass::Reload, "metallic mid-high click -> Reload");
    }
    {
        const Classification c = classifySound(featuresOf(3.8f, 0.5f, 0.05f, 0.6f), gate, true);
        check(c.cls == SoundClass::Impact, "air-only transient right after gunshot -> Impact");
    }
    {
        const Classification c = classifySound(featuresOf(3.8f, 0.5f, 0.05f, 0.6f), gate, false);
        check(c.cls == SoundClass::Ability, "air-only transient without prior gunshot -> Ability");
    }
    {
        const Classification c = classifySound(featuresOf(3.0f, 0.0f, 0.0f, 0.0f), gate, false);
        check(c.cls == SoundClass::Ability, "tonal mid cue -> Ability");
        check(c.ability == AbilityType::Heal, "tonal mid cue maps to Heal (not Reload)");
    }
    {
        // Equal energy in bands 3..5: 18% low, 20% band3, 62% band5 is close to
        // the Flash profile; in particular it must not become Smoke.
        const Classification c = classifySound(featuresOf(3.88f, 0.52f, 0.18f, 0.62f), gate, false);
        check(c.cls == SoundClass::Ability, "flash-like spectrum -> Ability");
        check(c.ability == AbilityType::Flash, "flash-like spectrum -> Flash subclass");
    }
}

// ---------------------------------------------------------------------------
// Synthetic audio rig
// ---------------------------------------------------------------------------

struct Rig {
    int channels = 2;
    Analyzer analyzer;
    SampleRing ring;
    Settings settings;
    double now = 0.0;

    Rig(int ch, uint32_t mask, const Settings& s)
        : channels(ch), settings(s) {
        ring.reset(1u << 22);
        analyzer.configure(kSampleRate, channels, mask);
    }

    // sampleAt(secondsSinceStart, out[channels]) fills one frame.
    template <typename F>
    void feed(double seconds, F sampleAt,
              const std::function<void(const RadarSnapshot&, double)>& onFrame = {}) {
        const size_t total = static_cast<size_t>(std::llround(seconds * kSampleRate));
        const size_t chunk = 480; // 10 ms control-loop tick
        std::vector<float> buf(chunk * static_cast<size_t>(channels), 0.0f);
        size_t done = 0;
        while (done < total) {
            const size_t n = std::min(chunk, total - done);
            for (size_t i = 0; i < n; ++i) {
                sampleAt(static_cast<double>(done + i) / kSampleRate,
                         &buf[i * static_cast<size_t>(channels)]);
            }
            const size_t samples = n * static_cast<size_t>(channels);
            size_t written = 0;
            while (written < samples) {
                const size_t w = ring.write(buf.data() + written, samples - written);
                if (w == 0) break;
                written += w;
            }
            now += static_cast<double>(n) / kSampleRate;
            analyzer.process(ring, settings, now, false);
            if (onFrame) onFrame(analyzer.snapshot(), now);
            done += n;
        }
    }
};

float gunshotLow(double lt) {
    return 0.35f * std::sin(2.0f * kPi * 220.0f * static_cast<float>(lt));
}

float gunshotHigh(double lt) {
    float s = 0.0f;
    for (int k = 0; k < 6; ++k) {
        const float f = 5000.0f + 700.0f * static_cast<float>(k);
        s += 0.16f * std::sin(2.0f * kPi * f * static_cast<float>(lt) + 0.6f * static_cast<float>(k));
    }
    return s;
}

// Flash-profile cue: 18% band 1, 20% band 3, 62% band 5.
float flashCue(double lt) {
    const float t = static_cast<float>(lt);
    float s = 0.0f;
    s += 0.105f * std::sin(2.0f * kPi * 220.0f * t);
    s += 0.105f * std::sin(2.0f * kPi * 320.0f * t);
    s += 0.111f * std::sin(2.0f * kPi * 2800.0f * t);
    s += 0.111f * std::sin(2.0f * kPi * 3300.0f * t);
    s += 0.195f * std::sin(2.0f * kPi * 11200.0f * t);
    s += 0.195f * std::sin(2.0f * kPi * 12800.0f * t);
    return s;
}

// Tonal mid cue classified as Heal: energy confined to band 3.
float healCue(double lt) {
    const float t = static_cast<float>(lt);
    float s = 0.0f;
    s += 0.22f * std::sin(2.0f * kPi * 1900.0f * t);
    s += 0.22f * std::sin(2.0f * kPi * 2100.0f * t);
    s += 0.22f * std::sin(2.0f * kPi * 2300.0f * t);
    s += 0.22f * std::sin(2.0f * kPi * 2500.0f * t);
    return s;
}

void testGunshotAnchoringAndImpact() {
    std::printf("audio: gunshot anchors to shooter, impact suppressed\n");
    Settings s;

    auto stereoSignal = [](double t, float* out) {
        out[0] = out[1] = 0.0f;
        if (t >= 0.45 && t < 0.63) {
            const float lt = static_cast<float>(t - 0.45);
            const float env = cueEnv(lt, 0.18, 0.004, 0.07);
            const float low = gunshotLow(lt) * env;
            const float hi = gunshotHigh(lt) * env;
            // Muzzle boom on the left, crack/noise on the right.
            out[0] = low + hi * 0.07f;
            out[1] = low * 0.10f + hi;
        }
    };
    {
        Rig rig(2, 0, s);
        bool sawGun = false;
        SoundEvent gun;
        rig.feed(1.0, stereoSignal, [&](const RadarSnapshot& snap, double) {
            for (const SoundEvent& e : snap.events) {
                if (!sawGun && e.cls == SoundClass::Gunshot) {
                    sawGun = true;
                    gun = e;
                }
            }
        });
        check(sawGun, "stereo gunshot detected");
        if (sawGun) {
            check(gun.ability == AbilityType::Generic, "gunshot has generic ability");
            check(gun.stereo, "stereo event flagged as stereo");
            check(angleDelta(gun.angleDeg, -88.2f) < 18.0f,
                  "gunshot points to low-band muzzle side (left), got " + std::to_string(gun.angleDeg));
            check(angleDelta(gun.angleDeg, 89.0f) > 90.0f, "gunshot does not point to high-band crack side");
        }
    }

    // Gunshot followed 170 ms later by a pure high-frequency whiz from the right.
    auto whizSignal = [](double t, float* out) {
        out[0] = out[1] = 0.0f;
        if (t >= 0.45 && t < 0.63) {
            const float lt = static_cast<float>(t - 0.45);
            const float env = cueEnv(lt, 0.18, 0.004, 0.07);
            const float low = gunshotLow(lt) * env;
            const float hi = gunshotHigh(lt) * env;
            out[0] = low + hi * 0.07f;
            out[1] = low * 0.10f + hi;
        } else if (t >= 0.80 && t < 0.87) {
            const float lt = static_cast<float>(t - 0.80);
            const float env = cueEnv(lt, 0.07, 0.004, 0.025);
            float hi = 0.0f;
            for (int k = 0; k < 5; ++k) {
                hi += 0.12f * std::sin(2.0f * kPi * (5200.0f + 600.0f * static_cast<float>(k)) * lt);
            }
            hi *= env;
            out[0] = hi * 0.05f;
            out[1] = hi;
        }
    };

    {
        Rig rig(2, 0, s); // Impact hidden by default
        int gunCount = 0;
        int impactCount = 0;
        int whizDirectional = 0;
        rig.feed(1.2, whizSignal, [&](const RadarSnapshot& snap, double) {
            for (const SoundEvent& e : snap.events) {
                if (e.cls == SoundClass::Gunshot) ++gunCount;
                if (e.cls == SoundClass::Impact) ++impactCount;
                if (e.cls != SoundClass::Gunshot && angleDelta(e.angleDeg, 88.0f) < 30.0f) {
                    ++whizDirectional;
                }
            }
        });
        check(gunCount > 0, "gunshot present before whiz");
        check(impactCount == 0, "whiz hidden by default (Impact class off)");
        check(whizDirectional == 0, "whiz not misclassified as a directional ability/gunshot");
    }
    {
        Settings shown = s;
        shown.classEnabled[static_cast<int>(SoundClass::Impact)] = true;
        Rig rig(2, 0, shown);
        bool sawImpact = false;
        SoundEvent impact;
        rig.feed(1.2, whizSignal, [&](const RadarSnapshot& snap, double) {
            for (const SoundEvent& e : snap.events) {
                if (!sawImpact && e.cls == SoundClass::Impact) {
                    sawImpact = true;
                    impact = e;
                }
            }
        });
        check(sawImpact, "whiz surfaces as Impact when its class is enabled");
        if (sawImpact) {
            check(angleDelta(impact.angleDeg, 88.0f) < 18.0f,
                  "impact cue keeps its own direction (right), got " + std::to_string(impact.angleDeg));
        }
    }
}

constexpr uint32_t kMask71 = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER |
                             SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT |
                             SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT;

void testDirectionPrecision() {
    std::printf("audio: pinpoint direction accuracy / block width\n");
    Settings s;

    // 7.1 across two front speakers: power ratio 0.30^2 : 0.58^2 sits at 30 deg.
    auto frontArc = [](double t, float* out) {
        for (int c = 0; c < 8; ++c) out[c] = 0.0f;
        if (t >= 0.45 && t < 0.57) {
            const float cue = 0.45f * shortCue(t - 0.45, 0.12, flashCue);
            out[0] = cue * 0.30f; // FL (315 deg)
            out[1] = cue * 0.58f; // FR (45 deg)
        }
    };
    {
        Rig rig(8, kMask71, s);
        SoundEvent ev;
        bool saw = false;
        rig.feed(0.85, frontArc, [&](const RadarSnapshot& snap, double) {
            for (const SoundEvent& e : snap.events) {
                if (!saw && e.cls == SoundClass::Ability) { saw = true; ev = e; }
            }
        });
        check(saw, "7.1 front-arc cue detected");
        if (saw) {
            check(angleDelta(ev.angleDeg, 30.0f) < 2.0f,
                  "7.1 cue sits on the exact inter-speaker bearing (30 deg), got " + std::to_string(ev.angleDeg));
            check(ev.uncertaintyDeg >= 1.4f && ev.uncertaintyDeg <= 3.2f,
                  "7.1 block half-width is pinpoint (1.4..3.2 deg), got " + std::to_string(ev.uncertaintyDeg));
        }
    }

    // 7.1 surround between back-right (135) and back-left (225): ~160 deg.
    auto backArc = [](double t, float* out) {
        for (int c = 0; c < 8; ++c) out[c] = 0.0f;
        if (t >= 0.45 && t < 0.57) {
            const float cue = 0.45f * shortCue(t - 0.45, 0.12, flashCue);
            out[4] = cue * 0.375f; // BL (225 deg)
            out[5] = cue * 0.550f; // BR (135 deg)
        }
    };
    {
        Rig rig(8, kMask71, s);
        SoundEvent ev;
        bool saw = false;
        rig.feed(0.85, backArc, [&](const RadarSnapshot& snap, double) {
            for (const SoundEvent& e : snap.events) {
                if (!saw && e.cls == SoundClass::Ability) { saw = true; ev = e; }
            }
        });
        check(saw, "7.1 rear-arc cue detected");
        if (saw) {
            check(angleDelta(ev.angleDeg, 160.0f) < 2.0f,
                  "7.1 rear cue sits at 160 deg, got " + std::to_string(ev.angleDeg));
            check(ev.uncertaintyDeg <= 3.2f, "7.1 rear block is pinpoint, got " + std::to_string(ev.uncertaintyDeg));
        }
    }

    // Stereo pan 0.35 -> +31.5 deg, plus a steady low noise floor.
    auto stereoPan = [](double t, float* out) {
        out[0] = out[1] = 0.0f;
        float noise = 0.008f * std::sin(2.0f * kPi * 170.0f * static_cast<float>(t)) +
                      0.003f * std::sin(2.0f * kPi * 610.0f * static_cast<float>(t) + 1.3f);
        if (t >= 0.45 && t < 0.57) {
            const float cue = 0.45f * shortCue(t - 0.45, 0.12, flashCue);
            out[0] = cue * 0.65f + noise;
            out[1] = cue * 1.35f + noise;
        } else {
            out[0] = noise;
            out[1] = noise;
        }
    };
    {
        Rig rig(2, 0, s);
        SoundEvent ev;
        bool saw = false;
        rig.feed(0.85, stereoPan, [&](const RadarSnapshot& snap, double) {
            for (const SoundEvent& e : snap.events) {
                if (!saw && e.cls == SoundClass::Ability) { saw = true; ev = e; }
            }
        });
        check(saw, "stereo pan cue detected");
        if (saw) {
            check(angleDelta(ev.angleDeg, 31.5f) < 2.5f,
                  "stereo cue lands on the exact pan bearing (31.5 deg), got " + std::to_string(ev.angleDeg));
            check(ev.uncertaintyDeg >= 2.7f && ev.uncertaintyDeg <= 5.5f,
                  "stereo block half-width is narrow (2.7..5.5 deg), got " + std::to_string(ev.uncertaintyDeg));
        }
    }
}

void testAbilityThrowerAnchor() {
    std::printf("audio: ability thrower anchor / effect suppression\n");
    // Thrower cue from the left, effect cue from the right 430 ms later.
    auto signal = [](double t, float* out) {
        out[0] = out[1] = 0.0f;
        if (t >= 0.45 && t < 0.57) {
            const float cue = shortCue(t - 0.45, 0.12, flashCue);
            out[0] = cue;
            out[1] = cue * 0.06f;
        } else if (t >= 0.88 && t < 1.00) {
            const float cue = shortCue(t - 0.88, 0.12, flashCue);
            out[0] = cue * 0.06f;
            out[1] = cue;
        }
    };

    {
        Settings s;
        Rig rig(2, 0, s);
        bool sawWarning = false;
        rig.feed(1.3, signal, [&](const RadarSnapshot& snap, double) {
            if (snap.antiFlash.active) sawWarning = true;
        });
        const auto& events = rig.analyzer.snapshot().events;
        std::vector<SoundEvent> abilities;
        for (const SoundEvent& e : events) {
            if (e.cls == SoundClass::Ability) abilities.push_back(e);
        }
        check(abilities.size() == 1, "anchored cast yields one ability indicator, got " +
                                         std::to_string(abilities.size()));
        if (abilities.size() == 1) {
            const SoundEvent& a = abilities[0];
            check(a.ability == AbilityType::Flash, "subclass preserved as Flash");
            check(angleDelta(a.angleDeg, -89.4f) < 15.0f,
                  "anchor stays at thrower (left), got " + std::to_string(a.angleDeg));
            check(a.abilityEffect, "anchor marked as having merged its effect cue");
            check(a.castAnchor, "anchor flagged as cast origin");
            check(a.chainId != 0, "anchor carries chain id");
        }
        check(!sawWarning, "side flash outside front cone does not fire anti-flash");
    }
    {
        Settings s;
        s.abilitySuppressEffects = false;
        Rig rig(2, 0, s);
        rig.feed(1.3, signal);
        int anchor = 0;
        int effect = 0;
        for (const SoundEvent& e : rig.analyzer.snapshot().events) {
            if (e.cls != SoundClass::Ability) continue;
            if (e.castAnchor && e.chainId != 0) {
                ++anchor;
                check(angleDelta(e.angleDeg, -89.4f) < 15.0f, "anchor still at thrower with effects shown");
            } else if (e.abilityEffect && e.chainId == 0) {
                ++effect;
                check(angleDelta(e.angleDeg, 89.4f) < 15.0f, "effect indicator keeps effect direction");
            }
        }
        check(anchor == 1 && effect == 1, "anchor + effect indicators when effect suppression is off");
    }
    {
        Settings s;
        s.abilityThrowerAnchor = false;
        Rig rig(2, 0, s);
        rig.feed(1.3, signal);
        int count = 0;
        bool left = false;
        bool right = false;
        for (const SoundEvent& e : rig.analyzer.snapshot().events) {
            if (e.cls != SoundClass::Ability) continue;
            ++count;
            if (angleDelta(e.angleDeg, -89.4f) < 15.0f) left = true;
            if (angleDelta(e.angleDeg, 89.4f) < 15.0f) right = true;
        }
        check(count == 2, "anchoring off shows both cues separately, got " + std::to_string(count));
        check(left && right, "separate cues keep thrower and effect directions");
    }
}

void testAntiFlash() {
    std::printf("audio: pre-flash warning front cone\n");
    constexpr uint32_t kMask71 = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER |
                                 SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT |
                                 SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT;

    auto cueInChannel = [](int channel, double start, double len, float (*gen)(double)) {
        return [channel, start, len, gen](double t, float* out) {
            for (int c = 0; c < 8; ++c) out[c] = 0.0f;
            if (t >= start && t < start + len) {
                out[channel] = 0.6f * shortCue(t - start, len, gen);
            }
        };
    };

    {
        // Front centre flash: warning must fire, only after the cue, with the
        // lead time from settings, and the anchor event must exist.
        Settings s;
        Rig rig(8, kMask71, s);
        bool sawWarning = false;
        double firstWarningAt = -1.0;
        rig.feed(0.80, cueInChannel(2, 0.45, 0.12, flashCue), [&](const RadarSnapshot& snap, double t) {
            if (snap.antiFlash.active) {
                if (!sawWarning) firstWarningAt = t;
                sawWarning = true;
            }
        });
        const RadarSnapshot& snap = rig.analyzer.snapshot();
        check(sawWarning, "front flash cue raises anti-flash warning");
        check(firstWarningAt >= 0.45 && firstWarningAt <= 0.55,
              "warning fired from the cue itself, at t=" + std::to_string(firstWarningAt));
        check(snap.antiFlash.active, "warning still active shortly after cue");
        check(angleDelta(snap.antiFlash.angleDeg, 0.0f) < 12.0f,
              "warning dial points at flash, got " + std::to_string(snap.antiFlash.angleDeg));
        check(nearf(static_cast<float>((snap.antiFlash.until - snap.antiFlash.start) * 1000.0),
                    450.0f, 2.0f),
              "warning duration equals leadMs");
        bool eventOk = false;
        for (const SoundEvent& e : snap.events) {
            if (e.cls == SoundClass::Ability && e.ability == AbilityType::Flash && e.castAnchor) {
                eventOk = angleDelta(e.angleDeg, 0.0f) < 12.0f;
            }
        }
        check(eventOk, "front Flash event anchored ahead as cast origin");
    }
    {
        // Back-right flash: no warning while the front requirement is on.
        Settings s;
        Rig rig(8, kMask71, s);
        bool sawWarning = false;
        rig.feed(0.80, cueInChannel(5, 0.45, 0.12, flashCue), [&](const RadarSnapshot& snap, double) {
            if (snap.antiFlash.active) sawWarning = true;
        });
        check(!sawWarning, "flash behind the player does not raise anti-flash warning");
        bool sawFlash = false;
        for (const SoundEvent& e : rig.analyzer.snapshot().events) {
            if (e.cls == SoundClass::Ability && e.ability == AbilityType::Flash) {
                sawFlash = angleDelta(e.angleDeg, 135.0f) < 15.0f;
            }
        }
        check(sawFlash, "back-right flash indicator still points to 135 degrees");
    }
    {
        // Same back cue with the front requirement disabled.
        Settings s;
        s.antiFlashRequireFront = false;
        Rig rig(8, kMask71, s);
        bool sawWarning = false;
        float warnAngle = 0.0f;
        rig.feed(0.80, cueInChannel(5, 0.45, 0.12, flashCue), [&](const RadarSnapshot& snap, double) {
            if (snap.antiFlash.active) {
                sawWarning = true;
                warnAngle = snap.antiFlash.angleDeg;
            }
        });
        check(sawWarning, "warning fires behind when requireFront is off");
        check(angleDelta(warnAngle, 135.0f) < 15.0f, "warning dial follows the flash direction");
    }
    {
        // Warning disabled.
        Settings s;
        s.antiFlashEnabled = false;
        Rig rig(8, kMask71, s);
        bool sawWarning = false;
        rig.feed(0.80, cueInChannel(2, 0.45, 0.12, flashCue), [&](const RadarSnapshot& snap, double) {
            if (snap.antiFlash.active) sawWarning = true;
        });
        check(!sawWarning, "anti-flash disabled suppresses the warning");
    }
    {
        // triggerOnCast off: a lone cast cue must not warn (waits for follow-up).
        Settings s;
        s.antiFlashTriggerOnCast = false;
        Rig rig(8, kMask71, s);
        bool sawWarning = false;
        rig.feed(0.80, cueInChannel(2, 0.45, 0.12, flashCue), [&](const RadarSnapshot& snap, double) {
            if (snap.antiFlash.active) sawWarning = true;
        });
        check(!sawWarning, "triggerOnCast=false waits for an effect cue");
    }
    {
        // Tighter cone excludes an off-centre flash that the 75 degree default
        // would have included: channel 1 (front-right, 45 degrees).
        Settings s;
        s.antiFlashConeDeg = 30.0f;
        Rig rig(8, kMask71, s);
        bool sawWarning = false;
        rig.feed(0.80, cueInChannel(1, 0.45, 0.12, flashCue), [&](const RadarSnapshot& snap, double) {
            if (snap.antiFlash.active) sawWarning = true;
        });
        check(!sawWarning, "coneDeg=30 excludes a 45 degree flash");
        check(rig.analyzer.snapshot().antiFlash.seq == 0, "no warning state was recorded");
    }
    {
        Settings s;
        s.antiFlashConeDeg = 60.0f;
        Rig rig(8, kMask71, s);
        bool sawWarning = false;
        rig.feed(0.80, cueInChannel(1, 0.45, 0.12, flashCue), [&](const RadarSnapshot& snap, double) {
            if (snap.antiFlash.active) sawWarning = true;
        });
        check(sawWarning, "coneDeg=60 includes a 45 degree flash");
    }
    {
        // Non-flash ability (Heal) in front must not raise the warning.
        Settings s;
        Rig rig(8, kMask71, s);
        bool sawWarning = false;
        rig.feed(0.80, cueInChannel(2, 0.45, 0.12, healCue), [&](const RadarSnapshot& snap, double) {
            if (snap.antiFlash.active) sawWarning = true;
        });
        check(!sawWarning, "Heal cue does not trigger anti-flash");
        bool sawHeal = false;
        for (const SoundEvent& e : rig.analyzer.snapshot().events) {
            if (e.cls == SoundClass::Ability && e.ability == AbilityType::Heal) sawHeal = true;
        }
        check(sawHeal, "Heal cue surfaces as Ability/Heal");
    }
    {
        // Manual test warning ignores the front check (used by the UI button).
        Settings s;
        Rig rig(8, kMask71, s);
        rig.feed(0.05, [](double, float* out) {
            for (int c = 0; c < 8; ++c) out[c] = 0.0f;
        });
        rig.analyzer.testAntiFlash(rig.now, 123.0f);
        const RadarSnapshot& snap = rig.analyzer.snapshot();
        check(snap.antiFlash.active, "testAntiFlash activates the warning");
        check(angleDelta(snap.antiFlash.angleDeg, 123.0f) < 0.5f, "testAntiFlash uses the requested angle");
    }
}

struct DemoRun {
    bool warningSeen = false;
    std::vector<SoundClass> classes;
    std::vector<AbilityType> abilities;
    std::map<uint32_t, SoundEvent> chains;
    bool sawImpact = false;
    SoundEvent impact;
};

void runDemo(const Settings& s, double seconds, DemoRun& out) {
    Analyzer analyzer;
    analyzer.configure(kSampleRate, 2, 0);
    SampleRing ring;
    ring.reset(1u << 16);
    double now = 0.0;
    out = DemoRun{};
    const double dt = 1.0 / 60.0;
    const int ticks = static_cast<int>(seconds * 60.0);
    for (int i = 0; i < ticks; ++i) {
        now += dt;
        analyzer.process(ring, s, now, true);
        const RadarSnapshot& snap = analyzer.snapshot();
        if (snap.antiFlash.active) out.warningSeen = true;
        for (const SoundEvent& e : snap.events) {
            if (std::find(out.classes.begin(), out.classes.end(), e.cls) == out.classes.end()) {
                out.classes.push_back(e.cls);
            }
            if (e.cls == SoundClass::Ability &&
                std::find(out.abilities.begin(), out.abilities.end(), e.ability) == out.abilities.end()) {
                out.abilities.push_back(e.ability);
            }
            if (e.cls == SoundClass::Ability && e.chainId != 0) {
                out.chains[e.chainId] = e;
            }
            if (e.cls == SoundClass::Impact) {
                out.sawImpact = true;
                out.impact = e;
            }
        }
    }
}

bool hasClass(const DemoRun& r, SoundClass c) {
    return std::find(r.classes.begin(), r.classes.end(), c) != r.classes.end();
}

bool hasAbility(const DemoRun& r, AbilityType a) {
    return std::find(r.abilities.begin(), r.abilities.end(), a) != r.abilities.end();
}

void testDemoMode() {
    std::printf("demo: synthetic tour covers vocabulary, anchoring and warning\n");
    Settings s;
    DemoRun run;
    runDemo(s, 15.0, run);
    check(run.warningSeen, "demo triggers a pre-flash warning");
    for (SoundClass c : { SoundClass::Footstep, SoundClass::Gunshot, SoundClass::Reload,
                          SoundClass::Ability, SoundClass::Unknown }) {
        check(hasClass(run, c), std::string("demo shows ") + soundClassName(c));
    }
    for (AbilityType a : { AbilityType::Flash, AbilityType::Blind, AbilityType::Pull, AbilityType::Molly,
                           AbilityType::Concuss, AbilityType::Reveal, AbilityType::Heal,
                           AbilityType::Barrier, AbilityType::Slow, AbilityType::Mobility }) {
        check(hasAbility(run, a), std::string("demo shows ability ") + abilityTypeName(a));
    }
    check(std::find(run.abilities.begin(), run.abilities.end(), AbilityType::Smoke) == run.abilities.end(),
          "demo hides Smoke while its subclass toggle is off");
    check(std::find(run.classes.begin(), run.classes.end(), SoundClass::Impact) == run.classes.end() &&
              !run.sawImpact,
          "demo hides Impact while its class toggle is off");

    // Every Flash cast must keep its thrower angle and mark its effect merged;
    // the tour has one front (20 deg) and one behind (190 deg) Flash cast.
    int flashChains = 0;
    bool frontCast = false;
    bool backCast = false;
    bool mergedOk = true;
    for (const auto& [id, e] : run.chains) {
        (void)id;
        if (e.ability != AbilityType::Flash) continue;
        ++flashChains;
        mergedOk = mergedOk && e.castAnchor && e.abilityEffect && e.cls == SoundClass::Ability;
        if (angleDelta(e.angleDeg, 20.0f) < 1.0f) frontCast = true;
        if (angleDelta(e.angleDeg, 190.0f) < 1.0f) backCast = true;
    }
    check(flashChains >= 2, "demo emits Flash cast anchors, got " + std::to_string(flashChains));
    check(frontCast && backCast, "front and behind Flash anchors keep their cast angles");
    check(mergedOk, "every demo Flash anchor stayed at the thrower and merged its effect cue");

    Settings allOn = s;
    allOn.abilityEnabled[static_cast<int>(AbilityType::Smoke)] = true;
    allOn.classEnabled[static_cast<int>(SoundClass::Impact)] = true;
    DemoRun runAll;
    runDemo(allOn, 15.0, runAll);
    check(hasAbility(runAll, AbilityType::Smoke), "demo shows Smoke once its subclass toggle is on");
    check(hasClass(runAll, SoundClass::Impact), "demo shows Impact once its class toggle is on");
    check(runAll.sawImpact && angleDelta(runAll.impact.angleDeg, 90.0f) < 10.0f,
          "demo Impact indicator points at its own (90 deg) direction");
}

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------

std::wstring readEnv(const wchar_t* name) {
    wchar_t buf[32768];
    const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
    return n > 0 && n < std::size(buf) ? std::wstring(buf, n) : std::wstring();
}

void testConfig() {
    std::printf("config: defaults, round-trip, presets, legacy migration\n");
    const std::wstring oldAppData = readEnv(L"APPDATA");
    const std::filesystem::path temp =
        std::filesystem::temp_directory_path() / (L"valoradar-tests-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::remove_all(temp, ec);
    std::filesystem::create_directories(temp, ec);
    SetEnvironmentVariableW(L"APPDATA", temp.c_str());

    {
        const Settings d;
        check(d.classEnabled[static_cast<int>(SoundClass::Impact)] == false, "Impact hidden by default");
        check(d.classEnabled[static_cast<int>(SoundClass::Gunshot)] == true, "Gunshot visible by default");
        check(d.abilityEnabled[static_cast<int>(AbilityType::Smoke)] == false, "Smoke hidden by default");
        check(d.abilityEnabled[static_cast<int>(AbilityType::Flash)] == true, "Flash visible by default");
        check(d.gunshotShooterOnly, "shooter anchoring on by default");
        check(d.gunshotDirBandMax == 2, "muzzle direction uses bands 0..2 by default");
        check(d.abilityThrowerAnchor, "thrower anchoring on by default");
        check(d.abilitySuppressEffects, "effect suppression on by default");
        check(d.icons, "icons on by default");
        check(d.iconStyle == 0, "badge icon style default");
        check(nearf(d.iconScale, 1.0f), "icon scale default");
        check(nearf(d.indicatorWidth, 1.0f), "indicator width defaults to pinpoint 1.0x");
        check(d.indicatorNeedle, "precision needle on by default");
        check(d.antiFlashEnabled, "anti-flash on by default");
        check(d.antiFlashRequireFront, "anti-flash front requirement on by default");
        check(d.antiFlashTriggerOnCast, "anti-flash triggers on cast by default");
        check(d.antiFlashIncludeBlind, "anti-flash includes Blind by default");
        check(nearf(d.antiFlashConeDeg, 75.0f), "anti-flash cone default 75");
        check(d.antiFlashLeadMs == 450, "anti-flash lead default 450 ms");
        check(d.antiFlashMinIntervalMs == 200, "anti-flash min interval default 200 ms");
        check(d.antiFlashBanner && d.antiFlashEdge && d.antiFlashPulse, "anti-flash visuals on by default");
    }

    Settings s = defaultSettings();
    // Sound classes and ability subclasses.
    const bool classes[static_cast<int>(SoundClass::Count)] = { true, false, true, true, true, false };
    for (int i = 0; i < static_cast<int>(SoundClass::Count); ++i) s.classEnabled[i] = classes[i];
    const bool abilities[static_cast<int>(AbilityType::Count)] = {
        false, true, false, true, false, true, false, true, false, true, false, true
    };
    for (int i = 0; i < static_cast<int>(AbilityType::Count); ++i) s.abilityEnabled[i] = abilities[i];
    // Gunshot / ability anchoring.
    s.gunshotShooterOnly = false;
    s.gunshotDirBandMax = 3;
    s.impactSuppressMs = 321.0f;
    s.abilityThrowerAnchor = false;
    s.abilitySuppressEffects = false;
    s.abilityChainMs = 777.0f;
    // Anti-flash.
    s.antiFlashEnabled = false;
    s.antiFlashIncludeBlind = false;
    s.antiFlashTriggerOnCast = false;
    s.antiFlashRequireFront = false;
    s.antiFlashConeDeg = 42.5f;
    s.antiFlashLeadMs = 612;
    s.antiFlashMinIntervalMs = 345;
    s.antiFlashBanner = false;
    s.antiFlashEdge = false;
    s.antiFlashPulse = false;
    s.antiFlashScale = 1.35f;
    // Icons and unrelated radar fields.
    s.icons = false;
    s.iconStyle = 1;
    s.iconScale = 1.6f;
    s.indicatorWidth = 2.25f;
    s.indicatorNeedle = false;
    s.style = 0;
    s.radarSize = 420;
    s.lifetime = 2.2f;
    // Colours.
    const float smokeCol[4] = { 0.11f, 0.22f, 0.33f, 0.44f };
    const float flashCol[4] = { 0.91f, 0.82f, 0.73f, 0.64f };
    const float antiCol[4] = { 0.95f, 0.15f, 0.25f, 0.85f };
    const float impactCol[4] = { 0.55f, 0.45f, 0.35f, 0.75f };
    for (int k = 0; k < 4; ++k) {
        s.colAbilityType[static_cast<int>(AbilityType::Smoke)][k] = smokeCol[k];
        s.colAbilityType[static_cast<int>(AbilityType::Flash)][k] = flashCol[k];
        s.colAntiFlash[k] = antiCol[k];
        s.colImpact[k] = impactCol[k];
    }

    check(config::save(s, config::settingsPath()), "settings saved to temp APPDATA");
    Settings loaded = defaultSettings();
    check(config::load(loaded, config::settingsPath()), "settings loaded back");
    for (int i = 0; i < static_cast<int>(SoundClass::Count); ++i) {
        check(loaded.classEnabled[i] == classes[i], "classEnabled[" + std::to_string(i) + "] round-trip");
    }
    for (int i = 0; i < static_cast<int>(AbilityType::Count); ++i) {
        check(loaded.abilityEnabled[i] == abilities[i], "abilityEnabled[" + std::to_string(i) + "] round-trip");
    }
    check(!loaded.gunshotShooterOnly, "gunshotShooterOnly round-trip");
    check(loaded.gunshotDirBandMax == 3, "gunshotDirBandMax round-trip");
    check(nearf(loaded.impactSuppressMs, 321.0f), "impactSuppressMs round-trip");
    check(!loaded.abilityThrowerAnchor, "abilityThrowerAnchor round-trip");
    check(!loaded.abilitySuppressEffects, "abilitySuppressEffects round-trip");
    check(nearf(loaded.abilityChainMs, 777.0f), "abilityChainMs round-trip");
    check(!loaded.antiFlashEnabled, "antiFlashEnabled round-trip");
    check(!loaded.antiFlashIncludeBlind, "antiFlashIncludeBlind round-trip");
    check(!loaded.antiFlashTriggerOnCast, "antiFlashTriggerOnCast round-trip");
    check(!loaded.antiFlashRequireFront, "antiFlashRequireFront round-trip");
    check(nearf(loaded.antiFlashConeDeg, 42.5f), "antiFlashConeDeg round-trip");
    check(loaded.antiFlashLeadMs == 612, "antiFlashLeadMs round-trip");
    check(loaded.antiFlashMinIntervalMs == 345, "antiFlashMinIntervalMs round-trip");
    check(!loaded.antiFlashBanner, "antiFlashBanner round-trip");
    check(!loaded.antiFlashEdge, "antiFlashEdge round-trip");
    check(!loaded.antiFlashPulse, "antiFlashPulse round-trip");
    check(nearf(loaded.antiFlashScale, 1.35f), "antiFlashScale round-trip");
    check(!loaded.icons, "icons round-trip");
    check(loaded.iconStyle == 1, "iconStyle round-trip");
    check(nearf(loaded.iconScale, 1.6f), "iconScale round-trip");
    check(nearf(loaded.indicatorWidth, 2.25f), "indicatorWidth round-trip");
    check(!loaded.indicatorNeedle, "indicatorNeedle round-trip");
    check(loaded.style == 0 && loaded.radarSize == 420, "existing radar fields round-trip");
    check(nearf(loaded.lifetime, 2.2f), "existing lifetime field round-trip");
    bool colorsOk = true;
    for (int k = 0; k < 4; ++k) {
        colorsOk = colorsOk &&
            nearf(loaded.colAbilityType[static_cast<int>(AbilityType::Smoke)][k], smokeCol[k]) &&
            nearf(loaded.colAbilityType[static_cast<int>(AbilityType::Flash)][k], flashCol[k]) &&
            nearf(loaded.colAntiFlash[k], antiCol[k]) && nearf(loaded.colImpact[k], impactCol[k]);
    }
    check(colorsOk, "per-ability, anti-flash and impact colours round-trip");

    // Presets use the same schema.
    check(config::savePreset(s, "Test Preset"), "preset saved");
    Settings presetLoaded = defaultSettings();
    check(config::loadPreset(presetLoaded, "Test Preset"), "preset loaded");
    check(!presetLoaded.icons && presetLoaded.iconStyle == 1 &&
              nearf(presetLoaded.iconScale, 1.6f) &&
              nearf(presetLoaded.indicatorWidth, 2.25f) && !presetLoaded.indicatorNeedle &&
              presetLoaded.antiFlashLeadMs == 612 && !presetLoaded.abilityThrowerAnchor &&
              presetLoaded.abilityEnabled[static_cast<int>(AbilityType::Smoke)],
          "preset carries new settings");
    const auto names = config::listPresets();
    check(std::find(names.begin(), names.end(), "Test Preset") != names.end(), "preset listed");
    check(config::deletePreset("Test Preset"), "preset deleted");

    // Legacy v1.0 file: no abilityEnabled / icons / antiFlash; single ability colour.
    {
        std::ofstream file(config::settingsPath(), std::ios::binary | std::ios::trunc);
        file << R"({"version":1,"detection":{"classEnabled":[true,false,true,true,true,true],"sensitivity":1.7},)"
             << R"("colors":{"ability":[0.11,0.22,0.33,1.0],"gunshot":[0.9,0.1,0.1,1.0]},)"
             << R"("radar":{"style":0,"size":333,"bgAlpha":200},)"
             << R"("overlay":{"enabled":true,"corner":5}})";
    }
    Settings legacy = defaultSettings();
    check(config::load(legacy, config::settingsPath()), "legacy settings load");
    check(legacy.style == 0 && legacy.radarSize == 333 && legacy.bgAlpha == 200, "legacy radar fields kept");
    check(legacy.classEnabled[static_cast<int>(SoundClass::Gunshot)] == false, "legacy class toggle kept");
    check(!legacy.abilityEnabled[static_cast<int>(AbilityType::Smoke)], "legacy file keeps Smoke hidden");
    check(legacy.icons && legacy.antiFlashEnabled && legacy.abilityThrowerAnchor,
          "legacy file keeps new-feature defaults");
    check(nearf(legacy.indicatorWidth, 1.0f) && legacy.indicatorNeedle,
          "legacy file keeps pinpoint indicator defaults");
    check(nearf(legacy.colAbilityType[static_cast<int>(AbilityType::Generic)][0], 0.11f) &&
              nearf(legacy.colAbilityType[static_cast<int>(AbilityType::Generic)][1], 0.22f) &&
              nearf(legacy.colAbilityType[static_cast<int>(AbilityType::Generic)][2], 0.33f) &&
              nearf(legacy.colAbilityType[static_cast<int>(AbilityType::Generic)][3], 1.0f),
          "legacy ability colour maps to Generic subclass");
    check(nearf(legacy.colAbilityType[static_cast<int>(AbilityType::Flash)][0], 1.0f),
          "other subclass colours keep defaults after legacy load");
    check(nearf(legacy.colGunshot[0], 0.9f) && nearf(legacy.colGunshot[1], 0.1f), "legacy gunshot colour kept");
    check(nearf(legacy.sensitivity, 1.7f), "legacy sensitivity kept");

    SetEnvironmentVariableW(L"APPDATA", oldAppData.empty() ? nullptr : oldAppData.c_str());
    std::filesystem::remove_all(temp, ec);
}

} // namespace

int main() {
    std::printf("Valoradar tests\n");
    testClassifierProfiles();
    testGunshotAnchoringAndImpact();
    testDirectionPrecision();
    testAbilityThrowerAnchor();
    testAntiFlash();
    testDemoMode();
    testConfig();
    std::printf("\n%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
