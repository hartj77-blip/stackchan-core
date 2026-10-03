// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "head.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>

#include <config_service/config_store.hpp>
#include <esp_log.h>

#include "board/board.hpp"
#include "life.hpp"

namespace stackchan::app::head {

namespace {

constexpr const char* kTag = "head";
// SCS0009 needs about a second after the rail comes up before it answers.
constexpr std::uint32_t kPowerSettleMs = 1500;
// After torque is dropped, before the rail goes off.
constexpr std::uint32_t kTorqueOffMs = 120;
// Which way is "up" and "right" (as the viewer facing the robot sees it) on
// this head. Checked by eye on the M5 base (2026-09-27): + yaw turns toward
// the viewer's LEFT, i.e. the robot's own right. Flip here if a base differs.
constexpr float kPitchUpSign = 1.0f;
constexpr float kYawRightSign = -1.0f;

SharedState* g_state = nullptr;
board::Board* g_board = nullptr;
std::atomic<Mode> g_mode{Mode::Random};
std::atomic<bool> g_save_mode{false};
std::atomic<bool> g_save_limits{false};

std::mutex g_limits_mutex;
ServoLimits g_limits;

std::atomic<bool> g_save_homes{false};
std::mutex g_homes_mutex;
std::optional<Pose> g_rest, g_wake; // g_homes_mutex
std::atomic<bool> g_was_asleep{false}; // written by tick() (demo_loop)

std::optional<Pose>& slot(Home h)
{
    return h == Home::Rest ? g_rest : g_wake;
}

// "r:yaw,pitch;w:yaw,pitch", either part optional.
void parse_homes(const std::string& s)
{
    for (std::size_t at = 0; at < s.size();) {
        const std::size_t end = std::min(s.find(';', at), s.size());
        const std::string part = s.substr(at, end - at);
        float y = 0, p = 0;
        if (part.size() > 2 && part[1] == ':' && std::sscanf(part.c_str() + 2, "%f,%f", &y, &p) == 2) {
            if (part[0] == 'r') g_rest = Pose{y, p};
            else if (part[0] == 'w') g_wake = Pose{y, p};
        }
        at = end + 1;
    }
}

std::string format_homes()
{
    std::lock_guard lock{g_homes_mutex};
    std::string out;
    char buf[40];
    for (const auto& [tag, pose] : {std::pair<char, const std::optional<Pose>&>{'r', g_rest}, {'w', g_wake}}) {
        if (!pose) continue;
        std::snprintf(buf, sizeof(buf), "%s%c:%.1f,%.1f", out.empty() ? "" : ";", tag, pose->yaw, pose->pitch);
        out += buf;
    }
    return out;
}

enum class Rail { Off, Settling, On, Stopping };
Rail g_rail = Rail::Off; // demo_loop only
std::uint32_t g_rail_since = 0;

void save_now()
{
    auto cfg = config::store::load();
    if (g_save_mode.exchange(false)) {
        const Mode m = g_mode.load();
        cfg.head_mode = static_cast<std::uint8_t>(m);
        cfg.servo_enabled = m != Mode::Off; // keep older settings pages in step
    }
    if (g_save_limits.exchange(false)) cfg.servo_limits_json = format_servo_limits(limits());
    if (g_save_homes.exchange(false)) cfg.head_homes = format_homes();
    if (auto r = config::store::save(cfg); !r) ESP_LOGE(kTag, "save failed");
}

} // namespace

void init(SharedState& state, board::Board& board, const ServoLimits& limits, Mode mode, const std::string& homes)
{
    g_state = &state;
    g_board = &board;
    {
        std::lock_guard lock{g_limits_mutex};
        g_limits = sanitize(limits);
    }
    g_mode = mode;
    parse_homes(homes);
    if (g_rest) { // start at rest (the servo task isn't running yet)
        state.target_yaw_deg.store(clamp_deg(g_rest->yaw, g_limits.yaw_min_deg, g_limits.yaw_max_deg));
        state.target_pitch_deg.store(clamp_deg(g_rest->pitch, g_limits.pitch_min_deg, g_limits.pitch_max_deg));
    }
    // The servo task holds still until tick() has powered and settled the rail.
    state.servo_powered.store(false);
    state.servo_enabled.store(mode != Mode::Off);
}

void tick(std::uint32_t now_ms)
{
    if (g_state == nullptr) return;
    if (g_save_mode.load() || g_save_limits.load() || g_save_homes.load()) save_now();

    // Falling asleep settles it at rest; waking up looks from the wake point.
    if (const bool asleep = life::snapshot().asleep; asleep != g_was_asleep) {
        g_was_asleep = asleep;
        (void)go_home(asleep ? Home::Rest : Home::Wake);
    }

    // Never switch the rail while the speaker is in use: the inrush of the
    // servos powering up sags the shared rail (brownout / audio glitches).
    const bool audio_busy = g_state->servo_masked.load() || g_state->audio_hold.load() > 0;
    const bool want = g_mode.load() != Mode::Off;
    switch (g_rail) {
    case Rail::Off:
        if (want && !audio_busy) {
            if (auto r = g_board->set_servo_power(true); !r) ESP_LOGE(kTag, "rail on failed");
            g_rail = Rail::Settling;
            g_rail_since = now_ms;
            ESP_LOGI(kTag, "servo rail on");
        }
        break;
    case Rail::Settling:
        if (!want) {
            g_rail = Rail::Stopping;
            g_rail_since = now_ms;
        } else if (now_ms - g_rail_since >= kPowerSettleMs) {
            g_state->servo_enabled.store(true);
            g_state->servo_powered.store(true);
            g_rail = Rail::On;
        }
        break;
    case Rail::On:
        if (!want && !audio_busy) {
            g_state->servo_enabled.store(false); // servo task drops torque
            g_rail = Rail::Stopping;
            g_rail_since = now_ms;
        }
        break;
    case Rail::Stopping:
        if (now_ms - g_rail_since >= kTorqueOffMs) {
            g_state->servo_powered.store(false);
            if (auto r = g_board->set_servo_power(false); !r) ESP_LOGE(kTag, "rail off failed");
            g_rail = Rail::Off;
            ESP_LOGI(kTag, "servo rail off");
        }
        break;
    }
}

Mode mode()
{
    return g_mode.load();
}

void set_mode(Mode m)
{
    if (g_mode.exchange(m) == m) return;
    ESP_LOGI(kTag, "mode: %s", mode_name(m));
    g_save_mode = true;
}

const char* mode_name(Mode m)
{
    switch (m) {
    case Mode::Off: return "Off";
    case Mode::Random: return "Random";
    case Mode::Locked: return "Locked";
    }
    return "?";
}

bool ready()
{
    return g_state != nullptr && g_state->servo_powered.load();
}

bool paused_for_audio()
{
    return g_state != nullptr && g_state->servo_masked.load();
}

bool allowed(Source src)
{
    switch (g_mode.load()) {
    case Mode::Off: return false;
    case Mode::Random: return src != Source::Random || !g_was_asleep; // no glances in its sleep
    case Mode::Locked: return src == Source::User || src == Source::Choreo;
    }
    return false;
}

bool set_pose(float yaw_deg, float pitch_deg, Source src)
{
    if (g_state == nullptr || !allowed(src)) return false;
    if (src == Source::User && g_mode.load() == Mode::Random) set_mode(Mode::Locked);
    const ServoLimits l = limits();
    g_state->target_yaw_deg.store(clamp_deg(yaw_deg, l.yaw_min_deg, l.yaw_max_deg));
    g_state->target_pitch_deg.store(clamp_deg(pitch_deg, l.pitch_min_deg, l.pitch_max_deg));
    return true;
}

float yaw()
{
    return g_state != nullptr ? g_state->target_yaw_deg.load() : 0.0f;
}

float pitch()
{
    return g_state != nullptr ? g_state->target_pitch_deg.load() : 0.0f;
}

ServoLimits limits()
{
    std::lock_guard lock{g_limits_mutex};
    return g_limits;
}

void set_limits(const ServoLimits& l)
{
    {
        std::lock_guard lock{g_limits_mutex};
        g_limits = sanitize(l);
    }
    g_save_limits = true;
}

std::optional<Pose> home(Home h)
{
    std::lock_guard lock{g_homes_mutex};
    return slot(h);
}

void set_home(Home h, std::optional<Pose> p)
{
    {
        std::lock_guard lock{g_homes_mutex};
        slot(h) = p;
    }
    ESP_LOGI(kTag, "%s point %s", h == Home::Rest ? "rest" : "wake", p ? "saved" : "cleared");
    g_save_homes = true;
}

bool go_home(Home h)
{
    const std::optional<Pose> p = home(h);
    return p && set_pose(p->yaw, p->pitch, Source::Choreo);
}

void view_to_pose(float x, float y, float& yaw_deg, float& pitch_deg)
{
    const ServoLimits l = limits();
    auto lerp = [](float a, float b, float t) { return a + (b - a) * std::clamp(t, 0.0f, 1.0f); };
    // x: 0 = viewer's left .. 1 = viewer's right; y: 0 = up .. 1 = down.
    yaw_deg = kYawRightSign > 0 ? lerp(l.yaw_min_deg, l.yaw_max_deg, x) : lerp(l.yaw_max_deg, l.yaw_min_deg, x);
    pitch_deg = kPitchUpSign > 0 ? lerp(l.pitch_max_deg, l.pitch_min_deg, y) : lerp(l.pitch_min_deg, l.pitch_max_deg, y);
}

void pose_to_view(float yaw_deg, float pitch_deg, float& x, float& y)
{
    const ServoLimits l = limits();
    auto frac = [](float v, float a, float b) { return b == a ? 0.5f : std::clamp((v - a) / (b - a), 0.0f, 1.0f); };
    x = kYawRightSign > 0 ? frac(yaw_deg, l.yaw_min_deg, l.yaw_max_deg) : frac(yaw_deg, l.yaw_max_deg, l.yaw_min_deg);
    y = kPitchUpSign > 0 ? frac(pitch_deg, l.pitch_max_deg, l.pitch_min_deg) : frac(pitch_deg, l.pitch_min_deg, l.pitch_max_deg);
}

bool look(Preset p, Source src)
{
    // ~80 % of the way to each edge; centre is the calibrated zero.
    float yaw = 0, pitch = 0, x = 0.5f, y = 0.5f;
    switch (p) {
    case Preset::Center: return set_pose(0, limits().pitch_min_deg, src); // level, ahead (M5's home)
    case Preset::Up: y = 0.3f; break;   // well up, not at the ceiling
    case Preset::Down: y = 1.0f; break; // the lowest pose is level
    case Preset::Left: x = 0.1f; break;
    case Preset::Right: x = 0.9f; break;
    }
    view_to_pose(x, y, yaw, pitch);
    // Left / right keep the current height; up / down face forward.
    if (p == Preset::Left || p == Preset::Right) pitch = head::pitch();
    else yaw = 0;
    return set_pose(yaw, pitch, src);
}

} // namespace stackchan::app::head
