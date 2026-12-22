#pragma once

#include "common.h"

struct ImDrawList;
struct ImVec2;
namespace Gdiplus { class Graphics; }

namespace radar {

// Colour for a sound class; abilities use their subclass colour.
const float* classColor(const Settings& settings, SoundClass cls,
                        AbilityType ability = AbilityType::Generic);

void drawImGui(ImDrawList* drawList, ImVec2 center, float radius,
               const RadarSnapshot& snapshot, const Settings& settings, double now);

void drawGdiplus(Gdiplus::Graphics& graphics, float cx, float cy, float radius,
                 const RadarSnapshot& snapshot, const Settings& settings, double now);

// Full-monitor pre-flash warning (screen edge glow + banner with direction).
// `width` and `height` are the target surface size; the state carries the
// warning's start/end time and the direction of the incoming flash.
void drawAntiFlashGdiplus(Gdiplus::Graphics& graphics, int width, int height,
                          const AntiFlashState& state, const Settings& settings, double now);

} // namespace radar
