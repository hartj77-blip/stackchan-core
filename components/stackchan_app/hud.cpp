// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "hud.hpp"

#include "tier.hpp"
#include "ui_theme/theme.hpp"


#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

namespace stackchan::app::hud {

namespace {

// Where the skin drew the stats strip (render task writes, demo_loop reads);
// width 0 = not shown.
std::atomic<int> g_strip_x{0}, g_strip_y{0}, g_strip_w{0};
// The other HUD targets (start, gear, admin chip): written by the render task, read by
// demo_loop; a torn read only costs one mis-routed tap.
ui::Rect g_start, g_admin, g_quick;

// The hint stays up this long (after boot, after the first wake of a day).
constexpr std::uint32_t kHintMs = 12000;

struct StatusStyle {
    const char* label; // nullptr = no chip for this state
    std::uint8_t r, g, b;
    bool pulse; // blink the dot (asks for attention without being loud)
};

StatusStyle style_for(ConvStatus s)
{
    switch (s) {
    case ConvStatus::Disabled:     return {nullptr, 0, 0, 0, false};
    case ConvStatus::WaitingWifi:  return {"NO WI-FI", 235, 200, 90, true};
    case ConvStatus::Connecting:   return {"CONNECTING", 235, 200, 90, true};
    case ConvStatus::Listening:    return {"LISTENING", 80, 220, 120, false};
    case ConvStatus::Thinking:     return {"THINKING", 235, 200, 90, true};
    // While a reply is playing, the moving mouth already says "speaking";
    // the actionable information is how to barge in.
    case ConvStatus::Speaking:     return {"TAP TO STOP", 90, 170, 255, false};
    case ConvStatus::Reconnecting: return {"RECONNECTING", 235, 200, 90, true};
    case ConvStatus::Error:        return {"ERROR", 235, 100, 100, false};
    // Listen gate closed: connected, but it hears nothing until a pat.
    case ConvStatus::Standby:      return {"PAT TO TALK", 120, 128, 145, false};
    }
    return {nullptr, 0, 0, 0, false};
}

} // namespace

bool strip_hit(int x, int y)
{
    const int w = g_strip_w.load(std::memory_order_relaxed);
    const int x0 = g_strip_x.load(std::memory_order_relaxed), y0 = g_strip_y.load(std::memory_order_relaxed);
    // A little extra all round: fingers land low and the strip is thin.
    return w > 0 && x >= x0 - 10 && x < x0 + w + 10 && y >= y0 - 14;
}

bool start_hit(int x, int y)
{
    const ui::Rect r = g_start;
    return r.w > 0 && r.hit(x, y, 4);
}

bool quick_hit(int x, int y)
{
    const ui::Rect r = g_quick;
    return r.w > 0 && r.hit(x, y);
}

bool admin_hit(int x, int y)
{
    const ui::Rect r = g_admin;
    // Generous: the chips are thinner than a finger (aim for 44 px).
    const auto& t = tier::get();
    return r.w > 0 && t.chip_active != nullptr && t.chip_active() && r.hit(x, y, 12);
}

void end_admin()
{
    if (const auto& t = tier::get(); t.chip_tap != nullptr) t.chip_tap();
}

void draw(avatar::RichCanvas& canvas, SharedState& state, std::uint32_t now_ms)
{
    // Everything the HUD shows, gathered here; the theme's skin draws it.
    ui::HudView v;
    v.now_ms = now_ms;
    const StatusStyle st = style_for(state.conversation_status.load(std::memory_order_relaxed));
    v.status = st.label;
    v.status_rgb = {st.r, st.g, st.b};
    v.status_pulse = st.pulse;
    v.listening = state.conversation_status.load(std::memory_order_relaxed) == ConvStatus::Listening;

    const time_t now_t = time(nullptr);
    struct tm tm_buf;
    if (now_t >= 1600000000 && localtime_r(&now_t, &tm_buf) != nullptr) { // SNTP has synced
        if (state.clock_24h.load(std::memory_order_relaxed)) std::snprintf(v.clock, sizeof(v.clock), "%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min);
        else std::snprintf(v.clock, sizeof(v.clock), "%d:%02d", tm_buf.tm_hour % 12 == 0 ? 12 : tm_buf.tm_hour % 12, tm_buf.tm_min);
    }
    if (state.battery_gauge_enabled.load(std::memory_order_relaxed)) v.battery = state.battery_pct.load(std::memory_order_relaxed);

    // The hint: for the first seconds after the first HUD frame, and again
    // when the screen first wakes on a new day.
    static std::uint32_t first_ms = 0;
    static bool was_asleep = false;
    static int hint_day = -1;
    if (first_ms == 0) first_ms = now_ms == 0 ? 1 : now_ms;
    const bool asleep = state.screen_asleep.load(std::memory_order_relaxed);
    if (was_asleep && !asleep && now_t >= 1600000000 && tm_buf.tm_yday != hint_day) {
        hint_day = tm_buf.tm_yday;
        first_ms = now_ms;
    }
    was_asleep = asleep;
    v.boot_hint = now_ms - first_ms <= kHintMs;
    v.balloon = state.balloon_visible();

    // The tier's parts: the stats strip, the admin chip.
    if (const auto& t = tier::get(); t.hud != nullptr) t.hud(v);

    ui::HudHits hits;
    ui::skin().hud(canvas, v, hits);
    g_strip_x.store(hits.strip.x, std::memory_order_relaxed);
    g_strip_y.store(hits.strip.y, std::memory_order_relaxed);
    g_strip_w.store(hits.strip.w, std::memory_order_relaxed);
    g_start = hits.start;
    g_admin = hits.admin;
    g_quick = hits.quick;
}

} // namespace stackchan::app::hud
