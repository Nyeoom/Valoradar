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

// Peak onset flux (dB in one hop) required before an impulsive cue may use the
// widened heavy-weapon / distant-crack gunshot paths. Sustained or slowly
// rising sounds stay below this and keep their softer classes.
constexpr float kImpulsiveFluxDb = 14.0f;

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

    // Bright, ringy pop (flash-like): mostly air with a tonal body. Never a
    // powder crack, even when it is loud, broadband and impulsive (the real
    // flash cue is all three); it falls through to Ability/Flash below.
    const bool airyPop = f.airRatio >= 0.55f && f.flatness <= 0.60f;
    const bool impulsive = f.onsetFluxDb >= kImpulsiveFluxDb;
    const bool loud = f.peakDb >= noiseGateDb + 12.0f;

    // Muzzle report, core case: low boom plus broadband crack, clearly above
    // the gate, with enough energy on both ends of the spectrum.
    if (loud && f.lowRatio >= 0.22f && f.lowRatio <= 0.82f && f.highRatio >= 0.14f &&
        f.centroid >= 1.6f && f.centroid <= 3.6f) {
        out.cls = SoundClass::Gunshot;
        return out;
    }

    // Muzzle report, heavy weapon: a low-dominant boom with a centroid below
    // the core window still carries a crack in the upper bands. Only an
    // impulsive, loud hit qualifies; the same spectrum rising slowly is a soft
    // low thump and stays a Footstep below.
    if (impulsive && loud && f.centroid >= 0.5f && f.centroid < 1.6f &&
        f.lowRatio >= 0.55f && f.lowRatio <= 0.95f &&
        f.highRatio >= 0.05f && f.highRatio <= 0.45f) {
        out.cls = SoundClass::Gunshot;
        return out;
    }

    // Muzzle report, distant crack: a high, airy, noisy transient with only a
    // trace of low end. Without the impulse test this lands in Reload/Ability;
    // airy tonal pops (flash) and dry metallic clicks (reload) are excluded.
    if (impulsive && loud && !airyPop && f.lowRatio >= 0.08f && f.lowRatio < 0.22f &&
        f.centroid > 3.6f && f.centroid <= 4.6f && f.airRatio >= 0.40f &&
        f.flatness >= 0.35f) {
        out.cls = SoundClass::Gunshot;
        return out;
    }

    // Footsteps: low thump with almost no high end. Expanded to catch the
    // reverberant scuff of a step that lands just past the old centroid limit.
    if (f.centroid < 1.9f && f.lowRatio >= 0.45f) {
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
