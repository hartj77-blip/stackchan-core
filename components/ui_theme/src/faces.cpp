// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// The themes' own characters in place of the robot's face:
//   WinXP  an office-assistant paperclip on a sheet of yellow note paper,
//          over the rolling-hills desktop: googly eyes that follow the gaze
//          and blink, heavy eyebrows that carry the expression, a little
//          bounce while speaking
//   Mac    a glowing voice-assistant orb on black: colour blobs that drift
//          inside it, swell with the voice and tint with the mood
// Both are drawn here from scratch (no Microsoft or Apple artwork).

#include <algorithm>
#include <cmath>
#include <cstring>

#include <esp_heap_caps.h>

#include "skins.hpp"

namespace stackchan::ui::detail {

namespace {

constexpr int kW = 320, kH = 240;
constexpr float kPi = 3.14159265f;

enum Expr { Neutral, Happy, Sad, Angry, Doubt, Sleepy };

// A full-screen picture decoded once and kept (PSRAM), so it costs a copy a
// frame, not a JPEG decode.
void backdrop(Canvas& cv, const char* art)
{
    static const char* cached = nullptr;
    static std::uint16_t* pixels = nullptr;
    std::uint16_t* fb = cv.framebuffer_mut();
    if (fb == nullptr || cv.width() != kW || cv.height() != kH) {
        blit(cv, art, 0, 0);
        return;
    }
    const std::size_t n = std::size_t(kW) * kH;
    if (cached != art) {
        if (pixels == nullptr) pixels = static_cast<std::uint16_t*>(heap_caps_malloc(n * 2, MALLOC_CAP_SPIRAM));
        if (pixels == nullptr || !blit(cv, art, 0, 0)) {
            blit(cv, art, 0, 0);
            return;
        }
        std::memcpy(pixels, fb, n * 2);
        cached = art;
        return;
    }
    std::memcpy(fb, pixels, n * 2);
}

// ---- the paperclip -----------------------------------------------------------

struct P {
    float x, y;
};

// The paperclip's size: everything below (wire, eyes, brows) scales with it.
constexpr float kS = 0.8f;

// The wire, as a polyline: a Gem clip standing up.
int clip_path(P* out, float ox, float oy)
{
    int n = 0;
    constexpr float k = 1.12f * kS;
    auto line = [&](float x, float y) { out[n++] = {ox + x * k, oy + y * k}; };
    auto arc = [&](float cx, float cy, float r, float a0, float a1) {
        constexpr int kSteps = 14;
        for (int i = 1; i <= kSteps; ++i) {
            const float a = a0 + (a1 - a0) * i / kSteps;
            out[n++] = {ox + (cx + r * std::cos(a)) * k, oy + (cy + r * std::sin(a)) * k};
        }
    };
    line(-18, 92);                       // the inner leg's end
    line(-18, 2);
    arc(0, 2, 18, kPi, 2 * kPi);         // the small top bend
    line(18, 108);
    arc(-6, 108, 24, 0, kPi);            // the bottom bend
    line(-30, -18);
    arc(2, -18, 32, kPi, 2 * kPi);       // the big top bend
    line(34, 78);                        // the outer leg's end
    return n;
}

void wire(Canvas& cv, const P* p, int n, float r, std::uint16_t c)
{
    for (int i = 0; i + 1 < n; ++i) cv.drawWideLine(int(p[i].x), int(p[i].y), int(p[i + 1].x), int(p[i + 1].y), r, c);
    for (int i = 0; i < n; ++i) cv.fillSmoothCircle(int(p[i].x), int(p[i].y), int(r), c);
}

void brow(Canvas& cv, float x0, float y0, float x1, float y1, float bend)
{
    // A thick slightly curved stroke: three short segments.
    const std::uint16_t c = c565(cv, hex(0x26262A));
    const float mx = (x0 + x1) / 2, my = (y0 + y1) / 2 - bend;
    cv.drawWideLine(int(x0), int(y0), int(mx), int(my), 3.2f * kS, c);
    cv.drawWideLine(int(mx), int(my), int(x1), int(y1), 3.2f * kS, c);
}

void eye(Canvas& cv, float cx, float cy, const FaceView& v, int expr, bool left)
{
    const std::uint16_t ink = c565(cv, hex(0x1A1A1E)), white = c565(cv, hex(0xFFFFFF));
    constexpr int kR = int(15 * kS);
    const bool closed = v.eye_open < 0.4f;
    if (expr == Happy && !closed) {
        // Smiling eyes: ^ ^
        cv.drawWideLine(int(cx - 11 * kS), int(cy + 4 * kS), int(cx), int(cy - 7 * kS), 3.0f * kS, ink);
        cv.drawWideLine(int(cx), int(cy - 7 * kS), int(cx + 11 * kS), int(cy + 4 * kS), 3.0f * kS, ink);
        return;
    }
    cv.fillSmoothCircle(int(cx), int(cy), kR + 2, ink);
    cv.fillSmoothCircle(int(cx), int(cy), kR, white);
    if (closed) {
        cv.fillSmoothCircle(int(cx), int(cy), kR, c565(cv, hex(0xB8BEC8)));
        cv.drawWideLine(int(cx - kR + 2), int(cy + 2), int(cx + kR - 2), int(cy + 2), 2.0f, ink);
        return;
    }
    const float gx = std::clamp(v.gaze_x, -1.0f, 1.0f), gy = std::clamp(v.gaze_y, -1.0f, 1.0f);
    float px = cx + gx * 6 * kS, py = cy + gy * 6 * kS;
    if (v.listening) py -= 3 * kS; // looking up, attentive
    cv.fillSmoothCircle(int(px), int(py), int(6 * kS), ink);
    cv.fillSmoothCircle(int(px - 2), int(py - 2), 2, white);
    if (expr == Sleepy) {
        // Heavy lids.
        cv.fillRect(int(cx - kR - 2), int(cy - kR - 2), 2 * kR + 4, kR + 2, c565(cv, hex(0xB8BEC8)));
        cv.drawWideLine(int(cx - kR), int(cy), int(cx + kR), int(cy), 1.8f, ink);
    }
    (void)left;
}

bool paperclip(Canvas& cv, const FaceView& v)
{
    backdrop(cv, "luna_desktop");
    const int expr = v.expression;
    const float t = v.now_ms / 1000.0f;
    // A gentle sway, a breath, and a bounce with the voice.
    const float ox = 168 + std::sin(t * 0.8f) * 3;
    // Its foot stays on the paper (y ~ 220) whatever its size.
    const float oy = 220 - 148 * kS - v.breath * 3 - v.mouth_open * 7 - (v.listening ? 3 : 0);

    // The sheet of note paper it's clipped to.
    const std::uint16_t paper = c565(cv, hex(0xFFF6A8)), lines = c565(cv, hex(0x9DB8E8)), edge = c565(cv, hex(0xC9B65A));
    cv.fillTriangle(96, 150, 236, 140, 246, 214, paper);
    cv.fillTriangle(96, 150, 246, 214, 92, 222, paper);
    cv.drawLine(96, 150, 236, 140, edge);
    cv.drawLine(236, 140, 246, 214, edge);
    for (int i = 0; i < 4; ++i) {
        const int y0 = 164 + i * 14;
        cv.drawLine(98 + i / 2, y0 - 1, 240 + i, y0 - 11 + 2, lines);
    }
    cv.drawLine(116, 150, 112, 220, c565(cv, hex(0xE89A9A))); // the margin

    // The wire: dark edge, steel, a highlight.
    static P pts[64];
    const int n = clip_path(pts, ox, oy);
    wire(cv, pts, n, 6.0f * kS, c565(cv, hex(0x3A3E46)));
    wire(cv, pts, n, 4.2f * kS, c565(cv, hex(0xA6ADB8)));
    for (int i = 0; i < n; ++i) pts[i] = {pts[i].x - 1.5f * kS, pts[i].y - 1.5f * kS};
    wire(cv, pts, n, 1.2f, c565(cv, hex(0xEEF1F6)));

    // Eyes on the upper loop, eyebrows above them.
    const float lx = ox - 19 * kS, rx = ox + 21 * kS, ey = oy + 8 * kS;
    eye(cv, lx, ey + 2 * kS, v, expr, true);
    eye(cv, rx, ey, v, expr, false);
    const float lift = (v.mouth_open * 5 + (v.listening ? 4 : 0)) * kS;
    const float by = ey - 24 * kS - lift;
    // A brow from (x0, y0) to (x1, y1), in unscaled offsets from the eye.
    auto b = [&](float ex, float x0, float y0, float x1, float y1, float bend) {
        brow(cv, ex + x0 * kS, by + y0 * kS, ex + x1 * kS, by + y1 * kS, bend * kS);
    };
    switch (expr) {
    case Happy: b(lx, -13, -2, 11, -4, 5); b(rx, -11, -4, 13, -2, 5); break;
    case Sad: b(lx, -13, 6, 11, -4, 1); b(rx, -11, -4, 13, 6, 1); break;
    case Angry: b(lx, -13, -4, 12, 8, -1); b(rx, -12, 8, 13, -4, -1); break;
    case Doubt: b(lx, -13, -6, 11, -8, 4); b(rx, -11, 4, 13, 4, 0); break;
    case Sleepy: b(lx, -13, 6, 11, 6, 1); b(rx, -11, 4, 13, 4, 1); break;
    default: b(lx, -13, 0, 11, -2, 3); b(rx, -11, -2, 13, 0, 3); break;
    }
    return true;
}

// ---- the orb ---------------------------------------------------------------------

struct Blob {
    std::uint8_t r, g, b;
    float speed, phase, orbit;
};

bool orb(Canvas& cv, const FaceView& v)
{
    std::uint16_t* fb = cv.framebuffer_mut();
    cv.fillScreen(c565(cv, hex(0x000000)));
    if (fb == nullptr) return false;
    const int expr = v.expression;
    static const Blob kNeutral[] = {{0, 220, 255, 0.9f, 0.0f, 16}, {255, 45, 150, 0.7f, 2.1f, 18},
                                    {50, 90, 255, 1.1f, 4.2f, 14}, {60, 255, 180, 0.5f, 1.0f, 12}};
    static const Blob kHappy[] = {{255, 90, 170, 1.0f, 0.0f, 16}, {255, 160, 40, 0.8f, 2.1f, 18},
                                  {255, 230, 80, 1.2f, 4.2f, 14}, {200, 80, 255, 0.6f, 1.0f, 12}};
    static const Blob kSad[] = {{40, 80, 220, 0.4f, 0.0f, 12}, {60, 140, 200, 0.3f, 2.1f, 14},
                                {90, 70, 180, 0.5f, 4.2f, 10}, {30, 160, 170, 0.25f, 1.0f, 8}};
    static const Blob kAngry[] = {{255, 40, 30, 1.6f, 0.0f, 18}, {255, 120, 20, 1.3f, 2.1f, 20},
                                  {220, 20, 110, 1.8f, 4.2f, 16}, {255, 60, 60, 1.0f, 1.0f, 12}};
    static const Blob kDoubt[] = {{150, 70, 255, 0.8f, 0.0f, 18}, {40, 140, 255, 0.6f, 2.1f, 20},
                                  {0, 210, 230, 1.0f, 4.2f, 12}, {220, 60, 200, 0.4f, 1.0f, 14}};
    const Blob* blobs = expr == Happy ? kHappy : expr == Sad ? kSad : expr == Angry ? kAngry : expr == Doubt ? kDoubt : kNeutral;
    const float t = v.now_ms / 1000.0f;
    const float speak = std::clamp(v.mouth_open, 0.0f, 1.0f);
    const float listen = v.listening ? 0.5f + 0.5f * std::sin(t * 4.0f) : 0.0f;
    const float dim = expr == Sleepy ? 0.45f : expr == Sad ? 0.8f : 1.0f;
    const float pace = expr == Sleepy ? 0.35f : 1.0f;
    const float R = 50 + v.breath * 3 + speak * 18 + listen * 6 - (v.eye_open < 0.4f ? 3 : 0);
    const int cx = kW / 2 + int(v.gaze_x * 8), cy = 112 + int(v.gaze_y * 6);

    // Blob centres and radii (fixed point: px * 16).
    int bx[4], by[4], br2[4];
    for (int i = 0; i < 4; ++i) {
        const Blob& b = blobs[i];
        const float a = t * b.speed * pace * (1 + speak) + b.phase;
        bx[i] = int((cx + std::cos(a) * b.orbit * (1 + speak * 0.6f)) * 16);
        by[i] = int((cy + std::sin(a * 1.3f) * b.orbit * 0.8f) * 16);
        const float rb = R * (0.95f + 0.1f * std::sin(a * 0.7f + i));
        br2[i] = int(rb * rb);
    }
    const int avg_r = (blobs[0].r + blobs[1].r + blobs[2].r + blobs[3].r) / 4;
    const int avg_g = (blobs[0].g + blobs[1].g + blobs[2].g + blobs[3].g) / 4;
    const int avg_b = (blobs[0].b + blobs[1].b + blobs[2].b + blobs[3].b) / 4;
    const int glow = int(R * 1.5f);
    const int x0 = std::max(0, cx - glow), x1 = std::min(kW, cx + glow);
    const int y0 = std::max(0, cy - glow), y1 = std::min(kH - 30, cy + glow); // the bottom strip is the HUD's
    const int r2 = int(R * R), g2 = glow * glow;
    const int dimq = int(dim * 256);
    for (int y = y0; y < y1; ++y) {
        std::uint16_t* row = fb + y * kW;
        const int dy = y - cy;
        for (int x = x0; x < x1; ++x) {
            const int dx = x - cx, d2 = dx * dx + dy * dy;
            if (d2 >= g2) continue;
            int r = 0, g = 0, b = 0;
            if (d2 < r2) {
                // Inside: the blobs, added.
                for (int i = 0; i < 4; ++i) {
                    const int ex = x * 16 - bx[i], ey = y * 16 - by[i];
                    const int e2 = (ex * ex + ey * ey) >> 8; // px^2
                    if (e2 >= br2[i]) continue;
                    const int f = 256 - (e2 * 256) / br2[i]; // 0..256
                    const int w = (f * f * 150) >> 16; // softer, so overlaps keep their colour
                    r += blobs[i].r * w;
                    g += blobs[i].g * w;
                    b += blobs[i].b * w;
                }
                r >>= 8;
                g >>= 8;
                b >>= 8;
                // A base glow so the middle is lit too, fading to the rim.
                const int base = 64 - ((d2 * 64) / r2) / 2; // 64 at the centre -> 32 at the rim
                r += (avg_r * base) >> 7;
                g += (avg_g * base) >> 7;
                b += (avg_b * base) >> 7;
                // A glassy rim, brighter towards the edge, and a white core while speaking.
                const int edge = (d2 * 64) / r2; // 0..64
                const int rim = edge > 48 ? (edge - 48) * 4 : 0;
                const int core = int(speak * 70) * std::max(0, 64 - edge * 2) / 64;
                r += rim + core;
                g += rim + core;
                b += rim + core + 10;
            } else {
                // Outside: a soft halo in the blobs' average colour.
                const int f = ((g2 - d2) * 64) / (g2 - r2); // 64 at the rim -> 0
                const int k = (f * f) >> 7;                   // 0..32
                r = (avg_r * k) >> 5;
                g = (avg_g * k) >> 5;
                b = (avg_b * k) >> 5;
            }
            r = std::min(255, (r * dimq) >> 8);
            g = std::min(255, (g * dimq) >> 8);
            b = std::min(255, (b * dimq) >> 8);
            const std::uint16_t p = std::uint16_t(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
            row[x] = std::uint16_t((p >> 8) | (p << 8));
        }
    }
    return true;
}

} // namespace

bool paperclip_face(Canvas& cv, const FaceView& v) { return paperclip(cv, v); }
bool orb_face(Canvas& cv, const FaceView& v) { return orb(cv, v); }

} // namespace stackchan::ui::detail
