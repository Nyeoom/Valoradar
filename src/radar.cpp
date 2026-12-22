#include "radar.h"
#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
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
    auto a = static_cast<BYTE>(clampf(c[3] * mul, 0.0f, 1.0f) * 255.0f + 0.5f);
    auto r = static_cast<BYTE>(clampf(c[0], 0.0f, 1.0f) * 255.0f + 0.5f);
    auto g = static_cast<BYTE>(clampf(c[1], 0.0f, 1.0f) * 255.0f + 0.5f);
    auto b = static_cast<BYTE>(clampf(c[2], 0.0f, 1.0f) * 255.0f + 0.5f);
    return Gdiplus::Color(a, r, g, b);
}

float eventAlpha(const SoundEvent& e, const Settings& s, double now) {
    float life = std::max(0.2f, s.lifetime);
    float t = clampf(static_cast<float>(now - e.born) / life, 0.0f, 1.0f);
    float fade = std::pow(1.0f - t, 1.4f);
    return clampf(e.intensity * fade, 0.0f, 1.0f);
}

// ---------------------------------------------------------------------------
// Vector icon glyphs. The same drawing code feeds the ImGui preview and the
// GDI+ layered overlay through a tiny painter interface.
// ---------------------------------------------------------------------------

enum class Glyph {
    Foot, Gun, Reload, Flash, Blind, Pull, Smoke, Molly, Concuss,
    Reveal, Heal, Barrier, Slow, Mobility, Generic, Impact, Unknown
};

class Painter {
public:
    virtual ~Painter() = default;
    virtual void line(float x0, float y0, float x1, float y1, float w) = 0;
    virtual void circle(float x, float y, float radius) = 0;
    virtual void ring(float x, float y, float radius, float w) = 0;
    virtual void polygon(const Pt* pts, int n, bool filled, float strokeW) = 0;
    virtual void rect(float x0, float y0, float x1, float y1) = 0;
};

class ImPainter final : public Painter {
public:
    ImPainter(ImDrawList* dl, ImU32 col) : dl_(dl), col_(col) {}

    void line(float x0, float y0, float x1, float y1, float w) override {
        dl_->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), col_, std::max(1.0f, w));
    }
    void circle(float x, float y, float radius) override {
        dl_->AddCircleFilled(ImVec2(x, y), radius, col_, 24);
    }
    void ring(float x, float y, float radius, float w) override {
        dl_->AddCircle(ImVec2(x, y), radius, col_, 28, std::max(1.0f, w));
    }
    void polygon(const Pt* pts, int n, bool filled, float strokeW) override {
        if (n <= 0) return;
        if (filled) {
            ImVec2 v[24];
            const int count = std::min(n, 24);
            for (int i = 0; i < count; ++i) v[i] = ImVec2(pts[i].x, pts[i].y);
            dl_->AddConcavePolyFilled(v, count, col_);
        } else {
            for (int i = 0; i < n; ++i) {
                const Pt& a = pts[i];
                const Pt& b = pts[(i + 1) % n];
                dl_->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, b.y), col_, std::max(1.0f, strokeW));
            }
        }
    }
    void rect(float x0, float y0, float x1, float y1) override {
        dl_->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), col_);
    }

private:
    ImDrawList* dl_;
    ImU32 col_;
};

class GdiPainter final : public Painter {
public:
    GdiPainter(Gdiplus::Graphics& g, Gdiplus::Color col) : g_(g), col_(col) {}

    void line(float x0, float y0, float x1, float y1, float w) override {
        Gdiplus::Pen pen(col_, std::max(1.0f, w));
        g_.DrawLine(&pen, x0, y0, x1, y1);
    }
    void circle(float x, float y, float radius) override {
        Gdiplus::SolidBrush brush(col_);
        g_.FillEllipse(&brush, x - radius, y - radius, radius * 2.0f, radius * 2.0f);
    }
    void ring(float x, float y, float radius, float w) override {
        Gdiplus::Pen pen(col_, std::max(1.0f, w));
        g_.DrawEllipse(&pen, x - radius, y - radius, radius * 2.0f, radius * 2.0f);
    }
    void polygon(const Pt* pts, int n, bool filled, float strokeW) override {
        if (n <= 0) return;
        const int count = std::min(n, 24);
        Gdiplus::PointF v[24];
        for (int i = 0; i < count; ++i) v[i] = Gdiplus::PointF(pts[i].x, pts[i].y);
        if (filled) {
            Gdiplus::SolidBrush brush(col_);
            g_.FillPolygon(&brush, v, count);
        } else {
            Gdiplus::Pen pen(col_, std::max(1.0f, strokeW));
            g_.DrawPolygon(&pen, v, count);
        }
    }
    void rect(float x0, float y0, float x1, float y1) override {
        Gdiplus::SolidBrush brush(col_);
        g_.FillRectangle(&brush, x0, y0, x1 - x0, y1 - y0);
    }

private:
    Gdiplus::Graphics& g_;
    Gdiplus::Color col_;
};

void paintArc(Painter& p, float cx, float cy, float r, float a0, float a1, float w) {
    constexpr int kSegments = 16;
    Pt prev{};
    for (int i = 0; i <= kSegments; ++i) {
        const float a = (a0 + (a1 - a0) * static_cast<float>(i) / kSegments) * kDegToRad;
        const Pt cur{ cx + std::cos(a) * r, cy + std::sin(a) * r };
        if (i > 0) p.line(prev.x, prev.y, cur.x, cur.y, w);
        prev = cur;
    }
}

void paintArrowHead(Painter& p, float tipX, float tipY, float dirX, float dirY,
                    float length, float halfWidth) {
    const float len = std::sqrt(dirX * dirX + dirY * dirY);
    if (len < 1e-5f) return;
    dirX /= len;
    dirY /= len;
    const float px = -dirY;
    const float py = dirX;
    Pt tri[3] = {
        { tipX, tipY },
        { tipX - dirX * length + px * halfWidth, tipY - dirY * length + py * halfWidth },
        { tipX - dirX * length - px * halfWidth, tipY - dirY * length - py * halfWidth }
    };
    p.polygon(tri, 3, true, 1.0f);
}

void paintPolyline(Painter& p, std::initializer_list<Pt> pts, float w) {
    const Pt* prev = nullptr;
    for (const Pt& pt : pts) {
        if (prev) p.line(prev->x, prev->y, pt.x, pt.y, w);
        prev = &pt;
    }
}

void drawGlyph(Painter& p, float cx, float cy, float s, Glyph g) {
    auto X = [&](float v) { return cx + v * s; };
    auto Y = [&](float v) { return cy + v * s; };
    const float w = s * 0.24f;

    switch (g) {
        case Glyph::Foot: {
            // Boot silhouette facing right.
            const Pt boot[] = {
                { X(-0.42f), Y(0.52f) }, { X(-0.44f), Y(-0.04f) }, { X(-0.24f), Y(-0.56f) },
                { X(0.06f), Y(-0.56f) }, { X(0.12f), Y(-0.06f) }, { X(0.46f), Y(0.10f) },
                { X(0.56f), Y(0.52f) }
            };
            p.polygon(boot, 7, true, 1.0f);
            p.line(X(-0.26f), Y(0.28f), X(-0.44f), Y(0.28f), s * 0.16f);
            break;
        }
        case Glyph::Gun: {
            const Pt gun[] = {
                { X(-0.58f), Y(-0.36f) }, { X(0.58f), Y(-0.36f) }, { X(0.58f), Y(0.00f) },
                { X(0.10f), Y(0.00f) }, { X(0.00f), Y(0.52f) }, { X(-0.30f), Y(0.52f) },
                { X(-0.14f), Y(0.00f) }, { X(-0.58f), Y(0.00f) }
            };
            p.polygon(gun, 8, true, 1.0f);
            // Trigger guard and muzzle tick.
            p.line(X(-0.06f), Y(0.12f), X(0.08f), Y(0.12f), s * 0.12f);
            p.line(X(0.58f), Y(-0.18f), X(0.70f), Y(-0.18f), s * 0.16f);
            break;
        }
        case Glyph::Reload: {
            paintArc(p, cx, cy, s * 0.46f, -55.0f, 190.0f, w);
            const float a = 190.0f * kDegToRad;
            const float ex = cx + std::cos(a) * s * 0.46f;
            const float ey = cy + std::sin(a) * s * 0.46f;
            const float tx = -std::sin(a);
            const float ty = std::cos(a);
            paintArrowHead(p, ex + tx * s * 0.26f, ey + ty * s * 0.26f, tx, ty,
                           s * 0.42f, s * 0.26f);
            break;
        }
        case Glyph::Flash: {
            p.circle(cx, cy, s * 0.30f);
            for (int i = 0; i < 8; ++i) {
                const float a = static_cast<float>(i) * 45.0f * kDegToRad;
                const float ca = std::cos(a);
                const float sa = std::sin(a);
                const float r0 = (i & 1) ? s * 0.42f : s * 0.44f;
                const float r1 = (i & 1) ? s * 0.68f : s * 0.78f;
                p.line(cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1,
                       (i & 1) ? w * 0.85f : w);
            }
            break;
        }
        case Glyph::Blind: {
            // Eye outline: two arcs meeting at the corners.
            constexpr int kSeg = 10;
            Pt upper[kSeg + 1];
            Pt lower[kSeg + 1];
            for (int i = 0; i <= kSeg; ++i) {
                const float t = static_cast<float>(i) / kSeg;
                const float x = -0.68f + 1.36f * t;
                const float bulge = 0.56f * std::sin(t * kPi);
                upper[i] = { X(x), Y(-bulge) };
                lower[i] = { X(x), Y(bulge) };
            }
            for (int i = 0; i < kSeg; ++i) {
                p.line(upper[i].x, upper[i].y, upper[i + 1].x, upper[i + 1].y, w * 0.85f);
                p.line(lower[i].x, lower[i].y, lower[i + 1].x, lower[i + 1].y, w * 0.85f);
            }
            p.circle(cx, cy, s * 0.26f);
            break;
        }
        case Glyph::Pull: {
            // Four arrows converging on the centre.
            paintArrowHead(p, X(-0.10f), Y(0.0f), 1.0f, 0.0f, s * 0.34f, s * 0.24f);
            p.line(X(-0.70f), Y(0.0f), X(-0.30f), Y(0.0f), w);
            paintArrowHead(p, X(0.10f), Y(0.0f), -1.0f, 0.0f, s * 0.34f, s * 0.24f);
            p.line(X(0.70f), Y(0.0f), X(0.30f), Y(0.0f), w);
            paintArrowHead(p, X(0.0f), Y(-0.10f), 0.0f, 1.0f, s * 0.28f, s * 0.20f);
            p.line(X(0.0f), Y(-0.68f), X(0.0f), Y(-0.28f), w * 0.85f);
            paintArrowHead(p, X(0.0f), Y(0.10f), 0.0f, -1.0f, s * 0.28f, s * 0.20f);
            p.line(X(0.0f), Y(0.68f), X(0.0f), Y(0.28f), w * 0.85f);
            break;
        }
        case Glyph::Smoke: {
            p.circle(X(-0.30f), Y(0.14f), s * 0.32f);
            p.circle(X(0.08f), Y(-0.12f), s * 0.40f);
            p.circle(X(0.42f), Y(0.16f), s * 0.26f);
            p.rect(X(-0.50f), Y(0.12f), X(0.58f), Y(0.44f));
            break;
        }
        case Glyph::Molly: {
            const Pt flame[] = {
                { X(0.02f), Y(-0.66f) }, { X(0.22f), Y(-0.28f) }, { X(0.48f), Y(-0.10f) },
                { X(0.56f), Y(0.22f) }, { X(0.34f), Y(0.54f) }, { X(0.00f), Y(0.62f) },
                { X(-0.34f), Y(0.52f) }, { X(-0.56f), Y(0.22f) }, { X(-0.46f), Y(-0.08f) },
                { X(-0.30f), Y(0.02f) }, { X(-0.22f), Y(-0.36f) }
            };
            p.polygon(flame, 11, true, 1.0f);
            break;
        }
        case Glyph::Concuss: {
            p.circle(cx, cy, s * 0.24f);
            paintArc(p, cx, cy, s * 0.46f, 130.0f, 230.0f, w * 0.8f);
            paintArc(p, cx, cy, s * 0.46f, -50.0f, 50.0f, w * 0.8f);
            paintArc(p, cx, cy, s * 0.66f, 150.0f, 210.0f, w * 0.65f);
            paintArc(p, cx, cy, s * 0.66f, -30.0f, 30.0f, w * 0.65f);
            break;
        }
        case Glyph::Reveal: {
            p.ring(X(-0.12f), Y(-0.12f), s * 0.40f, w);
            p.line(X(0.18f), Y(0.18f), X(0.58f), Y(0.58f), w * 1.25f);
            p.circle(X(-0.12f), Y(-0.12f), s * 0.12f);
            break;
        }
        case Glyph::Heal: {
            p.rect(X(-0.16f), Y(-0.58f), X(0.16f), Y(0.58f));
            p.rect(X(-0.58f), Y(-0.16f), X(0.58f), Y(0.16f));
            break;
        }
        case Glyph::Barrier: {
            const Pt shield[] = {
                { X(-0.54f), Y(-0.58f) }, { X(0.54f), Y(-0.58f) }, { X(0.54f), Y(0.04f) },
                { X(0.0f), Y(0.62f) }, { X(-0.54f), Y(0.04f) }
            };
            p.polygon(shield, 5, true, 1.0f);
            break;
        }
        case Glyph::Slow: {
            p.ring(cx, cy, s * 0.52f, w * 0.85f);
            p.line(cx, cy, X(0.0f), Y(-0.32f), w * 0.85f);
            p.line(cx, cy, X(0.24f), Y(0.14f), w * 0.85f);
            p.circle(cx, cy, s * 0.10f);
            break;
        }
        case Glyph::Mobility: {
            paintPolyline(p, { { X(-0.46f), Y(-0.46f) }, { X(-0.02f), Y(0.0f) }, { X(-0.46f), Y(0.46f) } }, w);
            paintPolyline(p, { { X(0.04f), Y(-0.46f) }, { X(0.48f), Y(0.0f) }, { X(0.04f), Y(0.46f) } }, w);
            break;
        }
        case Glyph::Generic: {
            const Pt bolt[] = {
                { X(0.14f), Y(-0.64f) }, { X(-0.44f), Y(0.08f) }, { X(-0.06f), Y(0.08f) },
                { X(-0.16f), Y(0.64f) }, { X(0.44f), Y(-0.08f) }, { X(0.06f), Y(-0.08f) }
            };
            p.polygon(bolt, 6, true, 1.0f);
            break;
        }
        case Glyph::Impact: {
            // Bullet with speed lines.
            p.circle(X(0.30f), Y(0.0f), s * 0.30f);
            p.rect(X(-0.26f), Y(-0.30f), X(0.30f), Y(0.30f));
            p.line(X(-0.72f), Y(-0.20f), X(-0.38f), Y(-0.20f), w * 0.8f);
            p.line(X(-0.72f), Y(0.0f), X(-0.40f), Y(0.0f), w * 0.8f);
            p.line(X(-0.72f), Y(0.20f), X(-0.38f), Y(0.20f), w * 0.8f);
            break;
        }
        case Glyph::Unknown:
        default: {
            paintArc(p, X(0.0f), Y(-0.18f), s * 0.34f, 185.0f, 415.0f, w);
            p.line(X(0.14f), Y(0.10f), X(0.0f), Y(0.28f), w);
            p.circle(X(0.0f), Y(0.52f), s * 0.11f);
            break;
        }
    }
}

Glyph abilityGlyph(AbilityType a) {
    switch (a) {
        case AbilityType::Flash:    return Glyph::Flash;
        case AbilityType::Blind:    return Glyph::Blind;
        case AbilityType::Pull:     return Glyph::Pull;
        case AbilityType::Smoke:    return Glyph::Smoke;
        case AbilityType::Molly:    return Glyph::Molly;
        case AbilityType::Concuss:  return Glyph::Concuss;
        case AbilityType::Reveal:   return Glyph::Reveal;
        case AbilityType::Heal:     return Glyph::Heal;
        case AbilityType::Barrier:  return Glyph::Barrier;
        case AbilityType::Slow:     return Glyph::Slow;
        case AbilityType::Mobility: return Glyph::Mobility;
        default:                    return Glyph::Generic;
    }
}

Glyph eventGlyph(const SoundEvent& e) {
    switch (e.cls) {
        case SoundClass::Footstep: return Glyph::Foot;
        case SoundClass::Gunshot:  return Glyph::Gun;
        case SoundClass::Reload:   return Glyph::Reload;
        case SoundClass::Ability:  return abilityGlyph(e.ability);
        case SoundClass::Impact:   return Glyph::Impact;
        default:                   return Glyph::Unknown;
    }
}

void drawEventIconIm(ImDrawList* dl, ImVec2 center, float badgeR, const SoundEvent& e,
                     const Settings& s, float alpha) {
    const float* col = classColor(s, e.cls, e.ability);
    const float a = clampf(alpha, 0.0f, 1.0f);
    if (a < 0.01f) return;
    const Glyph glyph = eventGlyph(e);
    if (s.iconStyle == 0) {
        // Coloured circular badge with a dark glyph inside.
        ImPainter badge(dl, imColor(col, a));
        badge.circle(center.x, center.y, badgeR);
        ImPainter rim(dl, ImGui::ColorConvertFloat4ToU32(ImVec4(0.03f, 0.04f, 0.06f, a * 0.65f)));
        rim.ring(center.x, center.y, badgeR, std::max(1.2f, badgeR * 0.14f));
        const float dark[4] = { 0.035f, 0.045f, 0.06f, 1.0f };
        ImPainter ink(dl, imColor(dark, a));
        drawGlyph(ink, center.x, center.y, badgeR * 0.70f, glyph);
    } else {
        // Glyph only: dark offset shadow, then the class colour on top.
        const float shadow[4] = { 0.0f, 0.0f, 0.0f, 0.7f };
        ImPainter sh(dl, imColor(shadow, a));
        drawGlyph(sh, center.x + 1.2f, center.y + 1.2f, badgeR * 0.86f, glyph);
        ImPainter ink(dl, imColor(col, a));
        drawGlyph(ink, center.x, center.y, badgeR * 0.86f, glyph);
    }
}

void drawEventIconGdi(Gdiplus::Graphics& g, float cx, float cy, float badgeR, const SoundEvent& e,
                      const Settings& s, float alpha) {
    const float* col = classColor(s, e.cls, e.ability);
    const float a = clampf(alpha, 0.0f, 1.0f);
    if (a < 0.01f) return;
    const Glyph glyph = eventGlyph(e);
    if (s.iconStyle == 0) {
        GdiPainter badge(g, gdipColor(col, a));
        badge.circle(cx, cy, badgeR);
        const float rimCol[4] = { 0.03f, 0.04f, 0.06f, 0.65f };
        GdiPainter rim(g, gdipColor(rimCol, a));
        rim.ring(cx, cy, badgeR, std::max(1.2f, badgeR * 0.14f));
        const float dark[4] = { 0.035f, 0.045f, 0.06f, 1.0f };
        GdiPainter ink(g, gdipColor(dark, a));
        drawGlyph(ink, cx, cy, badgeR * 0.70f, glyph);
    } else {
        const float shadow[4] = { 0.0f, 0.0f, 0.0f, 0.7f };
        GdiPainter sh(g, gdipColor(shadow, a));
        drawGlyph(sh, cx + 1.2f, cy + 1.2f, badgeR * 0.86f, glyph);
        GdiPainter ink(g, gdipColor(col, a));
        drawGlyph(ink, cx, cy, badgeR * 0.86f, glyph);
    }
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

// Bright radial needle with a white-hot core and a small outward arrowhead on
// the rim. It marks the exact measured bearing, so even a very narrow block
// reads as a pinpoint direction instead of a fuzzy arc.
void imPrecisionNeedle(ImDrawList* dl, ImVec2 c, float inner, float outer, float angleDeg,
                       const float* col, float alpha) {
    const Pt tail = pointOn(c.x, c.y, inner - 2.0f, angleDeg);
    const Pt head = pointOn(c.x, c.y, outer + 1.0f, angleDeg);
    dl->AddLine(ImVec2(tail.x, tail.y), ImVec2(head.x, head.y), imColor(col, alpha * 0.95f), 2.2f);
    const float hot[4] = { 1.0f, 1.0f, 1.0f, 0.60f };
    dl->AddLine(ImVec2(tail.x, tail.y), ImVec2(head.x, head.y), imColor(hot, alpha), 0.9f);

    const float rad = angleDeg * kDegToRad;
    const float ux = std::sin(rad);
    const float uy = -std::cos(rad);
    const float tx = std::cos(rad);
    const float ty = std::sin(rad);
    const float baseD = outer + 0.4f;
    const float tipD = outer + 4.6f;
    const float hw = 3.1f;
    const ImVec2 tri[3] = {
        ImVec2(c.x + ux * tipD, c.y + uy * tipD),
        ImVec2(c.x + ux * baseD + tx * hw, c.y + uy * baseD + ty * hw),
        ImVec2(c.x + ux * baseD - tx * hw, c.y + uy * baseD - ty * hw)
    };
    dl->AddConvexPolyFilled(tri, 3, imColor(col, alpha * 0.98f));
}

void gdiPrecisionNeedle(Gdiplus::Graphics& g, float cx, float cy, float inner, float outer,
                        float angleDeg, const float* col, float alpha) {
    const Pt tail = pointOn(cx, cy, inner - 2.0f, angleDeg);
    const Pt head = pointOn(cx, cy, outer + 1.0f, angleDeg);
    {
        Gdiplus::Pen pen(gdipColor(col, alpha * 0.95f), 2.2f);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        g.DrawLine(&pen, tail.x, tail.y, head.x, head.y);
    }
    {
        const float hot[4] = { 1.0f, 1.0f, 1.0f, 0.60f };
        Gdiplus::Pen pen(gdipColor(hot, alpha), 0.9f);
        g.DrawLine(&pen, tail.x, tail.y, head.x, head.y);
    }

    const float rad = angleDeg * kDegToRad;
    const float ux = std::sin(rad);
    const float uy = -std::cos(rad);
    const float tx = std::cos(rad);
    const float ty = std::sin(rad);
    const float baseD = outer + 0.4f;
    const float tipD = outer + 4.6f;
    const float hw = 3.1f;
    const Gdiplus::PointF tri[3] = {
        Gdiplus::PointF(cx + ux * tipD, cy + uy * tipD),
        Gdiplus::PointF(cx + ux * baseD + tx * hw, cy + uy * baseD + ty * hw),
        Gdiplus::PointF(cx + ux * baseD - tx * hw, cy + uy * baseD - ty * hw)
    };
    Gdiplus::SolidBrush brush(gdipColor(col, alpha * 0.98f));
    g.FillPolygon(&brush, tri, 3);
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
            dl->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, b.y), imColor(ringCol, cardinal ? 0.9f : 0.45f),
                        cardinal ? 1.6f : 1.0f);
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

    const float inner = radius * (compass ? 0.80f : 0.63f);
    const float outer = radius * 0.985f;
    const float badgeR = std::clamp(radius * 0.075f, 7.0f, 18.0f) * s.iconScale;
    const float iconOrbit = radius * (compass ? 0.725f : 0.555f);
    const float widthScale = clampf(s.indicatorWidth, 0.5f, 3.0f);

    for (const SoundEvent& e : snap.events) {
        float alpha = eventAlpha(e, s, now);
        if (alpha < 0.01f) continue;
        const float* col = classColor(s, e.cls, e.ability);
        // Render the eased bearing so camera turns slide the block around the
        // ring instead of snapping it to each new analysis frame.
        const float bearing = e.glideAngleDeg;
        // Pinpoint blocks: a few degrees wide by default, scaled by the user's
        // block-width setting. The needle always carries the exact bearing.
        float unc = clampf(e.uncertaintyDeg * widthScale, 0.6f, 45.0f);
        float a0 = bearing - unc;
        float a1 = bearing + unc;

        imWedge(dl, c, inner, outer + 4.0f, a0, a1, imColor(col, alpha * 0.09f));
        imWedge(dl, c, inner, outer + 2.0f, a0, a1, imColor(col, alpha * 0.18f));
        imWedge(dl, c, inner, outer, a0, a1, imColor(col, alpha * 0.85f));

        if (s.indicatorNeedle) {
            imPrecisionNeedle(dl, c, inner, outer, bearing, col, alpha);
        } else if (!compass) {
            Pt tip = pointOn(c.x, c.y, outer, bearing);
            dl->AddCircleFilled(ImVec2(tip.x, tip.y), 2.5f + e.intensity * 3.5f,
                                imColor(col, alpha * 0.95f), 16);
        }

        if (s.icons) {
            Pt ip = pointOn(c.x, c.y, iconOrbit, bearing);
            drawEventIconIm(dl, ImVec2(ip.x, ip.y), badgeR, e, s, alpha);
        }

        if (s.labels) {
            Pt mid = pointOn(c.x, c.y, (inner + outer) * 0.5f, bearing);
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

void roundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    const float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

} // namespace

const float* classColor(const Settings& s, SoundClass cls, AbilityType ability) {
    switch (cls) {
        case SoundClass::Footstep: return s.colFootstep;
        case SoundClass::Gunshot: return s.colGunshot;
        case SoundClass::Reload: return s.colReload;
        case SoundClass::Ability: {
            const int idx = std::clamp(static_cast<int>(ability), 0, static_cast<int>(AbilityType::Count) - 1);
            return s.colAbilityType[idx];
        }
        case SoundClass::Impact: return s.colImpact;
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

    const float inner = radius * (compass ? 0.80f : 0.63f);
    const float outer = radius * 0.985f;
    const float badgeR = std::clamp(radius * 0.075f, 7.0f, 18.0f) * settings.iconScale;
    const float iconOrbit = radius * (compass ? 0.725f : 0.555f);
    const float widthScale = clampf(settings.indicatorWidth, 0.5f, 3.0f);

    for (const SoundEvent& e : snapshot.events) {
        float alpha = eventAlpha(e, settings, now);
        if (alpha < 0.01f) continue;
        const float* col = classColor(settings, e.cls, e.ability);
        const float bearing = e.glideAngleDeg;
        float unc = clampf(e.uncertaintyDeg * widthScale, 0.6f, 45.0f);
        float a0 = bearing - unc;
        float a1 = bearing + unc;

        gdiWedge(g, cx, cy, inner, outer + 4.0f, a0, a1, gdipColor(col, alpha * 0.09f));
        gdiWedge(g, cx, cy, inner, outer + 2.0f, a0, a1, gdipColor(col, alpha * 0.18f));
        gdiWedge(g, cx, cy, inner, outer, a0, a1, gdipColor(col, alpha * 0.85f));

        if (settings.indicatorNeedle) {
            gdiPrecisionNeedle(g, cx, cy, inner, outer, bearing, col, alpha);
        } else if (!compass) {
            Pt tip = pointOn(cx, cy, outer, bearing);
            float dotR = 2.5f + e.intensity * 3.5f;
            Gdiplus::SolidBrush dot(gdipColor(col, alpha * 0.95f));
            g.FillEllipse(&dot, tip.x - dotR, tip.y - dotR, dotR * 2.0f, dotR * 2.0f);
        }

        if (settings.icons) {
            Pt ip = pointOn(cx, cy, iconOrbit, bearing);
            drawEventIconGdi(g, ip.x, ip.y, badgeR, e, settings, alpha);
        }

        if (settings.labels) {
            Pt mid = pointOn(cx, cy, (inner + outer) * 0.5f, bearing);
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

void drawAntiFlashGdiplus(Gdiplus::Graphics& g, int width, int height,
                          const AntiFlashState& state, const Settings& settings, double now) {
    if (!state.active || width <= 0 || height <= 0) return;
    if (now < state.start || now > state.until) return;
    const float total = std::max(0.05f, static_cast<float>(state.until - state.start));
    const float elapsed = static_cast<float>(now - state.start);
    const float remaining = std::max(0.0f, total - elapsed);
    const float fadeIn = clampf(elapsed / 0.07f, 0.0f, 1.0f);
    const float fadeOut = clampf(remaining / 0.12f, 0.0f, 1.0f);
    const float fade = std::min(fadeIn, fadeOut);
    if (fade <= 0.01f) return;

    const float *col = settings.colAntiFlash;
    const float pulse = settings.antiFlashPulse
        ? 0.68f + 0.32f * std::sin((static_cast<float>(now) - static_cast<float>(state.start)) * 24.0f)
        : 1.0f;
    const float scale = std::max(0.5f, settings.antiFlashScale);
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);

    if (settings.antiFlashEdge) {
        // Layered edge glow: brightest at the screen border, fading inward.
        const float edge = std::min(w, h) * 0.085f * scale;
        constexpr int kBands = 18;
        for (int i = 0; i < kBands; ++i) {
            const float t = (static_cast<float>(i) + 0.5f) / kBands;
            const float bandW = edge / kBands;
            const float inset = static_cast<float>(i) * bandW;
            const float falloff = (1.0f - t) * (1.0f - t);
            float bandCol[4] = { col[0], col[1], col[2], col[3] * 0.62f * fade * pulse * falloff };
            Gdiplus::SolidBrush brush(gdipColor(bandCol, 1.0f));
            g.FillRectangle(&brush, 0.0f, inset, w, bandW + 0.5f);
            g.FillRectangle(&brush, 0.0f, h - inset - bandW, w, bandW + 0.5f);
            g.FillRectangle(&brush, inset, 0.0f, bandW + 0.5f, h);
            g.FillRectangle(&brush, w - inset - bandW, 0.0f, bandW + 0.5f, h);
        }
    }

    if (!settings.antiFlashBanner) return;

    const float bw = std::clamp(w * 0.36f, 420.0f, 780.0f) * scale;
    const float bh = 92.0f * scale;
    const float bx = (w - bw) * 0.5f;
    const float by = std::max(24.0f * scale, h * 0.10f);

    Gdiplus::GraphicsPath panel;
    roundedRectPath(panel, bx, by, bw, bh, 14.0f * scale);
    {
        Gdiplus::SolidBrush fill(Gdiplus::Color(static_cast<BYTE>(218.0f * fade), 11, 13, 19));
        g.FillPath(&fill, &panel);
    }
    {
        float borderCol[4] = { col[0], col[1], col[2], col[3] * fade * (0.75f + 0.25f * pulse) };
        Gdiplus::Pen pen(gdipColor(borderCol, 1.0f), 2.4f * scale);
        g.DrawPath(&pen, &panel);
    }
    {
        // Left accent strip inside the panel.
        Gdiplus::SolidBrush accent(gdipColor(col, fade));
        g.FillRectangle(&accent, bx + 14.0f * scale, by + 16.0f * scale, 5.0f * scale, bh - 32.0f * scale);
    }

    const float textX = bx + 34.0f * scale;
    {
        Gdiplus::Font title(L"Segoe UI", 25.0f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush titleBrush(gdipColor(col, fade));
        g.DrawString(L"FLASH INCOMING", -1, &title, Gdiplus::PointF(textX, by + 12.0f * scale), &titleBrush);
    }
    {
        Gdiplus::Font sub(L"Segoe UI", 12.5f * scale, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        const float subCol[4] = { 0.88f, 0.90f, 0.94f, 0.96f * fade };
        Gdiplus::SolidBrush subBrush(gdipColor(subCol, 1.0f));
        g.DrawString(L"Look away or turn from the flash before it pops", -1, &sub, 
                     Gdiplus::PointF(textX + 1.0f, by + 48.0f * scale), &subBrush);
    }
    {
        // Countdown bar: shrinks as the flash cue ages.
        const float barX = textX;
        const float barW = bw - (textX - bx) - 96.0f * scale;
        const float barY = by + bh - 20.0f * scale;
        const float barH = 5.0f * scale;
        const float track[4] = { 0.35f, 0.37f, 0.42f, 0.55f * fade };
        Gdiplus::SolidBrush trackBrush(gdipColor(track, 1.0f));
        g.FillRectangle(&trackBrush, barX, barY, barW, barH);
        Gdiplus::SolidBrush fillBrush(gdipColor(col, fade));
        g.FillRectangle(&fillBrush, barX, barY, barW * clampf(remaining / total, 0.0f, 1.0f), barH);
    }
    {
        // Direction dial: arrow points along the flash angle (0 = up/front).
        const float dialR = 25.0f * scale;
        const float dx = bx + bw - 50.0f * scale;
        const float dy = by + bh * 0.5f - 4.0f * scale;
        const float dial[4] = { 0.10f, 0.12f, 0.17f, 0.85f * fade };
        Gdiplus::SolidBrush dialBrush(gdipColor(dial, 1.0f));
        g.FillEllipse(&dialBrush, dx - dialR, dy - dialR, dialR * 2.0f, dialR * 2.0f);
        Gdiplus::Pen ringPen(gdipColor(col, 0.7f * fade * pulse), 1.8f * scale);
        g.DrawEllipse(&ringPen, dx - dialR, dy - dialR, dialR * 2.0f, dialR * 2.0f);

        Gdiplus::GraphicsState saved = g.Save();
        g.TranslateTransform(dx, dy);
        g.RotateTransform(state.angleDeg);
        const Gdiplus::PointF arrowPts[3] = {
            Gdiplus::PointF(0.0f, -dialR * 0.70f),
            Gdiplus::PointF(dialR * 0.42f, dialR * 0.22f),
            Gdiplus::PointF(-dialR * 0.42f, dialR * 0.22f)
        };
        Gdiplus::SolidBrush arrowBrush(gdipColor(col, fade));
        g.FillPolygon(&arrowBrush, arrowPts, 3);
        g.Restore(saved);

        // Second, dimmer arrowhead on the opposite side shows the dial axis.
        Gdiplus::GraphicsState backSaved = g.Save();
        g.TranslateTransform(dx, dy);
        g.RotateTransform(state.angleDeg + 180.0f);
        const Gdiplus::PointF tailPts[3] = {
            Gdiplus::PointF(0.0f, -dialR * 0.58f),
            Gdiplus::PointF(dialR * 0.26f, -dialR * 0.16f),
            Gdiplus::PointF(-dialR * 0.26f, -dialR * 0.16f)
        };
        float tailCol[4] = { col[0], col[1], col[2], 0.40f * fade };
        Gdiplus::SolidBrush tailBrush(gdipColor(tailCol, 1.0f));
        g.FillPolygon(&tailBrush, tailPts, 3);
        g.Restore(backSaved);

        wchar_t angleText[16];
        std::swprintf(angleText, 16, L"%03.0f", state.angleDeg);
        Gdiplus::Font angleFont(L"Segoe UI", 10.0f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush angleBrush(gdipColor(col, 0.95f * fade));
        Gdiplus::StringFormat centered;
        centered.SetAlignment(Gdiplus::StringAlignmentCenter);
        g.DrawString(angleText, -1, &angleFont,
                     Gdiplus::RectF(dx - 30.0f * scale, dy + dialR + 2.0f * scale, 60.0f * scale, 16.0f * scale),
                     &centered, &angleBrush);
    }
}

} // namespace radar
