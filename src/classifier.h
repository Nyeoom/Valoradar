#pragma once

#include "common.h"

// Spectral features measured on the onset frame. Band indices are the six
// analyzer bands (Sub, Low, Mid, High-mid, High, Air).
struct Features {
    float centroid = 0.0f;     // energy-weighted band index, 0..5
    float flatness = 0.0f;     // 0 = tonal, 1 = noise-like (weighted per-band flatness)
    float lowRatio = 0.0f;     // bands 0..2 share of energy
    float airRatio = 0.0f;     // bands 4..5 share of energy
    float highRatio = 0.0f;    // bands 3..5 share of energy
    float peakDb = -100.0f;    // loudest band level
    // Peak positive onset flux (largest single-hop dB jump in a band that
    // carried the cue) across the onset window. A sharp transient such as a
    // muzzle report produces a large jump; sustained tones, footsteps and
    // music rise slowly. 0 means "not measured", so callers that build
    // Features by hand only take the core spectral paths.
    float onsetFluxDb = 0.0f;
};

struct Classification {
    SoundClass cls = SoundClass::Unknown;
    AbilityType ability = AbilityType::Generic;
};

// Nearest-profile ability subtype using centroid, noisiness, low and air share.
AbilityType classifyAbilityProfile(const Features& f);

// Classifies a transient. `afterGunshot` is true when the transient arrived
// shortly after a gunshot from another angle / with little low end, which marks
// the whiz or impact crack rather than another shooter.
Classification classifySound(const Features& f, float noiseGateDb, bool afterGunshot);
