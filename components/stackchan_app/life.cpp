// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "life.hpp"
#include "tier.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <ctime>
#include <mutex>

#include <esp_log.h>
#include <esp_random.h>

#include "avatar/expression.hpp"
#include "senses.hpp"

namespace stackchan::app::life {

namespace {

constexpr const char* kTag = "life";

SharedState* g_state = nullptr;
std::atomic<int> g_pets{0}, g_touches{0}, g_voices{0}, g_presence{0}, g_handled{0}, g_shaken{0};
std::atomic<int> g_test_hour{-1};
std::atomic<bool> g_force_sleep{false};
std::atomic<std::uint8_t> g_liveliness{1};

std::mutex g_mutex; // guards g_snap (read by the LED task)
Snapshot g_snap;

// demo_loop-only working state.
struct Inner {
    Snapshot s;
    std::uint32_t last_ms = 0;
    std::uint32_t last_contact_ms = 0;   // anyone about
    std::uint32_t last_voice_ms = 0;
    std::uint32_t next_sigh_ms = 0;
} g;

// Move v toward target with time constant tau (seconds).
float approach(float v, float target, float dt, float tau)
{
    return target + (v - target) * std::exp(-dt / tau);
}

float rand01()
{
    return static_cast<float>(esp_random() % 10000) / 10000.0f;
}

// Local hour as a fraction (e.g. 21.5), or -1 if the clock isn't set.
float hour_now()
{
    if (const int h = g_test_hour.load(); h >= 0) return static_cast<float>(h);
    if (std::time(nullptr) < 1600000000) return -1.0f; // before SNTP
    const std::time_t t = std::time(nullptr);
    std::tm lt{};
    localtime_r(&t, &lt);
    return lt.tm_hour + lt.tm_min / 60.0f;
}

// Awake-ness through the day: low in the small hours, up by mid-morning,
// easing off through the evening.
float circadian(float h)
{
    if (h < 0) return 0.7f;
    constexpr struct {
        float h, e;
    } kCurve[] = {{0, 0.25f}, {3, 0.12f}, {6, 0.25f}, {8, 0.7f}, {11, 0.9f}, {15, 0.8f},
                  {18, 0.75f}, {21, 0.5f}, {23, 0.3f}, {24, 0.25f}};
    for (std::size_t i = 1; i < sizeof(kCurve) / sizeof(kCurve[0]); ++i) {
        if (h <= kCurve[i].h) {
            const float t = (h - kCurve[i - 1].h) / (kCurve[i].h - kCurve[i - 1].h);
            return kCurve[i - 1].e + (kCurve[i].e - kCurve[i - 1].e) * t;
        }
    }
    return 0.25f;
}

bool night(float h)
{
    return h >= 0 && (h >= 22.0f || h < 7.0f);
}

} // namespace

void note(Event e)
{
    switch (e) {
    case Event::Pet: g_pets.fetch_add(1); break;
    case Event::Touch: g_touches.fetch_add(1); break;
    case Event::Voice: g_voices.fetch_add(1); break;
    case Event::Presence: g_presence.fetch_add(1); break;
    case Event::Handled: g_handled.fetch_add(1); break;
    case Event::Shaken: g_shaken.fetch_add(1); break;
    }
    // Any contact lights a sleeping screen (Settings > Display > Screen sleep).
    if (g_state != nullptr) g_state->screen_wake.store(true, std::memory_order_relaxed);
}

Snapshot snapshot()
{
    std::lock_guard lock{g_mutex};
    return g_snap;
}

void init(SharedState& state)
{
    g_state = &state;
}

void set_liveliness(std::uint8_t level)
{
    g_liveliness = std::min<std::uint8_t>(level, 2);
}

void test_sleep()
{
    g_force_sleep = true;
}

void sleep_now()
{
    g_force_sleep = true;
}

void set_test_hour(int hour)
{
    g_test_hour = hour < 0 || hour > 23 ? -1 : hour;
}

void tick(std::uint32_t now)
{
    if (g_state == nullptr) return;
    if (g.last_ms == 0) {
        g.last_ms = now;
        g.last_contact_ms = now;
        g.next_sigh_ms = now + 20 * 60 * 1000;
    }
    const float dt = std::clamp((now - g.last_ms) / 1000.0f, 0.0f, 1.0f);
    if (dt < 0.05f) return; // ~20 Hz is plenty for feelings
    g.last_ms = now;
    Snapshot& s = g.s;

    // ---- what happened ------------------------------------------------------
    const int pets = g_pets.exchange(0), touches = g_touches.exchange(0), voices = g_voices.exchange(0);
    const int presence = g_presence.exchange(0), handled = g_handled.exchange(0), shaken = g_shaken.exchange(0);
    const auto conv = g_state->conversation_status.load(std::memory_order_relaxed);
    s.talking = conv == ConvStatus::Thinking || conv == ConvStatus::Speaking;
    const bool contact = pets + touches + voices + presence + handled + shaken > 0 || s.talking;
    const std::uint32_t quiet_ms = now - g.last_contact_ms;
    if (contact) {
        // A voice after a long quiet spell (or on waking) makes it perk up.
        if (voices > 0 && (g.last_voice_ms == 0 || now - g.last_voice_ms > 10 * 60 * 1000 || s.asleep)) s.perk = 1.0f;
        // Someone arriving after a quiet spell is a small moment too.
        if (presence > 0 && (quiet_ms > 10 * 60 * 1000 || s.asleep)) s.perk = 1.0f;
        if (voices > 0) g.last_voice_ms = now;
        g.last_contact_ms = now;
        if (s.asleep) {
            ESP_LOGI(kTag, "waking up");
            s.asleep = false;
        }
    }
    if (pets > 0) {
        s.blush = 1.0f;
        s.mood = std::min(1.0f, s.mood + 0.2f);
        s.arousal = std::min(1.0f, s.arousal + 0.35f);
        s.social = std::min(1.0f, s.social + 0.4f);
    }
    if (touches > 0) {
        s.arousal = std::min(1.0f, s.arousal + 0.15f);
        s.social = std::min(1.0f, s.social + 0.15f);
    }
    if (presence > 0) {
        s.arousal = std::min(1.0f, s.arousal + 0.1f);
        s.social = std::min(1.0f, s.social + 0.1f);
    }
    if (handled > 0) {
        s.perk = 1.0f;
        s.arousal = std::min(1.0f, s.arousal + 0.3f);
        s.social = std::min(1.0f, s.social + 0.2f);
    }
    if (shaken > 0) {
        s.arousal = std::min(1.0f, s.arousal + 0.5f);
        s.mood = std::max(0.0f, s.mood - 0.12f);
    }
    if (voices > 0) {
        s.arousal = std::min(1.0f, s.arousal + 0.08f * voices);
        s.social = std::min(1.0f, s.social + 0.02f * voices);
    }

    // ---- slow drifts -----------------------------------------------------------
    const float h = hour_now();
    const int battery = g_state->battery_pct.load(std::memory_order_relaxed);

    // Health: what's wrong with it, if anything.
    float well = 1.0f;
    if (conv == ConvStatus::Error) well = 0.55f;
    else if (conv == ConvStatus::WaitingWifi || conv == ConvStatus::Reconnecting) well = 0.65f;
    if (battery >= 0 && battery < 10) well = std::min(well, 0.5f);
    s.health = approach(s.health, well, dt, 20.0f);

    // Energy follows the day (and the battery), a little higher with company.
    float e_target = circadian(h) * (battery >= 0 && battery < 20 ? 0.6f : 1.0f) + 0.15f * s.arousal;
    s.energy = approach(s.energy, std::clamp(e_target, 0.05f, 1.0f), dt, 10 * 60.0f);

    // Attention settles; talking holds it up.
    const float a_floor = s.talking ? 0.6f : s.asleep ? 0.0f : 0.2f;
    s.arousal = s.arousal < a_floor ? approach(s.arousal, a_floor, dt, 2.0f) : approach(s.arousal, a_floor, dt, 180.0f);

    // Company fades over hours alone (not while it sleeps: that isn't lonely).
    if (!s.asleep && !contact) s.social = approach(s.social, 0.0f, dt, 3 * 3600.0f);

    // Mood drifts back to content, glummer when lonely or unwell; the face's
    // expression (the assistant sets it) nudges it.
    float m_target = 0.65f - (s.social < 0.2f ? 0.2f : 0.0f) - (1.0f - s.health) * 0.3f;
    const int expr = g_state->expression.load(std::memory_order_relaxed);
    if (expr == static_cast<int>(avatar::Expression::Happy)) m_target += 0.15f;
    if (expr == static_cast<int>(avatar::Expression::Sad)) m_target -= 0.2f;
    s.mood = approach(s.mood, std::clamp(m_target, 0.0f, 1.0f), dt, 20 * 60.0f);

    // ---- sleep ---------------------------------------------------------------------
    if (g_force_sleep.exchange(false)) s.asleep = true;
    const auto& tier_hooks = tier::get();
    const bool busy = s.talking || (tier_hooks.busy != nullptr && tier_hooks.busy());
    // Lights out at night: it settles after 3 quiet minutes instead of 10.
    const bool lights_out = night(h) && senses::reading().dark_ms > 3 * 60 * 1000;
    const std::uint32_t settle_ms = lights_out ? 3 * 60 * 1000 : 10 * 60 * 1000;
    if (!s.asleep && !busy && quiet_ms > settle_ms && (night(h) || s.energy < 0.18f)) {
        ESP_LOGI(kTag, "falling asleep");
        s.asleep = true;
    }

    // ---- moments --------------------------------------------------------------------
    s.blush = approach(s.blush, 0.0f, dt, 1.6f);
    s.perk = approach(s.perk, 0.0f, dt, 0.8f);
    s.sigh = approach(s.sigh, 0.0f, dt, 2.5f);
    // Lonely: now and then, a slow sigh.
    if (!s.asleep && s.social < 0.2f && now >= g.next_sigh_ms) {
        s.sigh = 1.0f;
        g.next_sigh_ms = now + static_cast<std::uint32_t>((15 + 25 * rand01()) * 60 * 1000);
    }

    s.liveliness = 0.5f + 0.5f * static_cast<float>(g_liveliness.load());
    std::lock_guard lock{g_mutex};
    g_snap = s;
}

} // namespace stackchan::app::life
