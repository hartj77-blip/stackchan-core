// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "senses.hpp"
#include "tier.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

#include <M5Unified.h>
#include <esp_log.h>

#include "avatar/expression.hpp"
#include "life.hpp"

namespace stackchan::app::senses {

namespace {

constexpr const char* kTag = "senses";

// ---- LTR-553ALS-01 ------------------------------------------------------------------
constexpr std::uint8_t kLtrAddr = 0x23;
constexpr std::uint32_t kI2cFreq = 400000;
constexpr std::uint8_t kAlsContr = 0x80, kPsContr = 0x81, kPsNPulses = 0x83, kPsMeasRate = 0x84,
                       kAlsMeasRate = 0x85, kPartId = 0x86, kAlsData = 0x88, kPsData = 0x8D;
constexpr std::uint32_t kLightPeriodMs = 500;
constexpr int kNearDelta = 120, kFarDelta = 60; // counts above the learnt baseline
constexpr int kDarkLux = 3, kLitLux = 25;

// ---- motion ---------------------------------------------------------------------------
constexpr std::uint32_t kImuPeriodMs = 10;        // ~100 Hz: knocks are short
constexpr float kShakeActivity = 0.55f;           // g, smoothed high-pass
constexpr float kHandledActivity = 0.05f;
constexpr std::uint32_t kHandledHoldMs = 450;     // sustained, not a bump
constexpr float kKnockSpike = 0.22f;              // g, one sample of high-pass
constexpr float kKnockQuiet = 0.04f;              // activity must be this still around a knock
constexpr std::uint32_t kKnockMinGapMs = 110, kKnockMaxGapMs = 700;
constexpr float kSideDeg = 55.0f, kUprightDeg = 25.0f;
constexpr std::uint32_t kFaceMs = 3000;
constexpr std::uint32_t kManualHoldMs = 10 * 60 * 1000;

SharedState* g_state = nullptr;
std::atomic<bool> g_auto_bl{false}, g_motion{true}, g_knock{true};
std::atomic<std::uint32_t> g_manual_ms{0};
std::atomic<int> g_auto_level{-1};
std::atomic<int> g_sim{0}; // pending simulated event (Sim), 0 = none

enum Sim : int { SimNone, SimPickup, SimShake, SimSide, SimUpright, SimKnock2, SimNear, SimLightsOn };

std::mutex g_mutex; // guards g_pub
Reading g_pub;

// demo_loop-only state.
struct Inner {
    Reading r;
    bool ltr = false;
    int warmup = 0;
    std::uint32_t next_light_ms = 0, next_imu_ms = 0, last_imu_ms = 0;
    float lux_lp = -1;
    float prox_base = -1;
    std::uint32_t dark_since = 0;
    bool was_dark = false;

    float g_lp[3] = {0, 0, 1}; // gravity (low-pass)
    bool have_g = false;
    float up[3] = {0, 0, 0};    // learnt upright gravity direction
    bool have_up = false;
    std::uint32_t still_since = 0, side_since = 0;
    std::uint32_t handled_since = 0, handled_cool_until = 0, shake_cool_until = 0;
    std::uint32_t last_knock_ms = 0, knock_refractory_until = 0;

    // Face override: set a reaction face, put the old one back unless someone
    // else changed it meanwhile.
    int face_set = -1, face_prev = 0;
    std::uint32_t face_until = 0; // 0 = held (on its side)

    int applied_level = -1;
    std::uint32_t next_bl_ms = 0;
} g;

float approach(float v, float target, float dt, float tau)
{
    return target + (v - target) * std::exp(-dt / tau);
}

bool ltr_write(std::uint8_t reg, std::uint8_t v)
{
    return m5::In_I2C.writeRegister8(kLtrAddr, reg, v, kI2cFreq);
}

bool ltr_begin()
{
    std::uint8_t id = 0;
    if (!m5::In_I2C.readRegister(kLtrAddr, kPartId, &id, 1, kI2cFreq) || (id >> 4) != 0x9) {
        ESP_LOGW(kTag, "LTR-553 not found (part id 0x%02x)", id);
        return false;
    }
    // ALS: gain 1x (1..64k lux), 100 ms integration, every 500 ms.
    // PS: 4 LED pulses, every 100 ms (the chip's own default LED drive).
    const bool ok = ltr_write(kAlsMeasRate, 0x03) && ltr_write(kPsNPulses, 0x04) && ltr_write(kPsMeasRate, 0x02) &&
                    ltr_write(kAlsContr, 0x01) && ltr_write(kPsContr, 0x03);
    ESP_LOGI(kTag, "LTR-553 %s (part id 0x%02x)", ok ? "ready" : "config failed", id);
    return ok;
}

// Datasheet lux formula (gain 1x, 100 ms).
int ltr_lux(int ch0, int ch1)
{
    if (ch0 + ch1 == 0) return 0;
    const float ratio = static_cast<float>(ch1) / static_cast<float>(ch0 + ch1);
    float lux;
    if (ratio < 0.45f) lux = 1.7743f * ch0 + 1.1059f * ch1;
    else if (ratio < 0.64f) lux = 4.2785f * ch0 - 1.9548f * ch1;
    else if (ratio < 0.85f) lux = 0.5926f * ch0 + 0.1185f * ch1;
    else lux = 0;
    return std::max(0, static_cast<int>(lux + 0.5f));
}

void face(avatar::Expression e, std::uint32_t now, bool hold)
{
    const int want = static_cast<int>(e);
    if (g.face_set < 0) g.face_prev = g_state->expression.load();
    g.face_set = want;
    g.face_until = hold ? 0 : now + kFaceMs;
    g_state->expression.store(want);
}

void face_release()
{
    if (g.face_set < 0) return;
    if (g_state->expression.load() == g.face_set) g_state->expression.store(g.face_prev);
    g.face_set = -1;
}

// ---- reactions ----------------------------------------------------------------------

void on_near()
{
    g_state->screen_wake.store(true); // someone is here: light a sleeping screen
    ESP_LOGI(kTag, "someone near");
    life::note(life::Event::Presence);
}

void on_lights_on()
{
    g_state->screen_wake.store(true); // someone is here: light a sleeping screen
    ESP_LOGI(kTag, "the room lights came on");
    life::note(life::Event::Presence);
}

void on_pickup(std::uint32_t now)
{
    g_state->screen_wake.store(true); // someone is here: light a sleeping screen
    ESP_LOGI(kTag, "picked up");
    life::note(life::Event::Handled);
    if (g_motion) face(avatar::Expression::Happy, now, false);
}

void on_shake(std::uint32_t now)
{
    g_state->screen_wake.store(true); // someone is here: light a sleeping screen
    ESP_LOGI(kTag, "shaken");
    life::note(life::Event::Shaken);
    if (g_motion) face(avatar::Expression::Doubt, now, false);
}

void on_side(std::uint32_t now)
{
    g_state->screen_wake.store(true); // someone is here: light a sleeping screen
    ESP_LOGI(kTag, "lying on its side");
    g.r.posture = Posture::OnSide;
    life::note(life::Event::Handled);
    if (g_motion) face(avatar::Expression::Sad, now, true);
}

void on_upright()
{
    ESP_LOGI(kTag, "upright again");
    g.r.posture = Posture::Upright;
    if (g.face_until == 0) face_release();
}

void on_double_knock()
{
    g_state->screen_wake.store(true); // someone is here: light a sleeping screen
    ESP_LOGI(kTag, "double knock");
    if (const auto& t = tier::get(); t.knock != nullptr && t.knock()) return; // e.g. snooze a ringing alarm
    life::note(life::Event::Touch);
}

// ---- sensors --------------------------------------------------------------------------

void tick_light(std::uint32_t now)
{
    if (!g.ltr || now < g.next_light_ms) return;
    g.next_light_ms = now + kLightPeriodMs;

    std::uint8_t als[4] = {};
    std::uint8_t ps[2] = {};
    if (!m5::In_I2C.readRegister(kLtrAddr, kAlsData, als, 4, kI2cFreq) ||
        !m5::In_I2C.readRegister(kLtrAddr, kPsData, ps, 2, kI2cFreq)) {
        return;
    }
    // The first conversions after the sensor is enabled are junk (a daylight
    // reading in a dark room), and smoothing would drag that out: skip them.
    if (g.warmup < 3) {
        ++g.warmup;
        return;
    }
    const int ch1 = als[0] | (als[1] << 8), ch0 = als[2] | (als[3] << 8);
    const int lux = ltr_lux(ch0, ch1);
    const int prox = ps[0] | ((ps[1] & 0x07) << 8);

    g.lux_lp = g.lux_lp < 0 ? static_cast<float>(lux) : approach(g.lux_lp, static_cast<float>(lux), 0.5f, 2.0f);
    g.r.lux = static_cast<int>(g.lux_lp + 0.5f);
    g.r.prox = prox;

    // Dark room / lights on.
    const bool dark = g.r.lux <= kDarkLux;
    if (dark && g.dark_since == 0) g.dark_since = now;
    if (!dark && g.r.lux >= kLitLux) {
        if (g.was_dark && g.dark_since != 0 && now - g.dark_since > 60 * 1000) on_lights_on();
        g.dark_since = 0;
    }
    g.was_dark = g.dark_since != 0;
    g.r.dark_ms = g.dark_since ? now - g.dark_since : 0;

    // Proximity against a learnt empty level: follow it down fast, up slowly,
    // and not at all while something is near.
    if (g.prox_base < 0) g.prox_base = static_cast<float>(prox);
    if (!g.r.near) {
        g.prox_base = prox < g.prox_base ? approach(g.prox_base, static_cast<float>(prox), 0.5f, 2.0f)
                                         : approach(g.prox_base, static_cast<float>(prox), 0.5f, 120.0f);
    }
    g.r.prox_base = static_cast<int>(g.prox_base);
    if (!g.r.near && prox > g.prox_base + kNearDelta) {
        g.r.near = true;
        on_near();
    } else if (g.r.near && prox < g.prox_base + kFarDelta) {
        g.r.near = false;
    }
}

float norm(const float v[3])
{
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

void tick_imu(std::uint32_t now)
{
    if (!g.r.imu_ok || now < g.next_imu_ms) return;
    g.next_imu_ms = now + kImuPeriodMs;
    M5.Imu.update();
    float a[3];
    if (!M5.Imu.getAccel(&a[0], &a[1], &a[2])) return;
    const float dt = g.last_imu_ms ? std::clamp((now - g.last_imu_ms) / 1000.0f, 0.001f, 0.2f) : 0.01f;
    g.last_imu_ms = now;
    g.r.ax = a[0];
    g.r.ay = a[1];
    g.r.az = a[2];

    if (!g.have_g) {
        std::memcpy(g.g_lp, a, sizeof(a));
        g.have_g = true;
    }
    for (int i = 0; i < 3; ++i) g.g_lp[i] = approach(g.g_lp[i], a[i], dt, 0.4f);
    const float hp[3] = {a[0] - g.g_lp[0], a[1] - g.g_lp[1], a[2] - g.g_lp[2]};
    const float spike = norm(hp);
    const float prev_activity = g.r.activity;
    g.r.activity = approach(g.r.activity, spike, dt, 0.25f);

    // Its own head moving shakes the body: learn nothing and react to nothing.
    const bool self_motion = g_state->servo_powered.load(std::memory_order_relaxed);

    // Stillness, upright learning and tilt.
    const float gn = norm(g.g_lp);
    const bool still = g.r.activity < 0.02f && std::fabs(gn - 1.0f) < 0.1f;
    if (!still) g.still_since = 0;
    else if (g.still_since == 0) g.still_since = now;
    const bool settled = g.still_since != 0 && now - g.still_since > 2000;

    if (gn > 0.5f) {
        const float gd[3] = {g.g_lp[0] / gn, g.g_lp[1] / gn, g.g_lp[2] / gn};
        if (!g.have_up && settled) {
            // Boots standing up: the first settled gravity is "upright".
            std::memcpy(g.up, gd, sizeof(gd));
            g.have_up = true;
            g.r.posture = Posture::Upright;
            ESP_LOGI(kTag, "upright learnt (%.2f %.2f %.2f)", gd[0], gd[1], gd[2]);
        }
        if (g.have_up) {
            const float dot = std::clamp(gd[0] * g.up[0] + gd[1] * g.up[1] + gd[2] * g.up[2], -1.0f, 1.0f);
            g.r.tilt_deg = std::acos(dot) * 57.2958f;
            // Small drift while standing still (a slightly different shelf):
            // follow it slowly so "upright" stays true.
            if (settled && g.r.tilt_deg < 12.0f) {
                for (int i = 0; i < 3; ++i) g.up[i] = approach(g.up[i], gd[i], dt, 30.0f);
                const float un = norm(g.up);
                for (float& u : g.up) u /= un;
            }
        }
    }

    if (self_motion) {
        g.handled_since = 0;
        return;
    }

    // Posture.
    if (g.have_up) {
        if (g.r.posture != Posture::OnSide && g.r.tilt_deg > kSideDeg && settled) {
            if (g.side_since == 0) g.side_since = now;
            if (now - g.side_since > 1500) on_side(now);
        } else {
            g.side_since = 0;
        }
        if (g.r.posture == Posture::OnSide && g.r.tilt_deg < kUprightDeg && settled) on_upright();
    }

    // Shaken: big sustained motion.
    if (g.r.activity > kShakeActivity && now >= g.shake_cool_until) {
        g.shake_cool_until = now + 5000;
        g.handled_cool_until = now + 20000; // a shake isn't also a pick-up
        on_shake(now);
    }

    // Picked up / carried: moderate motion that lasts (a bump on the table
    // is over in a few samples).
    if (g.r.activity > kHandledActivity) {
        if (g.handled_since == 0) g.handled_since = now;
        if (now - g.handled_since > kHandledHoldMs && now >= g.handled_cool_until) {
            g.handled_cool_until = now + 30000;
            on_pickup(now);
        }
    } else {
        g.handled_since = 0;
    }

    // Knocks: a sharp spike out of stillness. Two within the window = a
    // double knock.
    if (spike > kKnockSpike && prev_activity < kKnockQuiet && now >= g.knock_refractory_until) {
        g.knock_refractory_until = now + 80;
        const std::uint32_t gap = now - g.last_knock_ms;
        if (g.last_knock_ms != 0 && gap >= kKnockMinGapMs && gap <= kKnockMaxGapMs) {
            g.last_knock_ms = 0;
            on_double_knock();
        } else {
            g.last_knock_ms = now;
        }
    }
    if (g.last_knock_ms != 0 && now - g.last_knock_ms > kKnockMaxGapMs) g.last_knock_ms = 0;
}

// ---- auto brightness ------------------------------------------------------------------

// Backlight scale from room light: ~0.35x in the dark, 1x in an ordinary lit
// room (~150 lux), up to 1.4x in daylight.
float light_scale(int lux)
{
    const float t = std::log10(1.0f + static_cast<float>(std::max(lux, 0))) / std::log10(151.0f);
    return std::clamp(0.35f + 0.65f * t, 0.35f, 1.4f);
}

int compute_auto_level()
{
    if (!g_auto_bl || !g.ltr || g.r.lux < 0) return -1;
    const int day = g_state->day_backlight.load();
    return std::clamp(static_cast<int>(day * light_scale(g.r.lux) + 0.5f), 8, 255);
}

void tick_backlight(std::uint32_t now)
{
    if (now < g.next_bl_ms) return;
    g.next_bl_ms = now + 1000;
    const int want = compute_auto_level();
    g_auto_level = want;
    if (want < 0) {
        g.applied_level = -1;
        return;
    }
    // A hand-set level wins for a while, and the tier may own the backlight
    // (a night clock, a ringing alarm).
    const std::uint32_t manual = g_manual_ms.load();
    const bool held = manual != 0 && now - manual < kManualHoldMs;
    const auto& t = tier::get();
    if (held || (t.owns_backlight != nullptr && t.owns_backlight())) {
        g.applied_level = -1;
        return;
    }
    if (g.applied_level < 0) g.applied_level = want;
    // Ease: at most ~6 steps a second, ignore jitter.
    const int diff = want - g.applied_level;
    if (std::abs(diff) < 3) return;
    g.applied_level += std::clamp(diff, -6, 6);
    g_state->display_brightness_req.store(g.applied_level);
}

} // namespace

void init(SharedState& state)
{
    g_state = &state;
    g.ltr = ltr_begin();
    g.r.light_ok = g.ltr;
    g.r.imu_ok = M5.Imu.isEnabled();
    ESP_LOGI(kTag, "IMU %s", g.r.imu_ok ? "ready" : "missing");
}

void tick(std::uint32_t now)
{
    if (g_state == nullptr) return;

    switch (g_sim.exchange(SimNone)) {
    case SimPickup: on_pickup(now); break;
    case SimShake: on_shake(now); break;
    case SimSide: on_side(now); break;
    case SimUpright: on_upright(); break;
    case SimKnock2: on_double_knock(); break;
    case SimNear: on_near(); break;
    case SimLightsOn: on_lights_on(); break;
    default: break;
    }

    tick_light(now);
    tick_imu(now);
    tick_backlight(now);

    if (g.face_set >= 0 && g.face_until != 0 && now >= g.face_until) face_release();

    g.r.auto_level = g_auto_level.load();
    std::lock_guard lock{g_mutex};
    g_pub = g.r;
}

Reading reading()
{
    std::lock_guard lock{g_mutex};
    return g_pub;
}

int day_level()
{
    const int a = g_auto_level.load();
    const std::uint32_t manual = g_manual_ms.load();
    const bool held = manual != 0 && esp_log_timestamp() - manual < kManualHoldMs;
    return a >= 0 && !held ? a : g_state->day_backlight.load();
}

void manual_backlight()
{
    g_manual_ms = std::max<std::uint32_t>(1, esp_log_timestamp());
}

void set_auto_brightness(bool on)
{
    g_auto_bl = on;
    if (!on && g_state != nullptr) g_state->display_brightness_req.store(g_state->day_backlight.load());
}
void set_motion_reactions(bool on) { g_motion = on; }
void set_knock_snooze(bool on) { g_knock = on; }
bool auto_brightness() { return g_auto_bl; }
bool motion_reactions() { return g_motion; }
bool knock_snooze() { return g_knock; }

bool simulate(const char* event)
{
    struct {
        const char* name;
        Sim sim;
    } constexpr kSims[] = {{"pickup", SimPickup}, {"shake", SimShake},   {"side", SimSide},        {"upright", SimUpright},
                           {"knock2", SimKnock2}, {"near", SimNear},     {"lights_on", SimLightsOn}};
    for (const auto& s : kSims) {
        if (std::strcmp(event, s.name) == 0) {
            g_sim = s.sim;
            return true;
        }
    }
    return false;
}

} // namespace stackchan::app::senses
