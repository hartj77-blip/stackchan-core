// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <esp_random.h>

#include "board/led_strip.hpp"
#include "led_modes.hpp"
#include "shared_state.hpp"

// Drawing on the LED bars: colour helpers and the output Frame the LED task
// hands to every effect. Effects work in float RGB 0..1 and go through one
// output stage: brightness then a perceptual curve, so fades look even to the
// eye (a linear fade on an LED spends most of its time looking "fully on").
namespace stackchan::app::led_fx {

struct Rgb {
    float r = 0, g = 0, b = 0;
};

inline Rgb rgb_of(std::uint32_t c) noexcept
{
    return {((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f};
}

inline Rgb mix(const Rgb& a, const Rgb& b, float t) noexcept
{
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

inline Rgb scaled(const Rgb& c, float k) noexcept { return {c.r * k, c.g * k, c.b * k}; }

// The opposite hue at the same lightness (magenta <-> green, yellow <-> blue).
inline Rgb complement(const Rgb& c) noexcept
{
    const float s = std::max({c.r, c.g, c.b}) + std::min({c.r, c.g, c.b});
    return {s - c.r, s - c.g, s - c.b};
}

inline Rgb hsv(float h, float s = 1.0f, float v = 1.0f) noexcept
{
    h -= std::floor(h);
    const float h6 = h * 6.0f, f = h6 - std::floor(h6);
    const float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (static_cast<int>(h6) % 6) {
    case 0: return {v, t, p};
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    default: return {v, p, q};
    }
}

// Smooth 0..1..0 easing.
inline float ease(float x) noexcept { return 0.5f - 0.5f * std::cos(x * 3.14159265f); }

class Frame {
public:
    Frame(board::LedStrip& strip, std::uint8_t bright) : strip_{strip}, bright_{bright / 255.0f} {}
    std::size_t size() const { return strip_.size(); }
    // Never round a glowing LED down to off (the sleeping ember, at a low
    // brightness setting): anything meant to be lit shows at least 1.
    void keep_lit(bool on) { keep_lit_ = on; }
    void set(std::size_t i, const Rgb& c)
    {
        auto out = [this](float v) {
            v = std::clamp(v, 0.0f, 1.0f);
            const auto o = static_cast<std::uint8_t>(std::lround(std::pow(v, 2.2f) * bright_ * 255.0f));
            return keep_lit_ && o == 0 && v > 0.03f ? std::uint8_t{1} : o;
        };
        strip_.set(i, out(c.r), out(c.g), out(c.b));
    }
    void fill(const Rgb& c)
    {
        for (std::size_t i = 0; i < size(); ++i) set(i, c);
    }

private:
    board::LedStrip& strip_;
    float bright_;
    bool keep_lit_ = false;
};

// A theme's colour at position x (0..1, wrapping), blending between stops.
inline Rgb palette_at(const SharedState& state, float x) noexcept
{
    const std::uint8_t p = state.led_palette.load(std::memory_order_relaxed);
    if (p == led::kCustom || p >= led::kPaletteCount) return rgb_of(state.led_color.load(std::memory_order_relaxed));
    const auto& def = led::kPalettes[p];
    x -= std::floor(x);
    const float fx = x * def.count;
    const int i = static_cast<int>(fx) % def.count;
    return mix(rgb_of(def.colors[i]), rgb_of(def.colors[(i + 1) % def.count]), ease(fx - std::floor(fx)));
}

inline int palette_count(const SharedState& state) noexcept
{
    const std::uint8_t p = state.led_palette.load(std::memory_order_relaxed);
    return (p == led::kCustom || p >= led::kPaletteCount) ? 1 : led::kPalettes[p].count;
}

// Circular distance between LED i and a (fractional) position on the ring.
inline float ring_dist(float pos, int i, float n) noexcept
{
    float d = std::fabs(pos - static_cast<float>(i));
    return d > n * 0.5f ? n - d : d;
}

inline float rnd() noexcept { return static_cast<float>(esp_random() & 0xFFFF) / 65535.0f; }

// One breath, 0..1: in, a brief hold, out, rest (same shape as Alive's).
inline float breath(float ph) noexcept
{
    ph -= std::floor(ph);
    if (ph < 0.40f) return ease(ph / 0.40f);
    if (ph < 0.48f) return 1.0f;
    if (ph < 0.92f) return 1.0f - ease((ph - 0.48f) / 0.44f);
    return 0.0f;
}

// Critical: a slow, heavy double beat (period 2.4 s), smooth bumps, no flash.
inline float double_beat(float t) noexcept
{
    const float x = std::fmod(t, 2.4f) / 2.4f;
    auto bump = [](float x, float at, float w) {
        const float d = (x - at) / w;
        return d > -1.0f && d < 1.0f ? 0.5f + 0.5f * std::cos(d * 3.14159265f) : 0.0f;
    };
    return std::max(bump(x, 0.10f, 0.09f), 0.8f * bump(x, 0.30f, 0.09f));
}

} // namespace stackchan::app::led_fx

namespace stackchan::app::led {

// A firmware tier's own LED effect (Server Bot's ring language). It takes the
// first tile in the LEDs app (instead of Alive) and the voice tool's effect
// list, and while enabled() it draws instead of the saved effect. The tier
// saves its on/off itself, never in the shared led_mode.
struct TierEffect {
    const char* name = nullptr; // "Server": tile label and (lowercase) the voice name
    bool (*enabled)() = nullptr;
    void (*set_enabled)(bool on) = nullptr;
    // On the LED task, ~30 fps.
    void (*render)(led_fx::Frame& f, const SharedState& state, float t, std::uint32_t now_ms) = nullptr;
    // The LEDs app's header action ("Legend"), if any.
    void (*legend)() = nullptr;
};

void set_tier_effect(const TierEffect& e); // at boot, before the LED task starts
const TierEffect* tier_effect();           // nullptr if none

} // namespace stackchan::app::led
