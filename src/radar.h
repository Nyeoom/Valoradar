#pragma once

#include "common.h"

struct ImDrawList;
struct ImVec2;
namespace Gdiplus { class Graphics; }

namespace radar {

const float* classColor(const Settings& settings, SoundClass cls);

void drawImGui(ImDrawList* drawList, ImVec2 center, float radius,
               const RadarSnapshot& snapshot, const Settings& settings, double now);

void drawGdiplus(Gdiplus::Graphics& graphics, float cx, float cy, float radius,
                 const RadarSnapshot& snapshot, const Settings& settings, double now);

} // namespace radar
