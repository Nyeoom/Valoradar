#include "classifier.h"

#include <cmath>

namespace {

struct AbilityProfile {
    AbilityType type;
    float centroid;   // normalized 0..1 (band index / 5)
    float flatness;   // 0 tonal .. 1 noisy
    float lowRatio;
    float airRatio;
};

// Signature table. Heuristic by design: each row is the typical spectral shape
// of the cue, and the nearest row wins. Tuned against synthetic signatures.
constexpr AbilityProfile kProfiles[] = {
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

constexpr float kMaxProfileDistance = 0.34f; // squared distance to accept a profile

} // namespace

AbilityType classifyAbilityProfile(const Features& f) {
    const float c = f.centroid / 5.0f;
    float best = 1e9f;
    AbilityType type = AbilityType::Generic;
    for (const AbilityProfile& p : kProfiles) {
        const float dc = (c - p.centroid) * 1.5f;
        const float df = (f.flatness - p.flatness) * 1.0f;
        const float dl = (f.lowRatio - p.lowRatio) * 1.2f;
        const float da = (f.airRatio - p.airRatio) * 1.4f;
        const float d = dc * dc + df * df + dl * dl + da * da;
        if (d < best) {
            best = d;
            type = p.type;
        }
    }
    return best <= kMaxProfileDistance ? type : AbilityType::Generic;
}

Classification classifySound(const Features& f, float noiseGateDb, bool afterGunshot) {
    Classification out;

    if (afterGunshot && f.lowRatio < 0.22f && f.centroid >= 2.4f) {
        out.cls = SoundClass::Impact;
        return out;
    }

    // Muzzle report: low boom plus broadband crack, clearly above the gate,
    // with enough energy on both ends of the spectrum.
    if (f.lowRatio >= 0.22f && f.lowRatio <= 0.82f && f.highRatio >= 0.14f &&
        f.centroid >= 1.6f && f.centroid <= 3.6f && f.peakDb >= noiseGateDb + 12.0f) {
        out.cls = SoundClass::Gunshot;
        return out;
    }

    // Footsteps: low thump with almost no high end.
    if (f.centroid < 1.6f && f.lowRatio >= 0.55f) {
        out.cls = SoundClass::Footstep;
        return out;
    }

    // Reload / weapon handling: metallic mid-high clicks without air hiss.
    if (f.centroid >= 3.15f && f.centroid <= 4.35f && f.lowRatio < 0.25f &&
        f.flatness >= 0.12f && f.airRatio < 0.35f) {
        out.cls = SoundClass::Reload;
        return out;
    }

    if (f.centroid >= 1.6f) {
        out.cls = SoundClass::Ability;
        out.ability = classifyAbilityProfile(f);
        return out;
    }

    out.cls = SoundClass::Unknown;
    return out;
}
