// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "colour_wheel.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "screens.hpp"
#include "ui_theme/theme.hpp"

namespace stackchan::app::colour_wheel {

namespace {

using screens::hit;
using screens::kContentY;
using screens::kH;
using screens::kW;

constexpr float kTau = 6.2831853f;

std::uint32_t hsv_rgb(float h, float s)
{
    h -= std::floor(h);
    const float h6 = h * 6.0f, f = h6 - std::floor(h6);
    const float p = 1 - s, q = 1 - s * f, t = 1 - s * (1 - f);
    float r = 1, g = 1, b = 1;
    switch (static_cast<int>(h6) % 6) {
    case 0: r = 1; g = t; b = p; break;
    case 1: r = q; g = 1; b = p; break;
    case 2: r = p; g = 1; b = t; break;
    case 3: r = p; g = q; b = 1; break;
    case 4: r = t; g = p; b = 1; break;
    default: r = 1; g = p; b = q; break;
    }
    return (static_cast<std::uint32_t>(r * 255) << 16) | (static_cast<std::uint32_t>(g * 255) << 8) |
           static_cast<std::uint32_t>(b * 255);
}

void rgb_hs(std::uint32_t c, float& h, float& s)
{
    const float r = ((c >> 16) & 0xFF) / 255.0f, g = ((c >> 8) & 0xFF) / 255.0f, b = (c & 0xFF) / 255.0f;
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    s = mx > 0 ? d / mx : 0;
    h = 0;
    if (d > 0) {
        if (mx == r) h = std::fmod((g - b) / d, 6.0f);
        else if (mx == g) h = (b - r) / d + 2.0f;
        else h = (r - g) / d + 4.0f;
        h /= 6.0f;
        if (h < 0) h += 1.0f;
    }
}

// Quick picks for whites, which a hue wheel can't really show.
struct Quick {
    const char* label;
    std::uint32_t rgb;
};
constexpr Quick kQuick[] = {{"Warm white", 0xFFB060}, {"Cool white", 0xD8E8FF}};

class WheelScreen final : public screens::Screen {
public:
    void start(std::string title, std::uint32_t initial, Callback cb)
    {
        title_ = std::move(title);
        rgb_ = initial != 0 ? initial : 0xFF8000;
        rgb_hs(rgb_, h_, s_);
        cb_ = std::move(cb);
        screens::push(*this);
        mark_dirty();
    }

    bool draw(avatar::RichCanvas& cv, std::uint32_t) override
    {
        if (!take_dirty()) return false;
        ui::skin().background(cv);
        screens::Header hdr;
        hdr.title = title_.c_str();
        hdr.icon = "leds";
        hdr.back = true;
        screens::draw_header(cv, hdr);

        // The wheel: angle = hue, distance from the centre = saturation.
        constexpr int kRings = 10, kSectors = 48;
        for (int j = 0; j < kRings; ++j) {
            const float r0 = kR * j / kRings, r1 = kR * (j + 1) / kRings;
            const float sat = (j + 0.5f) / kRings;
            for (int k = 0; k < kSectors; ++k) {
                const float a0 = kTau * k / kSectors, a1 = kTau * (k + 1) / kSectors;
                const std::uint32_t c = hsv_rgb((k + 0.5f) / kSectors, sat);
                const auto c565 = cv.color565((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
                const int x00 = kCx + static_cast<int>(std::lround(r0 * std::cos(a0)));
                const int y00 = kCy + static_cast<int>(std::lround(r0 * std::sin(a0)));
                const int x01 = kCx + static_cast<int>(std::lround(r0 * std::cos(a1)));
                const int y01 = kCy + static_cast<int>(std::lround(r0 * std::sin(a1)));
                const int x10 = kCx + static_cast<int>(std::lround(r1 * std::cos(a0)));
                const int y10 = kCy + static_cast<int>(std::lround(r1 * std::sin(a0)));
                const int x11 = kCx + static_cast<int>(std::lround(r1 * std::cos(a1)));
                const int y11 = kCy + static_cast<int>(std::lround(r1 * std::sin(a1)));
                cv.fillTriangle(x00, y00, x10, y10, x11, y11, c565);
                cv.fillTriangle(x00, y00, x11, y11, x01, y01, c565);
            }
        }
        // Marker where the pick is.
        const int mx = kCx + static_cast<int>(std::lround(kR * s_ * std::cos(h_ * kTau)));
        const int my = kCy + static_cast<int>(std::lround(kR * s_ * std::sin(h_ * kTau)));
        cv.fillCircle(mx, my, 9, cv.color565(20, 22, 28));
        cv.fillCircle(mx, my, 7, cv.color565(250, 250, 250));
        cv.fillCircle(mx, my, 5, c565(cv, rgb_));

        // Right column: the colour, whites, Done.
        cv.fillRoundRect(kColX, kContentY + 2, kColW, 54, 10, c565(cv, rgb_));
        for (int i = 0; i < 2; ++i) {
            const int y = kQuickY + i * (kQuickH + 6);
            cv.fillRoundRect(kColX, y, kColW, kQuickH, 8, c565(cv, kQuick[i].rgb));
            cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
            cv.setTextSize(1);
            cv.setTextDatum(lgfx::textdatum_t::middle_center);
            cv.setTextColor(cv.color565(30, 30, 35));
            cv.drawString(kQuick[i].label, kColX + kColW / 2, y + kQuickH / 2);
        }
        screens::draw_button(cv, kColX, kDoneY, kColW, kH - 4 - kDoneY, "Done", screens::tc(cv, ui::Ink::Accent, cv.color565(50, 130, 200)),
                             &fonts::FreeSansBold9pt7b);
        return true;
    }

    bool wants_drag(int x, int y) const override { return in_wheel(x, y, kR + 10); }
    void on_press(int x, int y) override { pick_at(x, y, false); }
    void on_drag(int x, int y) override { pick_at(x, y, false); }
    void on_release(int x, int y) override { pick_at(x, y, true); }

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (screens::hit_back(x, y) || hit(x, y, kColX - 4, kDoneY - 4, kColW + 8, kH - kDoneY + 4)) {
            screens::remove(*this);
            return;
        }
        for (int i = 0; i < 2; ++i) {
            if (hit(x, y, kColX - 4, kQuickY + i * (kQuickH + 6) - 3, kColW + 8, kQuickH + 6)) {
                rgb_ = kQuick[i].rgb;
                rgb_hs(rgb_, h_, s_);
                if (cb_) cb_(rgb_, true);
                mark_dirty();
                return;
            }
        }
    }

private:
    static constexpr int kR = 92, kCx = 6 + kR, kCy = kContentY + 4 + kR;
    static constexpr int kColX = kCx + kR + 10, kColW = kW - 6 - kColX;
    static constexpr int kQuickY = kContentY + 64, kQuickH = 38, kDoneY = kQuickY + 2 * (kQuickH + 6) + 4;

    static std::uint16_t c565(avatar::RichCanvas& cv, std::uint32_t c)
    {
        return cv.color565((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
    }
    static bool in_wheel(int x, int y, int r)
    {
        const int dx = x - kCx, dy = y - kCy;
        return dx * dx + dy * dy <= r * r;
    }

    void pick_at(int x, int y, bool final)
    {
        const float dx = static_cast<float>(x - kCx), dy = static_cast<float>(y - kCy);
        s_ = std::min(1.0f, std::sqrt(dx * dx + dy * dy) / kR);
        h_ = std::atan2(dy, dx) / kTau;
        if (h_ < 0) h_ += 1.0f;
        rgb_ = hsv_rgb(h_, s_);
        if (cb_) cb_(rgb_, final);
        mark_dirty();
    }

    std::string title_;
    std::uint32_t rgb_ = 0xFF8000;
    float h_ = 0, s_ = 1;
    Callback cb_;
};

WheelScreen g_screen;

} // namespace

void open(std::string title, std::uint32_t initial, Callback on_pick)
{
    g_screen.start(std::move(title), initial, std::move(on_pick));
}

} // namespace stackchan::app::colour_wheel
