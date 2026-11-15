// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "led_task.hpp"
#include "tier.hpp"
#include "task_util.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "avatar/expression.hpp"
#include "led_modes.hpp"
#include "life.hpp"
#include "led_fx.hpp"

namespace stackchan::app {

namespace {

constexpr const char* kTag = "led";
constexpr TickType_t kPeriodTicks = pdMS_TO_TICKS(33);  // ~30 fps for smooth motion

using namespace led_fx;


// ── Effects ────────────────────────────────────────────────────────────────

// Breathe like a sleeper: a slow ease in, a short pause full, a longer ease
// out and a rest near dark. Each breath takes the theme's next colour.
void fx_breathe(Frame& f, const SharedState& state, float t)
{
    constexpr float kCycle = 5.0f;
    const float ph = std::fmod(t, kCycle) / kCycle;
    float v;
    if (ph < 0.38f) v = ease(ph / 0.38f);                    // in
    else if (ph < 0.46f) v = 1.0f;                            // hold
    else if (ph < 0.90f) v = 1.0f - ease((ph - 0.46f) / 0.44f); // out
    else v = 0.0f;                                           // rest
    const int breath = static_cast<int>(t / kCycle);
    const Rgb c = palette_at(state, static_cast<float>(breath % palette_count(state)) / palette_count(state));
    f.fill(scaled(c, 0.06f + 0.94f * v));
}

// Comets with smooth sub-LED motion and a long soft tail; one per theme
// colour, evenly spaced. ~1.2 s a lap.
void fx_chase(Frame& f, const SharedState& state, float t)
{
    const int n = static_cast<int>(f.size());
    const float fn = static_cast<float>(n);
    const int k = palette_count(state);
    const float head = std::fmod(t / 1.2f, 1.0f) * fn;
    for (int i = 0; i < n; ++i) {
        Rgb acc;
        for (int c = 0; c < k; ++c) {
            const float pos = std::fmod(head + fn * c / k, fn);
            float behind = std::fmod(pos - static_cast<float>(i) + fn, fn); // 0 = at the head
            // A soft head (both sides) plus a tail behind it.
            float v = behind < 1.0f ? 1.0f - behind * 0.3f : std::exp(-(behind - 1.0f) * 0.55f);
            if (fn - behind < 1.0f) v = std::max(v, 1.0f - (fn - behind)); // leading edge, anti-aliased
            const Rgb col = palette_at(state, static_cast<float>(c) / k);
            acc.r += col.r * v;
            acc.g += col.g * v;
            acc.b += col.b * v;
        }
        f.set(static_cast<std::size_t>(i), acc);
    }
}

// The theme flowing round the ring, with a slow swell.
void fx_wave(Frame& f, const SharedState& state, float t)
{
    const float n = static_cast<float>(f.size());
    for (std::size_t i = 0; i < f.size(); ++i) {
        const float x = static_cast<float>(i) / n;
        const float swell = 0.55f + 0.45f * std::sin((x * 2.0f - t * 0.6f) * 3.14159265f);
        f.set(i, scaled(palette_at(state, x - t / 7.0f), swell));
    }
}

// Twinkles: each LED flashes now and then (quick rise, slow fade) in a random
// theme colour.
void fx_sparkle(Frame& f, const SharedState& state, float t)
{
    static float level[64] = {};
    static float hue[64] = {};
    static float last_t = 0.0f;
    const float dt = std::clamp(t - last_t, 0.0f, 0.1f);
    last_t = t;
    const std::size_t n = std::min<std::size_t>(f.size(), 64);
    for (std::size_t i = 0; i < n; ++i) {
        level[i] *= std::exp(-dt * 3.0f);
        if (esp_random() % 1000 < static_cast<std::uint32_t>(dt * 1400.0f)) {
            level[i] = 1.0f;
            hue[i] = static_cast<float>(esp_random() % 1000) / 1000.0f;
        }
        const Rgb c = palette_at(state, hue[i]);
        f.set(i, scaled(c, 0.04f + 0.96f * level[i]));
    }
}

// Police: each half double-flashes, red then blue.
void fx_police(Frame& f, float t)
{
    const float ph = std::fmod(t, 0.8f);
    const bool red_side = ph < 0.4f;
    const float p = std::fmod(ph, 0.4f);
    const bool on = p < 0.07f || (p > 0.13f && p < 0.20f);
    const std::size_t n = f.size(), half = n / 2;
    const Rgb red{1.0f, 0.0f, 0.03f}, blue{0.0f, 0.12f, 1.0f};
    for (std::size_t i = 0; i < n; ++i) {
        const bool mine = (i < half) == red_side;
        f.set(i, on && mine ? (red_side ? red : blue) : Rgb{});
    }
}

void fx_rainbow(Frame& f, float t)
{
    const float n = static_cast<float>(f.size());
    for (std::size_t i = 0; i < f.size(); ++i) f.set(i, hsv(t / 8.0f + static_cast<float>(i) / n));
}

// Heartbeat (the ringing alarm uses it; not offered as an effect).
void fx_heartbeat(Frame& f, const SharedState& state, float t)
{
    const float ph = std::fmod(t, 1.2f) / 1.2f;
    float v = 0;
    if (ph < 0.10f) v = ph / 0.10f;
    else if (ph < 0.20f) v = 1.0f - (ph - 0.10f) / 0.10f;
    else if (ph < 0.28f) v = 0.7f * (ph - 0.20f) / 0.08f;
    else if (ph < 0.38f) v = 0.7f * (1.0f - (ph - 0.28f) / 0.10f);
    f.fill(scaled(rgb_of(state.led_color.load(std::memory_order_relaxed)), v));
}

// Mood: the face's expression picks the colour; calm motion.
void fx_mood(Frame& f, const SharedState& state, float t)
{
    const auto expr = static_cast<avatar::Expression>(state.expression.load(std::memory_order_relaxed));
    const float n = static_cast<float>(f.size());
    Rgb c;
    switch (expr) {
    case avatar::Expression::Happy: c = rgb_of(0xFFC400); break;
    case avatar::Expression::Sad: c = rgb_of(0x2050FF); break;
    case avatar::Expression::Angry: c = rgb_of(0xFF1000); break;
    case avatar::Expression::Doubt: c = rgb_of(0xA020FF); break;
    case avatar::Expression::Sleepy: c = rgb_of(0x404070); break;
    default: fx_rainbow(f, t * 0.6f); return;
    }
    for (std::size_t i = 0; i < f.size(); ++i) {
        const float v = 0.35f + 0.65f * ease(0.5f + 0.5f * std::sin((static_cast<float>(i) / n - t * 0.15f) * 6.2831853f));
        f.set(i, scaled(c, v));
    }
}

// ── Alive: the ring as a body glow ─────────────────────────────────────────
//
// It breathes. How fast follows attention (slow asleep, quicker when someone's
// about or it's talking), how deep follows energy (the time of day). The
// colour is a warm glow that pales and cools when it's lonely or unwell. Now
// and then a moment shows through: a blush spreading round when petted, a
// brightening when spoken to after a quiet spell, a slow sigh when lonely.
// Everything eases — nothing here should ever flash.
void fx_alive(Frame& f, const SharedState& state, float t)
{
    static float phase = 0.0f, last_t = 0.0f, glow = 0.3f, talk = 0.0f, waking = 0.0f;
    static bool was_asleep = false;
    const float dt = std::clamp(t - last_t, 0.0f, 0.1f);
    last_t = t;
    const life::Snapshot s = life::snapshot();
    const float live = s.liveliness;

    // Breathing rate: ~4 / min asleep, 7 calm, up to ~15 excited.
    const float bpm = s.asleep ? 4.0f : 7.0f + 8.0f * s.arousal * std::min(live, 1.2f);
    phase += dt * bpm / 60.0f;
    const float ph = phase - std::floor(phase);
    float br;
    if (ph < 0.40f) br = ease(ph / 0.40f);                    // in
    else if (ph < 0.48f) br = 1.0f;                            // brief hold
    else if (ph < 0.92f) br = 1.0f - ease((ph - 0.48f) / 0.44f); // out
    else br = 0.0f;                                           // rest

    // How bright: a floor and a swell, both from energy and health; asleep is
    // barely there. Eased so waking up / dozing off is gradual.
    const float awake = s.asleep ? 0.0f : 1.0f;
    // Awake it never goes dark between breaths (that reads as blinking off);
    // asleep it's embers.
    const float floor_v = awake * (0.28f + 0.10f * s.energy) + (1 - awake) * 0.06f;
    const float swell = (awake * (0.22f + 0.25f * s.energy) + (1 - awake) * 0.10f) * (0.6f + 0.4f * s.health) *
                        std::min(live, 1.3f);
    float target = floor_v + swell * br;

    // While the assistant talks: a gentle lift with its voice, nothing more.
    talk += ((s.talking ? state.mouth_open.load(std::memory_order_relaxed) : 0.0f) - talk) * 0.25f;
    target += 0.12f * talk * live;
    // Moments.
    target += 0.30f * s.perk * live;
    target *= 1.0f - 0.45f * s.sigh * live;
    // The tier says something's playing: it's watching / listening along, quieter.
    if (const auto& th = tier::get(); th.quiet_glow != nullptr && th.quiet_glow()) target *= 0.6f;
    // Waking is gradual: for a few seconds after, the glow follows slowly.
    if (was_asleep && !s.asleep) waking = 2.5f;
    was_asleep = s.asleep;
    waking = std::max(0.0f, waking - dt);
    glow += (target - glow) * std::min(1.0f, dt * (waking > 0.0f ? 0.6f : 6.0f));
    f.keep_lit(true);

    // Colour: content = warm amber; lonely / unwell = paler, cooler.
    const float cool = std::clamp((1.0f - s.mood) * 0.6f + (1.0f - s.social) * 0.3f + (1.0f - s.health) * 0.8f - 0.25f,
                                  0.0f, 1.0f);
    Rgb base = mix(rgb_of(0xFFA040), rgb_of(0x9FB8E0), cool);
    if (s.asleep) base = mix(base, rgb_of(0xFF7020), 0.5f); // embers

    const float n = static_cast<float>(f.size());
    for (std::size_t i = 0; i < f.size(); ++i) {
        const float x = static_cast<float>(i) / n;
        // A faint, slow unevenness so it reads as a living glow, not a lamp.
        const float warmth = 1.0f + 0.10f * std::sin((x - t * 0.02f) * 6.2831853f);
        Rgb c = scaled(base, glow * warmth);
        // Blush: pink warmth spreading out from the bottom as it fades in.
        if (s.blush > 0.01f) {
            const float from_bottom = std::min(x, 1.0f - x) * 2.0f; // 0 bottom .. 1 top
            const float reach = 1.0f - s.blush;                      // spreads upward as it fades
            const float amt = s.blush * std::clamp(1.0f - std::fabs(from_bottom - reach) * 2.0f, 0.0f, 1.0f) * live;
            c = mix(c, scaled(rgb_of(0xFF6070), std::max(glow, 0.65f)), std::min(1.0f, amt));
        }
        f.set(i, c);
    }
}


void render_effect(Frame& f, const SharedState& state, float t)
{
    switch (state.led_mode.load(std::memory_order_relaxed)) {
    case led::kSolid: {
        const float n = static_cast<float>(f.size());
        for (std::size_t i = 0; i < f.size(); ++i) f.set(i, palette_at(state, static_cast<float>(i) / n));
        break;
    }
    case led::kBreathe: fx_breathe(f, state, t); break;
    case led::kRainbow: fx_rainbow(f, t); break;
    case led::kMood: fx_mood(f, state, t); break;
    case led::kChase: fx_chase(f, state, t); break;
    case led::kSparkle: fx_sparkle(f, state, t); break;
    case led::kHeartbeat: fx_heartbeat(f, state, t); break;
    case led::kWave: fx_wave(f, state, t); break;
    case led::kPolice: fx_police(f, t); break;
    case led::kAlive: fx_alive(f, state, t); break;
    case led::kOff:
    default: f.fill(Rgb{}); break;
    }
}

// Records every colour written, for GET /api/<tier>/leds (the ring faces the
// wall, so that's how an effect gets checked remotely).
class SnapshotStrip final : public board::LedStrip {
public:
    SnapshotStrip(board::LedStrip& inner, SharedState& state) : inner_{inner}, state_{state} {}
    tl::expected<void, board::Error> begin() override { return inner_.begin(); }
    void clear() noexcept override { fill(0, 0, 0); }
    void fill(std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept override
    {
        for (std::size_t i = 0; i < size(); ++i) set(i, r, g, b);
    }
    void set(std::size_t i, std::uint8_t r, std::uint8_t g, std::uint8_t b) noexcept override
    {
        inner_.set(i, r, g, b);
        if (i < state_.led_snapshot.size()) {
            state_.led_snapshot[i].store((static_cast<std::uint32_t>(r) << 16) | (static_cast<std::uint32_t>(g) << 8) | b,
                                         std::memory_order_relaxed);
        }
    }
    tl::expected<void, board::Error> show() override { return inner_.show(); }
    std::size_t size() const noexcept override { return inner_.size(); }

private:
    board::LedStrip& inner_;
    SharedState& state_;
};

// ── Task entry ───────────────────────────────────────────────────────────────

void led_task_entry(void* arg)
{
    auto& args  = *static_cast<LedTaskArgs*>(arg);
    auto& state = *args.state;
    SnapshotStrip snap{*args.strip, state};
    auto& strip = snap;
    const std::size_t n = strip.size();
    if (n == 0) {
        ESP_LOGW(kTag, "strip size = 0, exiting");
        vTaskDeleteWithCaps(nullptr);
        return;
    }
    ESP_LOGI(kTag, "started: %u LEDs", static_cast<unsigned>(n));

    auto now_ms = [] { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); };

    std::vector<std::uint32_t> shown(state.led_snapshot.size(), 0xFFFFFFFF); // what the strip was last sent
    std::uint32_t last_shown_ms = 0;
    TickType_t last_wake = xTaskGetTickCount();
    for (;;) {
        const float t    = now_ms() / 1000.0f;
        const std::uint32_t until = state.led_override_until_ms.load(std::memory_order_relaxed);
        const std::uint32_t now = now_ms();
        if (now < until) {
            // Temporary colour (the room lights, the volume meter); fades out
            // over the last second.
            const std::uint32_t c = state.led_override_color.load(std::memory_order_relaxed);
            const std::uint32_t left = until - now;
            std::uint32_t bright = state.led_override_brightness.load(std::memory_order_relaxed);
            if (left < 1000) bright = bright * left / 1000;
            const auto sc = [bright](std::uint32_t v) { return static_cast<std::uint8_t>(v * bright / 255); };
            strip.fill(sc((c >> 16) & 0xFF), sc((c >> 8) & 0xFF), sc(c & 0xFF));
            // Level meter: only the first `lit` LEDs, the rest a faint track.
            if (const int meter = state.led_override_meter.load(std::memory_order_relaxed); meter >= 0) {
                const std::size_t lit = (static_cast<std::size_t>(meter) * n + 254) / 255;
                const auto track = static_cast<std::uint8_t>(bright / 12);
                for (std::size_t i = lit; i < n; ++i) strip.set(i, track, track, track);
            }
        } else {
            Frame f{strip, state.led_brightness.load(std::memory_order_relaxed)};
            const led::TierEffect* te = led::tier_effect();
            if (te != nullptr && te->enabled != nullptr && te->render != nullptr && te->enabled()) te->render(f, state, t, now);
            else render_effect(f, state, t);
        }

        // The strip is written over I2C (the PY32), which costs a tenth of a
        // core at 30 fps: only send a frame that differs from the last one
        // sent (lights off, a solid colour: nothing to send), and one every
        // two seconds anyway in case a write was lost.
        bool changed = now - last_shown_ms > 2000;
        for (std::size_t i = 0; i < n && i < shown.size(); ++i) {
            const std::uint32_t px = state.led_snapshot[i].load(std::memory_order_relaxed);
            if (px != shown[i]) {
                shown[i] = px;
                changed = true;
            }
        }
        if (changed && !state.i2c_quiet.load(std::memory_order_relaxed)) {
            (void)strip.show();
            last_shown_ms = now;
        }
        vTaskDelayUntil(&last_wake, kPeriodTicks);
    }
}

} // namespace

namespace led {

namespace {
TierEffect g_tier_effect;
} // namespace

void set_tier_effect(const TierEffect& e)
{
    g_tier_effect = e;
}

const TierEffect* tier_effect()
{
    return g_tier_effect.name != nullptr ? &g_tier_effect : nullptr;
}

} // namespace led

void start_led_task(LedTaskArgs& args)
{
    // Core 0: core 1 is the screen's (the render task fills it during a video
    // or the camera), and the strip's I2C writes cost a tenth of a core.
    (void)spawn_task(led_task_entry, "led", 4096, &args, 2, 0);
}

} // namespace stackchan::app
