// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
// "Neon eyes": the behaviour and the renderer. See neon_core.h. From espP4_AI
// (original work of that project); the renderer draws at a scale.
#include "neon_core.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace neon {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kEyeW = 104, kEyeH = 118;            // the base eye
constexpr float kEyeY = 138, kEyeSpread = 92;        // the centres: kWidth/2 -+ kEyeSpread
constexpr float kMouthY = 262, kBrowGap = 20;
// FNK0104: no glow band around the shapes (espP4_AI draws 18): it was most
// of the drawing time on the ESP32-S3. The neon ring of the eyes stays.
constexpr float kRing = 7;

float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
// std::hypot guards against overflow and is slow; the values here are small.
inline float Len(float x, float y) { return std::sqrt(x * x + y * y); }
float Mix(float a, float b, float t) { return a + (b - a) * t; }

// ---------------------------------------------------------------- the emotions
struct Look {
    float w, h, open, lid, tilt, smile, pupil;
    float brow_y, brow_tilt, brow_alpha;
    float mouth_w, curve, mouth_open, skew, blush;
};

constexpr Look kLooks[kEmotionCount] = {
    //  w     h    open  lid   tilt  smile pupil | brow y  tilt  alpha | mouth w curve open  skew  blush
    {1.00f, 1.00f, 1.00f, 0.00f, 0.00f, 0.00f, 0.42f, 0, 0.00f, 0.00f, 90, 0.25f, 0.00f, 0.00f, 0.0f},   // neutral
    {1.00f, 0.94f, 1.00f, 0.00f, 0.00f, 0.38f, 0.46f, -6, -0.08f, 0.55f, 112, 0.80f, 0.00f, 0.00f, 0.2f},  // happy
    {0.96f, 0.90f, 1.00f, 0.24f, -0.34f, 0.00f, 0.44f, 0, -0.42f, 1.00f, 72, -0.60f, 0.00f, 0.00f, 0.0f},  // sad
    {1.00f, 0.86f, 1.00f, 0.28f, 0.42f, 0.00f, 0.34f, 10, 0.50f, 1.00f, 80, -0.40f, 0.00f, 0.00f, 0.0f},   // angry
    {1.06f, 1.14f, 1.00f, 0.00f, 0.00f, 0.00f, 0.28f, -18, 0.00f, 1.00f, 46, 0.00f, 0.72f, 0.00f, 0.0f},   // surprised
    {1.00f, 0.90f, 0.34f, 0.10f, 0.00f, 0.00f, 0.42f, 6, 0.00f, 0.30f, 40, 0.10f, 0.00f, 0.00f, 0.0f},     // sleepy
    {0.98f, 0.90f, 1.00f, 0.22f, -0.36f, 0.00f, 0.50f, -2, -0.48f, 1.00f, 76, -0.75f, 0.30f, 0.00f, 0.1f}, // crying
    {0.98f, 0.96f, 1.00f, 0.12f, -0.24f, 0.00f, 0.36f, -8, -0.34f, 1.00f, 70, -0.30f, 0.00f, 0.15f, 0.0f}, // worried
    {0.90f, 1.12f, 1.00f, 0.00f, 0.00f, 0.00f, 0.22f, -16, -0.30f, 1.00f, 58, -0.45f, 0.48f, 0.00f, 0.0f}, // scared
    {1.02f, 0.72f, 1.00f, 0.14f, 0.00f, 0.00f, 0.38f, 8, 0.18f, 0.90f, 56, 0.02f, 0.00f, 0.00f, 0.0f},     // focused
    {1.00f, 1.00f, 1.00f, 0.00f, 0.00f, 0.00f, 0.38f, -4, 0.00f, 1.00f, 66, 0.00f, 0.00f, 0.45f, 0.0f},    // confused
    {0.94f, 0.86f, 1.00f, 0.00f, 0.00f, 0.20f, 0.46f, -2, -0.20f, 0.50f, 44, 0.35f, 0.00f, 0.00f, 1.0f},   // shy
    {1.00f, 0.92f, 0.50f, 0.24f, -0.10f, 0.00f, 0.40f, 4, -0.20f, 0.70f, 52, -0.25f, 0.12f, 0.00f, 0.0f},  // exhausted
    {1.04f, 0.82f, 1.00f, 0.00f, 0.00f, 0.66f, 0.46f, -12, -0.08f, 0.70f, 124, 0.95f, 0.78f, 0.00f, 0.35f},// laughing
    {1.04f, 1.04f, 1.00f, 0.00f, 0.00f, 0.10f, 0.62f, -8, -0.10f, 0.30f, 92, 0.70f, 0.00f, 0.00f, 0.6f},   // love
    {0.96f, 1.00f, 1.00f, 0.06f, -0.16f, 0.00f, 0.30f, -6, -0.24f, 0.80f, 62, -0.10f, 0.00f, 0.28f, 0.2f}, // nervous
    {1.00f, 0.96f, 1.00f, 0.00f, 0.00f, 0.24f, 0.46f, -6, 0.00f, 0.50f, 96, 0.75f, 0.24f, 0.30f, 0.2f},    // playful
    {0.96f, 0.90f, 0.16f, 0.20f, 0.00f, 0.00f, 0.40f, -6, -0.16f, 0.60f, 56, 0.00f, 1.00f, 0.00f, 0.0f},   // yawn
};

void Approach(float& value, float target, float k) { value += (target - value) * k; }

// ---------------------------------------------------------------- drawing
struct Rgb { float r, g, b; };

Rgb FromHex(uint32_t c) { return {float((c >> 16) & 255), float((c >> 8) & 255), float(c & 255)}; }
Rgb Mix(const Rgb& a, const Rgb& b, float t) { return {Mix(a.r, b.r, t), Mix(a.g, b.g, t), Mix(a.b, b.b, t)}; }

uint16_t Pack(const Rgb& c) { return static_cast<uint16_t>(((int(c.r) >> 3) << 11) | ((int(c.g) >> 2) << 5) | (int(c.b) >> 3)); }

// The output picture. Shapes are described in layout coordinates (the
// kWidth x kHeight canvas); a loop walks the output pixels of a layout box
// and C() gives the layout coordinate of a pixel centre. A() is the coverage
// of an edge at a layout distance, anti-aliased over one output pixel.
// The picture, or a horizontal strip [yb, ye) of it (px points at row yb).
struct Canvas {
    uint16_t* px;
    int w, h;
    float s, inv;
    int yb, ye;
    int X0(float c) const { return std::max(0, int(std::floor(c * s))); }
    int X1(float c) const { return std::min(w - 1, int(std::ceil(c * s))); }
    int Y0(float c) const { return std::max(yb, int(std::floor(c * s))); }
    int Y1(float c) const { return std::min(ye - 1, int(std::ceil(c * s))); }
    float C(int o) const { return (o + 0.5f) * inv; }
    float A(float d) const { return Clamp(0.5f - d * s, 0, 1); }
    void Set(int x, int y, uint16_t colour) {
        if (x >= 0 && y >= yb && x < w && y < ye) px[(y - yb) * w + x] = colour;
    }
    void Blend(int x, int y, const Rgb& c, float a) {
        if (a <= 0.004f || x < 0 || y < yb || x >= w || y >= ye) return;
        uint16_t& p = px[(y - yb) * w + x];
        if (a > 0.996f) a = 1;
        const float r = float((p >> 11) << 3), g = float(((p >> 5) & 63) << 2), b = float((p & 31) << 3);
        const int nr = int(Mix(r, c.r, a)), ng = int(Mix(g, c.g, a)), nb = int(Mix(b, c.b, a));
        p = static_cast<uint16_t>(((nr >> 3) << 11) | ((ng >> 2) << 5) | (nb >> 3));
    }
};

float SegmentDistance(float px, float py, float ax, float ay, float bx, float by) {
    const float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    const float len = vx * vx + vy * vy;
    const float t = len > 0 ? Clamp((wx * vx + wy * vy) / len, 0, 1) : 0;
    const float dx = wx - vx * t, dy = wy - vy * t;
    return std::sqrt(dx * dx + dy * dy);
}

// A line of points drawn as a round stroke with a soft light around it.
void Stroke(Canvas& cv, const float* xs, const float* ys, int n, float radius, const Rgb& c, float alpha, float glow) {
    if (alpha <= 0.01f || n < 2) return;
    constexpr int kMaxPoints = 48;
    if (n > kMaxPoints) n = kMaxPoints;
    const float reach = radius + glow + 1;
    float seg_left[kMaxPoints], seg_right[kMaxPoints], seg_top[kMaxPoints], seg_bottom[kMaxPoints];
    for (int i = 0; i + 1 < n; ++i) {
        seg_left[i] = std::min(xs[i], xs[i + 1]) - reach;
        seg_right[i] = std::max(xs[i], xs[i + 1]) + reach;
        seg_top[i] = std::min(ys[i], ys[i + 1]) - reach;
        seg_bottom[i] = std::max(ys[i], ys[i + 1]) + reach;
    }
    float x0 = xs[0], x1 = xs[0], y0 = ys[0], y1 = ys[0];
    for (int i = 1; i < n; ++i) {
        x0 = std::min(x0, xs[i]);
        x1 = std::max(x1, xs[i]);
        y0 = std::min(y0, ys[i]);
        y1 = std::max(y1, ys[i]);
    }
    const int left = cv.X0(x0 - reach), right = cv.X1(x1 + reach);
    const int top = cv.Y0(y0 - reach), bottom = cv.Y1(y1 + reach);
    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x) {
            const float fx = cv.C(x), fy = cv.C(y);
            float d = 1e9f;
            for (int i = 0; i + 1 < n; ++i) {
                if (fx < seg_left[i] || fx > seg_right[i] || fy < seg_top[i] || fy > seg_bottom[i]) continue;
                d = std::min(d, SegmentDistance(fx, fy, xs[i], ys[i], xs[i + 1], ys[i + 1]));
            }
            if (d > 1e8f) continue;
            d -= radius;
            const float core = cv.A(d);
            float a = core;
            if (glow > 0 && d > 0 && d < glow) {
                const float f = 1 - d / glow;
                a = std::max(a, 0.5f * f * f);
            }
            cv.Blend(x, y, c, a * alpha);
        }
    }
}

void Line(Canvas& cv, float ax, float ay, float bx, float by, float radius, const Rgb& c, float alpha, float glow) {
    const float xs[2] = {ax, bx}, ys[2] = {ay, by};
    Stroke(cv, xs, ys, 2, radius, c, alpha, glow);
}

void Disc(Canvas& cv, float cx, float cy, float r, const Rgb& c, float alpha) {
    for (int y = cv.Y0(cy - r - 1); y <= cv.Y1(cy + r + 1); ++y)
        for (int x = cv.X0(cx - r - 1); x <= cv.X1(cx + r + 1); ++x) {
            const float d = Len(cv.C(x) - cx, cv.C(y) - cy) - r;
            cv.Blend(x, y, c, cv.A(d) * alpha);
        }
}

// A falling drop: round below, drawn out to a point above.
void Drop(Canvas& cv, float cx, float cy, float r, const Rgb& c, float alpha) {
    const float tip = 2.4f * r;
    for (int y = cv.Y0(cy - tip - 1); y <= cv.Y1(cy + r + 1); ++y)
        for (int x = cv.X0(cx - r - 1); x <= cv.X1(cx + r + 1); ++x) {
            const float fx = cv.C(x) - cx, fy = cv.C(y) - cy;
            const float width = fy >= 0 ? 0 : r * std::max(0.0f, 1 + fy / tip);
            const float d = fy >= 0 ? Len(fx, fy) - r : (fy < -tip ? 2.0f * cv.inv : std::fabs(fx) - width);
            cv.Blend(x, y, c, cv.A(d) * alpha);
        }
}

// A soft spot (the blush).
void Spot(Canvas& cv, float cx, float cy, float rx, float ry, const Rgb& c, float alpha) {
    for (int y = cv.Y0(cy - ry); y <= cv.Y1(cy + ry); ++y)
        for (int x = cv.X0(cx - rx); x <= cv.X1(cx + rx); ++x) {
            const float u = (cv.C(x) - cx) / rx, v = (cv.C(y) - cy) / ry, q = u * u + v * v;
            if (q < 1) cv.Blend(x, y, c, alpha * (1 - q) * (1 - q));
        }
}

bool InHeart(float u, float v) {                     // the unit heart, v grows upwards
    const float a = u * u + v * v - 1;
    return a * a * a - u * u * v * v * v <= 0;
}

float RoundBox(float x, float y, float hw, float hh, float r) {
    const float qx = std::fabs(x) - hw + r, qy = std::fabs(y) - hh + r;
    const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

void DrawEye(Canvas& cv, const Pose& p, const Colours& col, int index, float cx, float cy) {
    const Eye& e = p.eye[index];
    const Rgb light = FromHex(col.light), bg = FromHex(col.background);
    const Rgb inside = Mix(bg, light, 0.16f), white = Mix(light, {255, 255, 255}, 0.75f);
    const float hw = 0.5f * kEyeW * e.width;
    const float hh = 0.5f * kEyeH * e.height * Clamp(e.open, 0, 1);
    if (hh < 6) {                                    // closed: a bow, up when it smiles, down when it sleeps
        float xs[13], ys[13];
        const float bow = e.smile > 0.15f ? -18.0f : 10.0f;
        for (int i = 0; i < 13; ++i) {
            const float t = i / 12.0f;
            xs[i] = cx - hw * 0.86f + t * hw * 1.72f;
            ys[i] = cy + bow * 4 * t * (1 - t);
        }
        Stroke(cv, xs, ys, 13, kRing * 0.55f, light, 1.0f, 0);
        return;
    }
    const float corner = std::min(hw, hh) * 0.82f;
    const float inner = index == 0 ? 1.0f : -1.0f;   // the direction of the nose
    const float lid_y = cy - hh + e.lid * 2 * hh;
    const float slope = e.tilt * inner * 0.55f;
    const float bow_r = hw * 1.5f;
    const float bow_cy = cy + hh + bow_r - e.smile * hh * 1.25f;
    const float iris = p.pupil * std::min(hw, hh);
    const float ix = cx + Clamp(p.look_x, -(hw - iris - kRing), hw - iris - kRing);
    const float iy = cy + Clamp(p.look_y, -std::max(0.0f, hh - iris - kRing), std::max(0.0f, hh - iris - kRing));
    const bool upper = e.lid > 0.02f || std::fabs(e.tilt) > 0.02f, lower = e.smile > 0.02f;
    const uint16_t inside565 = Pack(inside);
    const float busy = iris * (p.hearts > 0.01f ? 1.5f : 1.0f) + 1.5f;       // the square around the iris

    const float edge_margin = cv.inv;  // one output pixel, the anti-aliased edge
    for (int y = cv.Y0(cy - hh - edge_margin); y <= cv.Y1(cy + hh + edge_margin); ++y) {
        for (int x = cv.X0(cx - hw - edge_margin); x <= cv.X1(cx + hw + edge_margin); ++x) {
            const float fx = cv.C(x), fy = cv.C(y);
            const float d = RoundBox(fx - cx, fy - cy, hw, hh, corner);
            if (d >= edge_margin) continue;
            // how much of the pixel the lids leave visible, and how far it is from the edge of a lid
            float visible = 1, edge = 1e9f;
            if (upper) {
                const float above = fy - (lid_y + slope * (fx - cx));
                visible = Clamp(above * cv.s + 0.5f, 0, 1);
                edge = std::min(edge, std::fabs(above - kRing * 0.5f));
            }
            if (lower) {
                const float outside = Len(fx - cx, fy - bow_cy) - bow_r;
                visible *= Clamp(outside * cv.s + 0.5f, 0, 1);
                edge = std::min(edge, std::fabs(outside - kRing * 0.5f));
            }
            if (visible <= 0) continue;
            if (visible >= 1 && d < -(kRing + cv.inv) && edge > kRing + cv.inv &&
                (std::fabs(fx - ix) > busy || std::fabs(fy - iy) > busy)) {
                cv.Set(x, y, inside565);
                continue;
            }
            const float shape = cv.A(d) * visible;
            if (shape <= 0) continue;
            cv.Blend(x, y, inside, shape);
            // the iris: a disc with a bright core and a spark, or a heart
            const float di = Len(fx - ix, fy - iy) - iris;
            if (p.hearts < 0.99f) {
                cv.Blend(x, y, light, cv.A(di) * shape * (1 - p.hearts));
                cv.Blend(x, y, white, cv.A(di + iris * 0.45f) * shape * (1 - p.hearts));
                const float spark = Len(fx - (ix + iris * 0.42f), fy - (iy - iris * 0.46f)) - iris * 0.17f;
                cv.Blend(x, y, {255, 255, 255}, cv.A(spark) * shape * (1 - p.hearts));
            }
            if (p.hearts > 0.01f) {
                const float beat = 1 + 0.07f * std::sin(p.clock_ms * 2 * kPi / 700);
                const float s = iris * 0.92f * beat;
                int in = 0;
                for (int sy = 0; sy < 2; ++sy)
                    for (int sx = 0; sx < 2; ++sx)
                        if (InHeart(((x + 0.25f + 0.5f * sx) * cv.inv - ix) / s,
                                    (iy - (y + 0.25f + 0.5f * sy) * cv.inv) / s + 0.1f)) ++in;
                cv.Blend(x, y, {255, 74, 128}, in * 0.25f * shape * p.hearts);
            }
            // the neon ring and the lines of the lids
            const float ring = cv.A(std::fabs(d + kRing * 0.5f) - kRing * 0.5f);
            cv.Blend(x, y, light, ring * visible);
            cv.Blend(x, y, light, cv.A(edge - kRing * 0.5f) * shape);
        }
    }
}

void DrawMouth(Canvas& cv, const Pose& p, const Colours& col, float cx, float cy) {
    const Rgb light = FromHex(col.light), bg = FromHex(col.background);
    constexpr int kN = 19;
    float xs[kN], up[kN], low[kN];
    const float w = p.mouth_width, open = Clamp(p.mouth_open, 0, 1);
    for (int i = 0; i < kN; ++i) {
        const float t = i / float(kN - 1), bell = 4 * t * (1 - t);
        xs[i] = cx - w / 2 + t * w;
        const float skew = p.mouth_skew * 18 * (t - 0.5f);
        // the middle of a smiling mouth hangs below its corners
        up[i] = cy + p.mouth_curve * 24 * (bell - 0.5f) - open * 13 * bell - skew;
        low[i] = cy + p.mouth_curve * 24 * (bell - 0.5f) + open * 40 * bell - skew;
    }
    if (open < 0.06f) {
        Stroke(cv, xs, up, kN, 4.2f, light, 1.0f, 0);
        return;
    }
    const Rgb inside = Mix(bg, light, 0.30f);
    for (int x = cv.X0(xs[0]); x <= cv.X1(xs[kN - 1]); ++x) {
        const float t = Clamp((cv.C(x) - xs[0]) / (xs[kN - 1] - xs[0]), 0, 1) * (kN - 1);
        const int i = std::min(int(t), kN - 2);
        // the rows between the lips, in output pixels
        const float a = Mix(up[i], up[i + 1], t - i) * cv.s, b = Mix(low[i], low[i + 1], t - i) * cv.s;
        for (int y = std::max(cv.yb, int(a)); y <= std::min(cv.ye - 1, int(b) + 1); ++y)
            cv.Blend(x, y, inside, Clamp(y + 1 - a, 0, 1) * Clamp(b - y, 0, 1));
    }
    float ring_x[2 * kN + 1], ring_y[2 * kN + 1];
    for (int i = 0; i < kN; ++i) {
        ring_x[i] = xs[i];
        ring_y[i] = up[i];
        ring_x[kN + i] = xs[kN - 1 - i];
        ring_y[kN + i] = low[kN - 1 - i];
    }
    ring_x[2 * kN] = xs[0];
    ring_y[2 * kN] = up[0];
    Stroke(cv, ring_x, ring_y, 2 * kN + 1, 3.6f, light, 1.0f, 0);
}

void DrawEffects(Canvas& cv, const Pose& p, const Colours& col) {
    const Rgb light = FromHex(col.light), water = Mix(light, {255, 255, 255}, 0.35f);
    const float t = p.clock_ms / 1000.0f;
    if (p.tears) {
        for (int side = 0; side < 2; ++side) {
            for (int k = 0; k < 2; ++k) {
                const float phase = std::fmod(t * 0.9f + k * 0.5f + side * 0.23f, 1.0f);
                const float x = kWidth / 2 + p.dx + (side ? 1 : -1) * (kEyeSpread + 30);
                const float y = kEyeY + p.dy + 56 + phase * 78;
                const float a = std::min(1.0f, (1 - phase) * 2.2f);
                Drop(cv, x, y, 6.5f, water, a);
            }
        }
    }
    if (p.sweat) {
        const float y = 62 + 7 * std::sin(t * 2.2f);
        Drop(cv, 408, y + 10, 9.5f, water, 0.95f);
    }
    if (p.zzz) {
        for (int k = 0; k < 3; ++k) {
            const float phase = std::fmod(t * 0.33f + k / 3.0f, 1.0f);
            const float s = 8 + 14 * phase, x = 330 + 80 * phase, y = 88 - 66 * phase;
            const float xs[4] = {x, x + s, x, x + s}, ys[4] = {y, y, y + s, y + s};
            Stroke(cv, xs, ys, 4, 2.2f, light, std::sin(phase * kPi), 0);
        }
    }
    if (p.dots) {
        for (int k = 0; k < 3; ++k) {
            const float wave = 0.5f + 0.5f * std::sin(t * 6 - k * 1.1f);
            Disc(cv, kWidth / 2 + (k - 1) * 26.0f, 34 - 5 * wave, 5 + 2.5f * wave, light, 0.35f + 0.65f * wave);
        }
    }
    if (p.waves) {                                   // listening: waves of sound at both sides
        for (int side = 0; side < 2; ++side) {
            for (int k = 0; k < 3; ++k) {
                const float phase = std::fmod(t * 0.8f + k / 3.0f, 1.0f);
                const float r = 20 + 34 * (1 - phase), base = side ? kWidth - 62 : 62;
                float xs[9], ys[9];
                for (int i = 0; i < 9; ++i) {
                    const float a = (-0.72f + 1.44f * i / 8.0f) + (side ? 0 : kPi);
                    xs[i] = base + r * std::cos(a);
                    ys[i] = 214 + r * std::sin(a);
                }
                Stroke(cv, xs, ys, 9, 1.8f, light, 0.75f * std::sin(phase * kPi), 0);
            }
        }
    }
    if (p.notes) {
        for (int k = 0; k < 2; ++k) {
            const float phase = std::fmod(t * 0.4f + k * 0.5f, 1.0f);
            const float x = k ? 400 - 14 * std::sin(phase * 6) : 52 + 14 * std::sin(phase * 6);
            const float y = 250 - 190 * phase, a = std::sin(phase * kPi);
            Disc(cv, x, y, 7.5f, light, a);
            Line(cv, x + 6, y, x + 6, y - 27, 2.0f, light, a, 0);
            Line(cv, x + 6, y - 27, x + 18, y - 20, 2.0f, light, a, 0);
        }
    }
}

}  // namespace

// ---------------------------------------------------------------- behaviour
uint32_t Animator::Random(uint32_t n) {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return n ? rng_ % n : 0;
}

void Animator::Reset(uint32_t seed) {
    *this = Animator();
    rng_ = seed ? seed : 1;
}

void Animator::SetEmotion(int emotion, uint32_t now_ms) {
    if (emotion < 0 || emotion >= kEmotionCount) emotion = kNeutral;
    emotion_ = emotion;
    emotion_since_ = now_ms;
}

void Animator::SetSpeech(uint8_t level, uint32_t now_ms) {
    speech_ = level;
    if (level > 0) speech_ms_ = now_ms;
}

void Animator::Beat(uint32_t now_ms, uint8_t strength) {
    if (!music_ || strength < 30 || (beat_ms_ && now_ms - beat_ms_ < 260)) return;
    if (beat_ms_ && now_ms - beat_ms_ < 1200) beat_period_ = (beat_period_ * 3 + std::clamp<uint32_t>(now_ms - beat_ms_, 360, 900)) / 4;
    beat_ms_ = now_ms;
}

void Animator::Blink(uint32_t now_ms) {
    blinking_ = true;
    blink_start_ = now_ms;
}

void Animator::Wink(bool left, uint32_t duration_ms, uint32_t now_ms) {
    wink_left_ = left;
    wink_until_ = now_ms + duration_ms;
}

void Animator::Wake(uint32_t now_ms) {
    wake_until_ = now_ms + 900;
    idle_s_ = 0;
    Blink(now_ms);
}

Pose Animator::Target(uint32_t now_ms) {
    const bool resting = app_ == App::Idle && !music_ && now_ms >= wake_until_;
    int emotion = emotion_;
    const bool asleep = resting && idle_s_ >= 420;
    const bool drowsy = resting && !asleep && idle_s_ >= 180 && emotion == kNeutral;
    if (now_ms < wake_until_) emotion = kSurprised;
    else if (drowsy) emotion = kSleepy;
    const bool dancing = music_ && app_ == App::Idle;
    if (dancing && emotion == kNeutral) emotion = kHappy;

    const Look& k = kLooks[emotion];
    Pose t;
    for (int i = 0; i < 2; ++i) t.eye[i] = {k.w, k.h, k.open, k.lid, k.tilt, k.smile};
    t.pupil = k.pupil;
    t.brow_y[0] = t.brow_y[1] = k.brow_y;
    t.brow_tilt[0] = t.brow_tilt[1] = k.brow_tilt;
    t.brow_alpha = k.brow_alpha;
    t.mouth_width = k.mouth_w;
    t.mouth_curve = k.curve;
    t.mouth_open = k.mouth_open;
    t.mouth_skew = k.skew;
    t.blush = k.blush;
    t.look_x = look_target_x_;
    t.look_y = look_target_y_;
    t.dy = 2.2f * std::sin(now_ms * 2 * kPi / 4200.0f);               // breathing
    t.clock_ms = now_ms;

    switch (emotion) {
        case kConfused:
            t.eye[0].height = 1.10f;
            t.eye[1].height = 0.70f;
            t.brow_y[0] = -18;
            t.brow_y[1] = 6;
            t.brow_tilt[1] = 0.34f;
            break;
        case kShy:
            t.look_x = -16;
            t.look_y = 14;
            break;
        case kLaughing:
            t.dy += 5 * std::fabs(std::sin(now_ms * 2 * kPi / 330.0f));
            t.mouth_open *= 0.75f + 0.25f * std::fabs(std::sin(now_ms * 2 * kPi / 330.0f));
            break;
        case kNervous:
            t.look_x += ((now_ms / 130) % 2 ? 5.0f : -5.0f);
            t.sweat = true;
            break;
        case kScared:
            t.dx = (now_ms / 60) % 2 ? 1.5f : -1.5f;
            t.sweat = true;
            break;
        case kExhausted:
            t.sweat = true;
            break;
        case kCrying:
            t.tears = true;
            break;
        case kLove:
            t.hearts = 1;
            break;
        case kPlayful:
            if ((now_ms - emotion_since_) % 2600 < 900) {
                t.eye[1].open = 0;
                t.eye[1].smile = 0.6f;
            }
            break;
        case kYawn: {
            const float cycle = std::sin(((now_ms - emotion_since_) % 2800) / 2800.0f * kPi);
            t.mouth_open = cycle;
            t.eye[0].open = t.eye[1].open = Mix(0.55f, 0.06f, cycle);
            break;
        }
        default:
            break;
    }
    if (app_ == App::Listening) {
        t.waves = true;
        t.eye[0].height *= 1.05f;
        t.eye[1].height *= 1.05f;
        t.look_x = 0;
        t.look_y = 0;
    } else if (app_ == App::Thinking) {
        t.dots = true;
        t.look_x = (now_ms / 1100) % 2 ? 18.0f : -18.0f;
        t.look_y = -18;
        t.mouth_skew += 0.3f;
        t.mouth_width = std::min(t.mouth_width, 62.0f);
    } else if (app_ == App::Speaking) {
        if (now_ms - speech_ms_ < 260 && speech_ > 2) {
            const float voice = Clamp((speech_ - 2) / 45.0f, 0, 1);
            t.mouth_open = std::max(t.mouth_open * 0.3f, 0.12f + 0.88f * voice);
            t.mouth_width = Mix(t.mouth_width, 74, voice * 0.6f);
            t.dy -= 2.5f * voice;
        } else if (emotion != kLaughing && emotion != kSurprised) {
            t.mouth_open = 0;
        }
    }
    if (dancing) {
        const uint32_t since = beat_ms_ ? now_ms - beat_ms_ : now_ms % beat_period_;
        const float phase = Clamp(since / float(beat_period_), 0, 1);
        t.dy += 9 * (1 - phase) * (1 - phase) - 3;
        t.dx = 9 * std::sin(now_ms * kPi / (2.0f * beat_period_));
        t.eye[0].smile = std::max(t.eye[0].smile, 0.34f);
        t.eye[1].smile = std::max(t.eye[1].smile, 0.34f);
        t.notes = true;
    }
    if (asleep) {
        t.eye[0].open = t.eye[1].open = 0;
        t.eye[0].smile = t.eye[1].smile = 0;
        t.mouth_open = 0.08f + 0.07f * std::sin(now_ms * 2 * kPi / 4200.0f);
        t.mouth_width = 34;
        t.brow_alpha = 0;
        t.zzz = true;
    }
    if (now_ms < wink_until_) {
        const int i = wink_left_ ? 0 : 1;
        t.eye[i].open = 0;
        t.eye[i].smile = 0.6f;
        t.mouth_curve = std::max(t.mouth_curve, 0.65f);
    }
    return t;
}

const Pose& Animator::Step(uint32_t now_ms) {
    if (!started_) {
        started_ = true;
        last_ms_ = now_ms;
        blink_at_ = now_ms + 1500;
        look_at_ = now_ms + 3000;
        pose_ = Target(now_ms);
        frame_ = pose_;
        return frame_;
    }
    const float steps = Clamp((now_ms - last_ms_) / 33.0f, 0, 6);
    last_ms_ = now_ms;
    // an emotion goes away by itself when nothing happens
    if (emotion_ != kNeutral && app_ == App::Idle && now_ms - emotion_since_ > 15000) emotion_ = kNeutral;
    if (now_ms >= look_at_) {
        const bool centre = Random(100) < 45;
        look_target_x_ = centre ? 0.0f : float(int(Random(37)) - 18);
        look_target_y_ = centre ? 0.0f : float(int(Random(21)) - 10);
        look_at_ = now_ms + 1400 + Random(2800);
    }
    if (now_ms >= blink_at_) {
        Blink(now_ms);
        double_blink_ = Random(100) < 14;
        blink_at_ = now_ms + (double_blink_ ? 330 : 2400 + Random(3600));
    }

    const Pose target = Target(now_ms);
    const float k = 1 - std::pow(0.62f, steps), fast = 1 - std::pow(0.35f, steps);
    for (int i = 0; i < 2; ++i) {
        Eye& e = pose_.eye[i];
        const Eye& g = target.eye[i];
        Approach(e.width, g.width, k);
        Approach(e.height, g.height, k);
        Approach(e.open, g.open, fast);
        Approach(e.lid, g.lid, k);
        Approach(e.tilt, g.tilt, k);
        Approach(e.smile, g.smile, k);
        Approach(pose_.brow_y[i], target.brow_y[i], k);
        Approach(pose_.brow_tilt[i], target.brow_tilt[i], k);
    }
    Approach(pose_.pupil, target.pupil, k);
    Approach(pose_.look_x, target.look_x, k);
    Approach(pose_.look_y, target.look_y, k);
    Approach(pose_.brow_alpha, target.brow_alpha, k);
    Approach(pose_.mouth_width, target.mouth_width, k);
    Approach(pose_.mouth_curve, target.mouth_curve, k);
    Approach(pose_.mouth_open, target.mouth_open, fast);
    Approach(pose_.mouth_skew, target.mouth_skew, k);
    Approach(pose_.blush, target.blush, k);
    Approach(pose_.hearts, target.hearts, k);
    pose_.dx = target.dx;
    pose_.dy = target.dy;
    pose_.tears = target.tears;
    pose_.sweat = target.sweat;
    pose_.zzz = target.zzz;
    pose_.dots = target.dots;
    pose_.notes = target.notes;
    pose_.waves = target.waves;
    pose_.clock_ms = now_ms;

    // The blink is laid over the eyes of this frame only: the smoothed state stays as it is.
    frame_ = pose_;
    if (blinking_) {
        const uint32_t t = now_ms - blink_start_;
        if (t >= 230) {
            blinking_ = false;
        } else {
            const float closed = t < 80 ? t / 80.0f : (t < 110 ? 1.0f : 1.0f - (t - 110) / 120.0f);
            for (Eye& e : frame_.eye) e.open *= 1 - closed;
        }
    }
    return frame_;
}

// ---------------------------------------------------------------- the frame
namespace {
void DrawFrame(Canvas& cv, const Pose& p, const Colours& col) {
    const Rgb light = FromHex(col.light);
    const float cx = kWidth / 2 + p.dx;
    for (int i = 0; i < 2; ++i) {
        const float side = i ? 1.0f : -1.0f;
        const float ex = cx + side * kEyeSpread, ey = kEyeY + p.dy;
        if (p.blush > 0.02f) Spot(cv, ex + side * 22, ey + 84, 48, 22, {255, 92, 140}, 0.75f * p.blush);
        DrawEye(cv, p, col, i, ex, ey);
        if (p.brow_alpha > 0.03f) {
            const float inner = i == 0 ? 1.0f : -1.0f;
            const float by = ey - 0.5f * kEyeH * p.eye[i].height - kBrowGap + p.brow_y[i];
            const float lean = p.brow_tilt[i] * 26;
            Line(cv, ex - inner * 36, by - lean * 0.5f, ex + inner * 36, by + lean * 0.5f, 4.5f, light, p.brow_alpha, 0);
        }
    }
    DrawMouth(cv, p, col, cx, kMouthY + p.dy);
    DrawEffects(cv, p, col);
}
}  // namespace

void Render(const Pose& p, const Colours& col, uint16_t* pixels, int width, int height) {
    // Straight into the picture (PSRAM): no internal RAM is used.
    std::fill(pixels, pixels + static_cast<size_t>(width) * height, Pack(FromHex(col.background)));
    const float scale = static_cast<float>(width) / kWidth;
    Canvas cv{pixels, width, height, scale, 1.0f / scale, 0, height};
    DrawFrame(cv, p, col);
}

uint32_t Fingerprint(const Pose& p) {
    uint32_t h = 2166136261u;
    const auto add = [&h](float v, float step) {
        h = (h ^ static_cast<uint32_t>(static_cast<int32_t>(std::lround(v / step)))) * 16777619u;
    };
    for (const Eye& e : p.eye) {
        add(e.width, 0.01f);
        add(e.height * e.open, 0.008f);
        add(e.lid, 0.01f);
        add(e.tilt, 0.02f);
        add(e.smile, 0.01f);
    }
    add(p.pupil, 0.01f);
    add(p.look_x, 1);
    add(p.look_y, 1);
    for (int i = 0; i < 2; ++i) {
        add(p.brow_y[i], 1);
        add(p.brow_tilt[i], 0.04f);
    }
    add(p.brow_alpha, 0.05f);
    add(p.mouth_width, 1);
    add(p.mouth_curve, 0.04f);
    add(p.mouth_open, 0.025f);
    add(p.mouth_skew, 0.05f);
    add(p.dx, 1);
    add(p.dy, 1);
    add(p.blush, 0.05f);
    add(p.hearts, 0.05f);
    const int effects = p.tears | (p.sweat << 1) | (p.zzz << 2) | (p.dots << 3) | (p.notes << 4) | (p.waves << 5);
    add(float(effects), 1);
    if (effects || p.hearts > 0.5f) add(float(p.clock_ms / 50), 1);       // the moving effects: up to 20 frames a second
    return h;
}

}  // namespace neon
