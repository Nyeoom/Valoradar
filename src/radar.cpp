#include "radar.h"
#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <windows.h>
#include <propidl.h>
#include <gdiplus.h>

namespace radar {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

struct Pt {
    float x;
    float y;
};

Pt pointOn(float cx, float cy, float r, float deg) {
    float rad = deg * kDegToRad;
    return { cx + std::sin(rad) * r, cy - std::cos(rad) * r };
}

float clampf(float v, float lo, float hi) {
    return std::clamp(v, lo, hi);
}

ImU32 imColor(const float c[4], float mul) {
    return ImGui::ColorConvertFloat4ToU32(
        ImVec4(c[0], c[1], c[2], clampf(c[3] * mul, 0.0f, 1.0f)));
}

Gdiplus::Color gdipColor(const float c[4], float mul) {
    auto a = static_cast<BYTE>(clampf(c[3] * mul, 0.0f, 1.0f) * 255.0f);
    auto r = static_cast<BYTE>(clampf(c[0], 0.0f, 1.0f) * 255.0f);
    auto g = static_cast<BYTE>(clampf(c[1], 0.0f, 1.0f) * 255.0f);
    auto b = static_cast<BYTE>(clampf(c[2], 0.0f, 1.0f) * 255.0f);
    return Gdiplus::Color(a, r, g, b);
}

float eventAlpha(const SoundEvent& e, const Settings& s, double now) {
    float life = std::max(0.2f, s.lifetime);
    float t = clampf(static_cast<float>(now - e.born) / life, 0.0f, 1.0f);
    float fade = std::pow(1.0f - t, 1.4f);
    return clampf(e.intensity * fade, 0.0f, 1.0f);
}

void imWedge(ImDrawList* dl, ImVec2 c, float r0, float r1, float a0, float a1, ImU32 col) {
    constexpr int kSegments = 18;
    ImVec2 pts[kSegments * 2 + 2];
    int n = 0;
    for (int i = 0; i <= kSegments; ++i) {
        float a = a0 + (a1 - a0) * static_cast<float>(i) / kSegments;
        Pt p = pointOn(c.x, c.y, r1, a);
        pts[n++] = ImVec2(p.x, p.y);
    }
    for (int i = kSegments; i >= 0; --i) {
        float a = a0 + (a1 - a0) * static_cast<float>(i) / kSegments;
        Pt p = pointOn(c.x, c.y, r0, a);
        pts[n++] = ImVec2(p.x, p.y);
    }
    dl->AddConvexPolyFilled(pts, n, col);
}

void gdiWedge(Gdiplus::Graphics& g, float cx, float cy, float r0, float r1,
              float a0, float a1, Gdiplus::Color col) {
    Gdiplus::GraphicsPath path;
    float start = a0 - 90.0f;
    float sweep = a1 - a0;
    path.AddArc(cx - r1, cy - r1, r1 * 2.0f, r1 * 2.0f, start, sweep);
    path.AddArc(cx - r0, cy - r0, r0 * 2.0f, r0 * 2.0f, start + sweep, -sweep);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(col);
    g.FillPath(&brush, &path);
}

void imTextCentered(ImDrawList* dl, float cx, float cy, float size, ImU32 col, const char* text) {
    ImFont* font = ImGui::GetFont();
    ImVec2 sz = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    dl->AddText(font, size, ImVec2(cx - sz.x * 0.5f, cy - sz.y * 0.5f), col, text);
}

void gdiTextCentered(Gdiplus::Graphics& g, Gdiplus::Font& font, float cx, float cy,
                     Gdiplus::Color col, const wchar_t* text) {
    Gdiplus::StringFormat format;
    format.SetAlignment(Gdiplus::StringAlignmentCenter);
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::SolidBrush brush(col);
    g.DrawString(text, -1, &font, Gdiplus::RectF(cx - 40.0f, cy - 10.0f, 80.0f, 20.0f), &format, &brush);
}

void drawCommonImGui(ImDrawList* dl, ImVec2 c, float radius, const RadarSnapshot& snap,
                     const Settings& s, double now) {
    // Compass style: no disc, no background, only arcs floating around the
    // crosshair. This is the Fortnite-like look.
    const bool compass = s.style == 1;
    const float bgA = compass ? 0.0f : static_cast<float>(s.bgAlpha) / 255.0f;
    const float ringA = static_cast<float>(s.ringAlpha) / 255.0f;

    if (bgA > 0.004f) {
        const float bg[4] = { 0.035f, 0.045f, 0.065f, bgA };
        dl->AddCircleFilled(c, radius, imColor(bg, 1.0f), 96);
    }

    if (s.heat) {
        const float heatCol[4] = { 0.55f, 0.85f, 1.0f, 1.0f };
        for (int i = 0; i < kHeatBins; ++i) {
            float h = clampf(snap.heat[static_cast<size_t>(i)] * s.heatStrength, 0.0f, 1.0f);
            if (h < 0.02f) continue;
            float a0 = static_cast<float>(i) * 10.0f - 5.0f;
            float a1 = a0 + 10.0f;
            imWedge(dl, c, radius * (compass ? 0.62f : 0.50f), radius * 0.96f, a0, a1,
                    imColor(heatCol, h * 0.45f));
        }
    }

    const float ringCol[4] = { s.colRing[0], s.colRing[1], s.colRing[2], s.colRing[3] * ringA };
    dl->AddCircle(c, radius, imColor(ringCol, 0.85f), 96, 1.6f);
    for (int i = 1; i <= s.rings; ++i) {
        float r = radius * static_cast<float>(i) / static_cast<float>(s.rings + 1);
        dl->AddCircle(c, r, imColor(ringCol, 0.32f), 96, 1.0f);
    }

    if (s.ticks) {
        for (int deg = 0; deg < 360; deg += 30) {
            bool cardinal = (deg % 90) == 0;
            float r0 = radius * (cardinal ? 0.92f : 0.955f);
            Pt a = pointOn(c.x, c.y, r0, static_cast<float>(deg));
            Pt b = pointOn(c.x, c.y, radius * 0.995f, static_cast<float>(deg));
            dl->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, b.y), imColor(ringCol, cardinal ? 0.9f : 0.45f), cardinal ? 1.6f : 1.0f);
        }
        const char* labels[4] = { "F", "R", "B", "L" };
        for (int i = 0; i < 4; ++i) {
            Pt p = pointOn(c.x, c.y, radius * 0.845f, static_cast<float>(i) * 90.0f);
            imTextCentered(dl, p.x, p.y, 10.0f, imColor(ringCol, 0.75f), labels[i]);
        }
    }

    if (s.sweep) {
        float sweep = std::fmod(static_cast<float>(now) * s.sweepSpeed, 360.0f);
        const float sweepInner = compass ? radius * 0.55f : 0.0f;
        for (int i = 9; i >= 0; --i) {
            float a = sweep - static_cast<float>(i) * 2.4f;
            Pt p0 = pointOn(c.x, c.y, sweepInner, a);
            Pt p1 = pointOn(c.x, c.y, radius * 0.98f, a);
            float mul = (1.0f - static_cast<float>(i) / 10.0f) * 0.35f;
            dl->AddLine(ImVec2(p0.x, p0.y), ImVec2(p1.x, p1.y), imColor(s.colAccent, mul), 1.2f);
        }
        Pt p0 = pointOn(c.x, c.y, sweepInner, sweep);
        Pt p1 = pointOn(c.x, c.y, radius * 0.98f, sweep);
        dl->AddLine(ImVec2(p0.x, p0.y), ImVec2(p1.x, p1.y), imColor(s.colAccent, 0.65f), 1.6f);
    }

    for (const SoundEvent& e : snap.events) {
        float alpha = eventAlpha(e, s, now);
        if (alpha < 0.01f) continue;
        const float* col = classColor(s, e.cls);
        float unc = clampf(e.uncertaintyDeg, 5.0f, 45.0f);
        float a0 = e.angleDeg - unc;
        float a1 = e.angleDeg + unc;
        // Compass arcs hug the rim so the crosshair area stays completely clear.
        float inner = radius * (compass ? 0.80f : 0.63f);
        float outer = radius * 0.985f;

        imWedge(dl, c, inner, outer + 6.0f, a0, a1, imColor(col, alpha * 0.10f));
        imWedge(dl, c, inner, outer + 3.0f, a0, a1, imColor(col, alpha * 0.20f));
        imWedge(dl, c, inner, outer, a0, a1, imColor(col, alpha * 0.80f));

        if (!compass) {
            Pt tip = pointOn(c.x, c.y, outer, e.angleDeg);
            dl->AddCircleFilled(ImVec2(tip.x, tip.y), 2.5f + e.intensity * 3.5f,
                                imColor(col, alpha * 0.95f), 16);
        }

        if (s.labels) {
            Pt mid = pointOn(c.x, c.y, (inner + outer) * 0.5f, e.angleDeg);
            ImU32 labelColor = ImGui::ColorConvertFloat4ToU32(ImVec4(0.02f, 0.03f, 0.04f, alpha));
            imTextCentered(dl, mid.x, mid.y, 11.0f, labelColor, soundClassLetter(e.cls));
        }
    }

    if (!compass) {
        const float centerCol[4] = { 0.92f, 0.95f, 1.0f, 0.9f };
        ImVec2 tri[3] = {
            ImVec2(c.x, c.y - 7.0f),
            ImVec2(c.x - 5.0f, c.y + 5.0f),
            ImVec2(c.x + 5.0f, c.y + 5.0f)
        };
        dl->AddTriangleFilled(tri[0], tri[1], tri[2], imColor(centerCol, 1.0f));
        dl->AddCircle(c, 2.0f, imColor(centerCol, 0.8f), 12, 1.0f);
    }
}

} // namespace

const float* classColor(const Settings& s, SoundClass cls) {
    switch (cls) {
        case SoundClass::Footstep: return s.colFootstep;
        case SoundClass::Gunshot: return s.colGunshot;
        case SoundClass::Reload: return s.colReload;
        case SoundClass::Ability: return s.colAbility;
        default: return s.colUnknown;
    }
}

void drawImGui(ImDrawList* dl, ImVec2 center, float radius,
               const RadarSnapshot& snapshot, const Settings& settings, double now) {
    if (radius < 20.0f) return;
    drawCommonImGui(dl, center, radius, snapshot, settings, now);
}

void drawGdiplus(Gdiplus::Graphics& g, float cx, float cy, float radius,
                 const RadarSnapshot& snapshot, const Settings& settings, double now) {
    if (radius < 20.0f) return;

    const bool compass = settings.style == 1;
    const float bgA = compass ? 0.0f : static_cast<float>(settings.bgAlpha) / 255.0f;
    const float ringA = static_cast<float>(settings.ringAlpha) / 255.0f;
    const float bg[4] = { 0.035f, 0.045f, 0.065f, bgA };
    const float ringCol[4] = {
        settings.colRing[0], settings.colRing[1], settings.colRing[2], settings.colRing[3] * ringA
    };

    if (bgA > 0.004f) {
        Gdiplus::SolidBrush brush(gdipColor(bg, 1.0f));
        g.FillEllipse(&brush, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
    }

    if (settings.heat) {
        const float heatCol[4] = { 0.55f, 0.85f, 1.0f, 1.0f };
        for (int i = 0; i < kHeatBins; ++i) {
            float h = clampf(snapshot.heat[static_cast<size_t>(i)] * settings.heatStrength, 0.0f, 1.0f);
            if (h < 0.02f) continue;
            float a0 = static_cast<float>(i) * 10.0f - 5.0f;
            gdiWedge(g, cx, cy, radius * (compass ? 0.62f : 0.50f), radius * 0.96f, a0, a0 + 10.0f,
                     gdipColor(heatCol, h * 0.45f));
        }
    }

    {
        Gdiplus::Pen pen(gdipColor(ringCol, 0.85f), 1.6f);
        g.DrawEllipse(&pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
    }
    for (int i = 1; i <= settings.rings; ++i) {
        float r = radius * static_cast<float>(i) / static_cast<float>(settings.rings + 1);
        Gdiplus::Pen pen(gdipColor(ringCol, 0.32f), 1.0f);
        g.DrawEllipse(&pen, cx - r, cy - r, r * 2.0f, r * 2.0f);
    }

    Gdiplus::Font tickFont(L"Segoe UI", 9.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font labelFont(L"Segoe UI", 10.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

    if (settings.ticks) {
        for (int deg = 0; deg < 360; deg += 30) {
            bool cardinal = (deg % 90) == 0;
            float r0 = radius * (cardinal ? 0.92f : 0.955f);
            Pt a = pointOn(cx, cy, r0, static_cast<float>(deg));
            Pt b = pointOn(cx, cy, radius * 0.995f, static_cast<float>(deg));
            Gdiplus::Pen pen(gdipColor(ringCol, cardinal ? 0.9f : 0.45f), cardinal ? 1.6f : 1.0f);
            g.DrawLine(&pen, a.x, a.y, b.x, b.y);
        }
        const wchar_t* labels[4] = { L"F", L"R", L"B", L"L" };
        for (int i = 0; i < 4; ++i) {
            Pt p = pointOn(cx, cy, radius * 0.845f, static_cast<float>(i) * 90.0f);
            gdiTextCentered(g, tickFont, p.x, p.y, gdipColor(ringCol, 0.75f), labels[i]);
        }
    }

    if (settings.sweep) {
        float sweep = std::fmod(static_cast<float>(now) * settings.sweepSpeed, 360.0f);
        const float sweepInner = compass ? radius * 0.55f : 0.0f;
        for (int i = 9; i >= 0; --i) {
            float a = sweep - static_cast<float>(i) * 2.4f;
            Pt p0 = pointOn(cx, cy, sweepInner, a);
            Pt p1 = pointOn(cx, cy, radius * 0.98f, a);
            float mul = (1.0f - static_cast<float>(i) / 10.0f) * 0.35f;
            Gdiplus::Pen pen(gdipColor(settings.colAccent, mul), 1.2f);
            g.DrawLine(&pen, p0.x, p0.y, p1.x, p1.y);
        }
        Pt p0 = pointOn(cx, cy, sweepInner, sweep);
        Pt p1 = pointOn(cx, cy, radius * 0.98f, sweep);
        Gdiplus::Pen pen(gdipColor(settings.colAccent, 0.65f), 1.6f);
        g.DrawLine(&pen, p0.x, p0.y, p1.x, p1.y);
    }

    for (const SoundEvent& e : snapshot.events) {
        float alpha = eventAlpha(e, settings, now);
        if (alpha < 0.01f) continue;
        const float* col = classColor(settings, e.cls);
        float unc = clampf(e.uncertaintyDeg, 5.0f, 45.0f);
        float a0 = e.angleDeg - unc;
        float a1 = e.angleDeg + unc;
        float inner = radius * (compass ? 0.80f : 0.63f);
        float outer = radius * 0.985f;

        gdiWedge(g, cx, cy, inner, outer + 6.0f, a0, a1, gdipColor(col, alpha * 0.10f));
        gdiWedge(g, cx, cy, inner, outer + 3.0f, a0, a1, gdipColor(col, alpha * 0.20f));
        gdiWedge(g, cx, cy, inner, outer, a0, a1, gdipColor(col, alpha * 0.80f));

        if (!compass) {
            Pt tip = pointOn(cx, cy, outer, e.angleDeg);
            float dotR = 2.5f + e.intensity * 3.5f;
            Gdiplus::SolidBrush dot(gdipColor(col, alpha * 0.95f));
            g.FillEllipse(&dot, tip.x - dotR, tip.y - dotR, dotR * 2.0f, dotR * 2.0f);
        }

        if (settings.labels) {
            Pt mid = pointOn(cx, cy, (inner + outer) * 0.5f, e.angleDeg);
            wchar_t letter[2] = { static_cast<wchar_t>(soundClassLetter(e.cls)[0]), 0 };
            const float labelCol[4] = { 0.02f, 0.03f, 0.04f, alpha };
            gdiTextCentered(g, labelFont, mid.x, mid.y, gdipColor(labelCol, 1.0f), letter);
        }
    }

    if (!compass) {
        const float centerCol[4] = { 0.92f, 0.95f, 1.0f, 0.9f };
        Gdiplus::PointF tri[3] = {
            Gdiplus::PointF(cx, cy - 7.0f),
            Gdiplus::PointF(cx - 5.0f, cy + 5.0f),
            Gdiplus::PointF(cx + 5.0f, cy + 5.0f)
        };
        Gdiplus::SolidBrush brush(gdipColor(centerCol, 1.0f));
        g.FillPolygon(&brush, tri, 3);
    }
}

} // namespace radar
