// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0
//
// Boots the robot for every firmware tier (was main/app_main.cpp): see tier.hpp.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <M5Unified.h>
#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>

#include <nvs_flash.h>
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>

#include "senses.hpp"
#include "actions.hpp"
#include "head.hpp"
#include "led_modes.hpp"
#include "life.hpp"
#include "hud.hpp"
#include "ui_theme/theme.hpp"
#include "quick_panel.hpp"
#include "settings_screen.hpp"
#include "head_screen.hpp"
#include "log_ring.hpp"
#include "remote.hpp"
#include "tier.hpp"
#include "tools.hpp"
#include "worker.hpp"
#include <cJSON.h>

#include "bluetooth.hpp"
#include "led_screen.hpp"
#include "task_util.hpp"
#include "screens.hpp"
#include "app_launcher.hpp"
#include "avatar/expression.hpp"
#include "avatar_vm/storage.hpp"
#include "battery.hpp"
#include "board/board.hpp"
#include "board/si12t_touch.hpp"
#include "config_service/config_service.hpp"
#include "config_service/config_store.hpp"
#include <flash_assets/flash_assets.hpp>
#include <wifi_config_service/mcp_events.hpp>
#include <wifi_config_service/wifi_config_service.hpp>
#include "conversation_task.hpp"
#include "led_task.hpp"
#include "render_task.hpp"
#include "servo_limits.hpp"
#include "servo_task.hpp"
#include "shared_state.hpp"
#include "speech.hpp"
#include "utf8.hpp"
#include "wifi_sta.hpp"

#include <jtts/jtts.hpp>

namespace {

constexpr const char* kTag = "stackchan";

// Debug-only switch: when true, the NeoPixel strip stays uninitialised AND the
// led_task is never spawned. Kept around because the lgfx i2c mutex has a
// long-running race (xTaskPriorityDisinherit assert at led_task_entry →
// refresh_leds → readRegister8 → i2c_wait → unlock → xQueueGenericSend) — see
// docs/known_issues.md §1. Flip to true to disable the task while
// investigating; refresh_leds() has since been switched to a single-write
// path (no RMW) to halve I2C activity, which should reduce the race rate.
constexpr bool kLedTaskDisabledForDebug = false;

// The firmware tier's hooks (set once by run()).
stackchan::app::tier::Hooks g_tier;
// When the screen was last touched (stackchan::app::last_touch_ms()).
std::atomic<std::uint32_t> g_last_touch_ms{0};
// The conversation's internal-RAM speaker ring, reserved first thing at boot.
std::array<std::int16_t*, stackchan::app::kConversationSegmentBuffers> g_speaker_buffers{};

// Heap-allocate so the task argument outlives app_main's scope (the tasks run forever).
stackchan::app::SharedState* g_state = nullptr;
stackchan::app::RenderTaskArgs* g_render_args = nullptr;
stackchan::app::ServoTaskArgs* g_servo_args = nullptr;
stackchan::app::ConversationTaskArgs* g_conversation_args = nullptr;
stackchan::app::LedTaskArgs* g_led_args = nullptr;
stackchan::board::Si12tTouch* g_touch = nullptr;

// Live face-config sink: invoked from the BLE host task on each FaceConfig
// WRITE. Just stashes the raw JSON in SharedState (cheap, host-task-safe); the
// render task parses + applies it. config_service guarantees g_state is set
// before BLE comes online (see boot order in app_main).
void on_face_config(std::string_view json)
{
    if (g_state != nullptr) {
        g_state->set_face_config(json);
    }
}

// Range-mode sink + live-positions getter shared by BLE and Wi-Fi services.
// Sink mutates SharedState; the servo task picks up the flag on its next
// iteration and disables/enables torque accordingly.
void on_servo_range_mode(bool on)
{
    if (g_state != nullptr) {
        g_state->servo_range_mode.store(on, std::memory_order_relaxed);
    }
}
stackchan::config::ServoPositionsView servo_positions()
{
    if (g_state == nullptr) return {-1, -1};
    return {g_state->servo_yaw_raw.load(std::memory_order_relaxed),
            g_state->servo_pitch_raw.load(std::memory_order_relaxed)};
}

// LED state pulled live out of SharedState atomics. Used by both BLE chr 0x20
// READ and HTTP `GET /api/led-state`.
stackchan::config::LedState read_led_state()
{
    stackchan::config::LedState s{};
    if (g_state == nullptr) return s;
    const std::uint32_t color = g_state->led_color.load(std::memory_order_relaxed);
    s.mode = g_state->led_mode.load(std::memory_order_relaxed);
    s.r = static_cast<std::uint8_t>((color >> 16) & 0xFF);
    s.g = static_cast<std::uint8_t>((color >>  8) & 0xFF);
    s.b = static_cast<std::uint8_t>( color        & 0xFF);
    s.brightness = g_state->led_brightness.load(std::memory_order_relaxed);
    s.gradient_period_ds = g_state->led_gradient_period_ds.load(std::memory_order_relaxed);
    return s;
}

// Apply a patch onto SharedState. led_color packs the three components into a
// single u32 so the load above stays lock-free; we read-modify-write here
// since at most one writer (BLE host task or HTTP worker) is touching it.
void apply_led_patch(const stackchan::config::LedStatePatch& p)
{
    if (g_state == nullptr) return;
    if (p.mode) {
        const std::uint8_t m = *p.mode;
        // Clamp invalid modes to "off" (led_modes.hpp: 0=off .. 9=police).
        g_state->led_mode.store(m < stackchan::app::led::kEffectCount ? m : 0, std::memory_order_relaxed);
    }
    if (p.r || p.g || p.b) {
        std::uint32_t cur = g_state->led_color.load(std::memory_order_relaxed);
        std::uint8_t cr = static_cast<std::uint8_t>((cur >> 16) & 0xFF);
        std::uint8_t cg = static_cast<std::uint8_t>((cur >>  8) & 0xFF);
        std::uint8_t cb = static_cast<std::uint8_t>( cur        & 0xFF);
        if (p.r) cr = *p.r;
        if (p.g) cg = *p.g;
        if (p.b) cb = *p.b;
        g_state->led_color.store((static_cast<std::uint32_t>(cr) << 16) |
                                 (static_cast<std::uint32_t>(cg) <<  8) |
                                 static_cast<std::uint32_t>(cb),
                                 std::memory_order_relaxed);
    }
    if (p.brightness) {
        g_state->led_brightness.store(*p.brightness, std::memory_order_relaxed);
    }
    if (p.gradient_period_ds) {
        // Clamp 0 → 1 so the divisor in led_task never hits zero. The wire
        // protocol accepts the full u8 range; we just refuse the one
        // pathological value here rather than sprinkle clamps on every read.
        const std::uint8_t v = *p.gradient_period_ds == 0 ? 1 : *p.gradient_period_ds;
        g_state->led_gradient_period_ds.store(v, std::memory_order_relaxed);
    }
    // Persist immediately so a reboot replays the same look. The settings
    // UI debounces writes ~150 ms so we don't write to NVS faster than the
    // user can drag a slider; HTTP clients posting in a loop are on their
    // own (no debounce here).
    const std::uint8_t mode = g_state->led_mode.load(std::memory_order_relaxed);
    const std::uint32_t color = g_state->led_color.load(std::memory_order_relaxed);
    const std::uint8_t bright = g_state->led_brightness.load(std::memory_order_relaxed);
    const std::uint8_t period_ds = g_state->led_gradient_period_ds.load(std::memory_order_relaxed);
    (void)stackchan::config::store::save_led_state(mode, color, bright, period_ds);
}

// Render the last-turn audio metrics as JSON for BLE chr 0x1f + HTTP
// `GET /api/metrics/audio`. Same getter is wired to both transports so
// clients see the same payload regardless of how they connect. Returns
// "{}" before the first turn finishes.
std::string audio_metrics_json()
{
    if (g_state == nullptr) return "{}";
    const auto m = g_state->snapshot_audio_metrics();
    if (m.turn_at_ms == 0) return "{}";
    char buf[640];
    std::snprintf(
        buf, sizeof(buf),
        "{"
        "\"turn_at_ms\":%u,"
        "\"chunks\":%u,"
        "\"speaker_sample_rate\":%u,"
        "\"played_sps\":%.1f,"
        "\"recv_lag_us\":{\"avg\":%.0f,\"min\":%.0f,\"max\":%.0f},"
        "\"recv_to_queued_ms\":{\"avg\":%.1f,\"min\":%.1f,\"max\":%.1f},"
        "\"spk_queue\":{\"avg\":%.2f,\"min\":%.0f,\"max\":%.0f},"
        "\"pcm_lag_samples\":{\"avg\":%.0f,\"max\":%.0f}"
        "}",
        static_cast<unsigned>(m.turn_at_ms),
        static_cast<unsigned>(m.chunk_count),
        static_cast<unsigned>(m.speaker_sample_rate),
        static_cast<double>(m.played_sps),
        static_cast<double>(m.recv_lag_us_avg),
        static_cast<double>(m.recv_lag_us_min),
        static_cast<double>(m.recv_lag_us_max),
        static_cast<double>(m.recv_to_queued_ms_avg),
        static_cast<double>(m.recv_to_queued_ms_min),
        static_cast<double>(m.recv_to_queued_ms_max),
        static_cast<double>(m.spk_queue_avg),
        static_cast<double>(m.spk_queue_min),
        static_cast<double>(m.spk_queue_max),
        static_cast<double>(m.pcm_lag_samples_avg),
        static_cast<double>(m.pcm_lag_samples_max));
    return std::string{buf};
}

// CoreS3 mic + speaker share I2S_NUM_1, so we have to hand the bus around
// explicitly. Records `seconds` of audio at 16 kHz then plays it straight
// back. Blocks the caller for ~2 * seconds.
[[maybe_unused]] void record_and_playback(std::uint32_t seconds, const char* label)
{
    constexpr std::uint32_t kSampleRate = 16'000;
    std::vector<std::int16_t> buf(kSampleRate * seconds, 0);

    while (M5.Speaker.isPlaying()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    M5.Speaker.end();
    vTaskDelay(pdMS_TO_TICKS(20));

    ESP_LOGI(kTag, "%s: recording %u s...", label, static_cast<unsigned>(seconds));
    if (!M5.Mic.record(buf.data(), buf.size(), kSampleRate, /*stereo=*/false)) {
        ESP_LOGE(kTag, "M5.Mic.record returned false");
        return;
    }
    for (int i = 0; i < 50 && M5.Mic.isRecording() == 0; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    while (M5.Mic.isRecording()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    M5.Mic.end();
    vTaskDelay(pdMS_TO_TICKS(20));

    ESP_LOGI(kTag, "%s: playing back...", label);
    M5.Speaker.playRaw(buf.data(), buf.size(), kSampleRate, /*stereo=*/false);
    while (M5.Speaker.isPlaying()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    ESP_LOGI(kTag, "%s: done", label);
}

void demo_loop(const std::string& jtts_config_json, bool has_battery, bool conversation_enabled,
               const stackchan::app::ServoLimits& limits)
{
    using namespace stackchan;

    constexpr avatar::Expression kCycle[] = {
        avatar::Expression::Neutral, avatar::Expression::Happy, avatar::Expression::Doubt,
        avatar::Expression::Sad,     avatar::Expression::Angry, avatar::Expression::Sleepy,
    };

    // Random head pose targets, redrawn every kPoseMinMs..kPoseMaxMs. The
    // ranges come from the per-device ServoLimits so the demo respects the
    // configured motion (servo_task also clamps defensively).
    (void)limits; // live from head::limits() (calibration applies without a reboot)
    constexpr std::uint32_t kPoseMinMs = 10000;
    constexpr std::uint32_t kPoseMaxMs = 20000;
    constexpr std::uint32_t kExpressionPeriodMs = 5000;
    constexpr std::uint32_t kSpeechMinMs = 6000;
    constexpr std::uint32_t kSpeechMaxMs = 12000;

    static app::Speech speech;
    speech.configure(jtts_config_json);

    // This loop polls the touch screen. At the main task's default priority
    // (1) it lost the CPU to media streaming on core 0 and taps went missing;
    // it sleeps most of the time, so running it at the stream's level is cheap.
    vTaskPrioritySet(nullptr, 4);

    auto rand_in = [](float low, float high) {
        const float u = static_cast<float>(esp_random()) / static_cast<float>(UINT32_MAX);
        return low + (high - low) * u;
    };
    auto rand_range_ms = [](std::uint32_t low, std::uint32_t high) {
        return low + (esp_random() % (high - low + 1));
    };

    std::size_t expression_index = 0;
    std::uint32_t next_expression_ms = 0;
    std::uint32_t next_pose_ms = 0;
    std::uint32_t next_speech_ms = 2000; // first babble shortly after boot

    // Base-board battery monitor (INA226 on the internal I2C bus). Read here —
    // the only task that touches m5::In_I2C — and published to SharedState +
    // the BLE / Wi-Fi services. Only the M5 base has the INA226; on boards
    // without it (Takao) skip entirely, leaving battery_* = -1 ("—" everywhere).
    constexpr std::uint32_t kBatteryPeriodMs = 5000;
    app::BatteryMonitor battery;
    if (has_battery) {
        battery.begin();
    }
    std::uint32_t next_battery_ms = 0;

    // Nadenade (head-petting) detection on the top-mounted Si12T sensor.
    //
    // A static "is something touching?" test kept false-firing on 2.4 GHz
    // EMI. Captured sensor traces show the real discriminator is the *onset
    // order*: a real pet drags across the head, so each zone first reaches a
    // firm contact (intensity 3) in spatial order — front→middle→back, or the
    // reverse. (Untouched, the chip reads a clean 0 0 0; the zones overlap
    // heavily mid-stroke — front=3,middle=3 ties etc. — so tracking a single
    // "dominant" zone doesn't work; the first-hit timestamps do.)
    //
    // We trigger only when all three zones have hit intensity 3 within one
    // gesture AND their first-hit times are monotonic across the head, with
    // the two ends hit in *different* samples so a single uniform RFI spike
    // (all three at once) can't qualify.
    //   - kStrokePeakIntensity: a zone counts as "hit" at this intensity (3).
    //   - kStrokeGapMs: an all-quiet stretch this long ends the gesture.
    constexpr std::uint8_t kStrokePeakIntensity = 3;
    constexpr std::uint32_t kStrokeGapMs = 600;
    constexpr std::uint32_t kNadenadeCooldownMs = 4000;
    std::array<std::uint32_t, 3> stroke_hit_ms{0, 0, 0}; // first-hit-3 time per zone (0 = not yet)
    std::uint32_t stroke_active_ms = 0;   // last time any zone was non-zero
    std::uint32_t next_nadenade_ms = 0;   // earliest time we'll trigger again
    // Pat (listen gate): see the head-sensor block in the loop.
    constexpr int kPatFirmPolls = 3;          // ~90 ms of firm contact at the loop's pace
    constexpr std::uint32_t kPatMaxMs = 1500; // longer is a hold (or a stuck sensor)
    bool pat_armed = false;
    int pat_firm_polls = 0;
    std::uint32_t pat_start_ms = 0;
    // A pat / pet: open the assistant's listen gate (the conversation task
    // does the cues).
    const auto request_listen = [] {
        if (!g_state->request_listen()) return;
        if (g_tier.listen_opened != nullptr) g_tier.listen_opened(); // Roombot: pause the music
    };

    // Set true by the (render-task) completion callback so demo_loop knows
    // the previous balloon finished. Atomics keep it thread-safe.
    static std::atomic<bool> balloon_in_flight{false};

    // Wi-Fi state edge detection: while disconnected we pin a persistent
    // "Wi-Fi: Disconnected" balloon and suppress babble; when it reconnects we
    // show the IP address so the user knows where to find the web UI.
    bool wifi_warning_active = false;
    bool ip_announced = false;


    // Screen sleep state (see the block in the loop).
    std::uint32_t screen_active_ms = 0;
    bool screen_asleep = false;
    bool eat_touch = false;
    int wake_level = 128;

    for (;;) {
        // A component owns the internal I2C bus for a moment (camera sensor
        // setup): stay off it. Before M5.update(), which reads the touch
        // panel and the power chip over that bus.
        if (g_state->i2c_quiet.load(std::memory_order_relaxed)) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        // Drive M5.update() so M5.Touch / M5.BtnPWR latch their state machines.
        M5.update();

        const std::uint32_t now_ms = static_cast<std::uint32_t>(esp_timer_get_time() / 1000);

        // Battery: sample the INA226 every few seconds and fan the result out to
        // the device UI (SharedState) + the BLE / Wi-Fi settings services.
        if (has_battery && now_ms >= next_battery_ms) {
            next_battery_ms = now_ms + kBatteryPeriodMs;
            if (auto r = battery.read()) {
                const int mv = static_cast<int>(r->voltage * 1000.0f + 0.5f);
                const int ma = static_cast<int>(r->current * 1000.0f + (r->current >= 0 ? 0.5f : -0.5f));
                const int pct = app::battery_percent_from_voltage(r->voltage);
                g_state->battery_mv.store(static_cast<std::int16_t>(mv), std::memory_order_relaxed);
                g_state->battery_ma.store(static_cast<std::int16_t>(ma), std::memory_order_relaxed);
                g_state->battery_pct.store(static_cast<std::int8_t>(pct), std::memory_order_relaxed);
                config::notify_battery(mv, ma, pct);
                wifi_config::set_battery(mv, ma, pct);
            }
        }

        // On-demand Bluetooth (bring-up/teardown needs this internal stack).
        app::bluetooth::tick(now_ms);
        app::head::tick(now_ms);
        app::life::tick(now_ms);
        app::senses::tick(now_ms);
        app::settings::tick(now_ms);

        // Screen sleep (Settings > Display): backlight off after N idle
        // minutes. While asleep, backlight requests (sliders) only change the
        // level it wakes to; screen_wake (pet, voice, an alert from the
        // desk), the assistant talking, or a touch light it again. The touch
        // that wakes it is eaten until release, so it can't press a button
        // the user couldn't see.
        {
            const bool touched = M5.Touch.getDetail().isPressed();
            const auto st = g_state->conversation_status.load(std::memory_order_relaxed);
            const bool busy = st == app::ConvStatus::Thinking || st == app::ConvStatus::Speaking ||
                              (st == app::ConvStatus::Listening && !g_state->listen_always.load()) ||
                              (g_tier.keep_awake != nullptr && g_tier.keep_awake()); // a video, the night clock
            const bool woken = g_state->screen_wake.exchange(false, std::memory_order_relaxed);
            if (touched || busy || woken) screen_active_ms = now_ms;
            if (touched) g_last_touch_ms.store(now_ms, std::memory_order_relaxed);
            const std::uint32_t sleep_min = g_state->screen_sleep_min.load(std::memory_order_relaxed);
            if (!screen_asleep) {
                if (sleep_min != 0 && now_ms - screen_active_ms > sleep_min * 60'000u) {
                    screen_asleep = true;
                    wake_level = M5.Display.getBrightness();
                    if (const int b = g_state->display_brightness_req.exchange(-1); b >= 0) wake_level = b;
                    M5.Display.setBrightness(0);
                    g_state->screen_asleep.store(true);
                    ESP_LOGI(kTag, "screen sleep after %u min idle", static_cast<unsigned>(sleep_min));
                }
            } else {
                if (const int b = g_state->display_brightness_req.exchange(-1); b >= 0) wake_level = b;
                if (screen_active_ms == now_ms) {
                    screen_asleep = false;
                    eat_touch = touched;
                    M5.Display.setBrightness(static_cast<std::uint8_t>(wake_level));
                    g_state->screen_asleep.store(false);
                    ESP_LOGI(kTag, "screen wake (%s)", touched ? "touch" : woken ? "event" : "busy");
                }
            }
            if (eat_touch) {
                if (!touched) eat_touch = false; // released: M5 has latched it, nothing fires
                vTaskDelay(pdMS_TO_TICKS(30));
                continue;
            }
        }

        // LCD touch (M5.Touch — the screen's capacitive touch, distinct from
        // the Si12T head sensor) drives the on-device UI. Forward every press
        // to the UI module, which hit-tests it against the current page.
        // Handled before the conversation/audio early-returns so the UI opens
        // in every mode.
        {
            const auto td = M5.Touch.getDetail();
            // Horizontal swipes drive the app launcher: from the avatar they
            // open it, inside it they page. M5Unified reports a fast swipe as
            // a flick and a slow one as a drag — accept both on release.
            // Launcher taps fire on release (wasClicked) so the press that
            // starts a swipe never doubles as a tap; the settings UI keeps
            // its original press-time handling.
            // Classify on release ourselves. M5Unified calls anything that
            // moved over 8 px a drag and anything held over 500 ms a hold,
            // and neither counts as a click — so slightly wobbly or slow
            // taps were being dropped. Under 40 px of travel is a tap (at
            // the touch-down point); more is a swipe.
            const int fdx = td.distanceX();
            const int adx = fdx < 0 ? -fdx : fdx;
            const int ady = td.distanceY() < 0 ? -td.distanceY() : td.distanceY();
            const bool released = td.wasReleased();
            const bool swipe = released && std::max(adx, ady) >= 40;
            const bool tap = released && !swipe;
            const bool h_flick = swipe && adx > ady;
            if (td.wasPressed()) app::life::note(app::life::Event::Touch);
            // A screen can take a gesture as a live drag (sliders, the head
            // pad): press / move / release instead of tap / swipe.
            static bool dragging = false;
            static std::uint32_t last_drag_ms = 0;
            static int last_drag_x = -1, last_drag_y = -1;
            if (app::screens::active() && td.wasPressed()) {
                dragging = app::screens::handle_press(td.x, td.y);
                last_drag_x = td.x;
                last_drag_y = td.y;
                last_drag_ms = now_ms;
            }
            if (dragging) {
                if (released) {
                    app::screens::handle_release(td.x, td.y);
                    dragging = false;
                } else if (td.isPressed() && now_ms - last_drag_ms >= 30 &&
                           (td.x != last_drag_x || td.y != last_drag_y)) {
                    app::screens::handle_drag(td.x, td.y);
                    last_drag_x = td.x;
                    last_drag_y = td.y;
                    last_drag_ms = now_ms;
                }
            } else if (app::screens::active()) {
                // App screens get swipes in both directions, unless the
                // screen claims a moving finger as a drag first.
                if (td.isPressed() && app::screens::handle_move(td.base_x, td.base_y, td.x, td.y)) {
                    dragging = true;
                    last_drag_x = td.x;
                    last_drag_y = td.y;
                    last_drag_ms = now_ms;
                } else if (swipe) {
                    app::screens::handle_swipe(fdx, td.distanceY());
                } else if (tap) {
                    app::screens::handle_tap(td.base_x, td.base_y);
                }
            } else if (app::launcher::active()) {
                if (h_flick) {
                    // Swipe left (finger moves -x) = next page.
                    app::launcher::handle_swipe(fdx < 0 ? +1 : -1);
                } else if (tap) {
                    app::launcher::handle_tap(td.base_x, td.base_y);
                }
            } else if (h_flick) {
                app::launcher::open_by_swipe(td.base_x);
            } else if (tap && td.base_x >= 320 - app::quick_panel::kCornerW &&
                       td.base_y < app::quick_panel::kCornerH) {
                // Top-right corner (the clock + gear): quick settings.
                app::quick_panel::open();
            } else if (tap && app::hud::admin_hit(td.base_x, td.base_y)) {
                app::hud::end_admin(); // the countdown chip: give admin rights back now
            } else if (tap && app::hud::start_hit(td.base_x, td.base_y)) {
                app::launcher::open(); // the theme's start button
            } else if (tap && app::hud::tray_hit(td.base_x, td.base_y)) {
                app::quick_panel::open(); // the theme's tray clock
            } else if (tap && app::hud::strip_hit(td.base_x, td.base_y) &&
                       !(g_state->conversation_active.load(std::memory_order_relaxed) &&
                         !g_state->conversation_idle.load(std::memory_order_relaxed))) {
                // The stats strip under the face: the tier's (Server Bot: the
                // dashboards). (Mid-reply a tap is a barge-in instead, below.)
                if (g_tier.strip_tap != nullptr) g_tier.strip_tap();
            } else if (td.wasPressed() && !(td.x >= 320 - app::quick_panel::kCornerW &&
                                            td.y < app::quick_panel::kCornerH)) {
                // A tap on the face while the assistant is mid-reply is a
                // barge-in request: voice input is paused for the whole turn,
                // so the screen tap is how the user interrupts. The
                // conversation task consumes this during playback.
                if (g_state->conversation_active.load(std::memory_order_relaxed) &&
                    !g_state->conversation_idle.load(std::memory_order_relaxed)) {
                    g_state->barge_in_request.store(true, std::memory_order_relaxed);
                }
            }
        }

        if (g_tier.tick != nullptr) g_tier.tick(*g_state, now_ms);
        // Aqua turns Graphite in quiet hours (or late at night without them).
        {
            const time_t t = time(nullptr);
            struct tm lt;
            const bool night = t > 1600000000 && localtime_r(&t, &lt) != nullptr && (lt.tm_hour >= 22 || lt.tm_hour < 7);
            stackchan::ui::set_dark((g_tier.quiet != nullptr && g_tier.quiet()) || night);
        }

        // Head sensor for screens that want it (alarm: stop; player: pause).
        // Only a fresh touch counts — untouched, then firm contact on two
        // polls in a row. The Si12T can sit stuck at a high reading (RF), and
        // a level test then fired the moment a screen opened.
        {
            static bool armed = false;     // seen untouched since the screen came up
            static int firm_polls = 0;
            if (g_touch != nullptr && app::screens::wants_head_touch()) {
                const auto r = g_touch->read();
                const bool firm = std::max({r.front(), r.middle(), r.back()}) >= kStrokePeakIntensity;
                if (!r.any_touched()) {
                    armed = true;
                    firm_polls = 0;
                } else if (armed && firm && ++firm_polls == 2) {
                    armed = false; // needs a release before it can fire again
                    app::screens::handle_head_touch();
                }
            } else {
                armed = false;
                firm_polls = 0;
            }
        }

        // Backlight requests from the screens (night clock dimming, alarm).
        if (const int b = g_state->display_brightness_req.exchange(-1); b >= 0) {
            M5.Display.setBrightness(static_cast<std::uint8_t>(b));
        }

        const bool conv_active = g_state->conversation_active.load(std::memory_order_relaxed);
        const bool conv_idle = g_state->conversation_idle.load(std::memory_order_relaxed);

        // Screens step aside while the assistant talks, so the face is back
        // for the reply.
        {
            const auto st = g_state->conversation_status.load(std::memory_order_relaxed);
            // A pat-opened listen window only moves the night clock aside
            // (Listening means the gate is open when it's in use).
            const bool assistant_busy = st == app::ConvStatus::Thinking || st == app::ConvStatus::Speaking;
            const bool pat_listening = st == app::ConvStatus::Listening && !g_state->listen_always.load();
            // A pat still waiting for the session is given up on after 5 s.
            if (g_state->listen_request.load() && now_ms - g_state->listen_request_ms.load() > 5000) {
                g_state->listen_request.store(false);
            }
            if (assistant_busy) (void)app::screens::yield_to_assistant();
            else if (pat_listening) (void)app::screens::yield_to_listening();
        }
        // Idle behaviours (random head poses, nadenade) run when there is no
        // conversation OR the conversation is idly listening. The full demo
        // (mouth-sync, Wi-Fi balloon, babble, expression cycle) runs only when
        // there is no conversation at all — otherwise it would fight the
        // conversation task for the avatar and the I2S bus.
        // App screens hold the head still.
        const bool allow_idle_demo = (!conv_active || conv_idle) && !app::screens::active();
        const bool allow_full_demo = !conv_active;

        // Nadenade: poll the top sensor and look for a directional stroke
        // across the three zones. On a completed stroke, run a quick happy
        // head-wobble. The wobble blocks demo_loop's normal scheduling for
        // ~1.4 s but the render and servo tasks keep running.
        //
        // A pat (a short firm touch, then let go) or a pet also opens the
        // assistant's listen gate. This runs ahead of the idle-demo cut-off so
        // it works over the night clock and the launcher too (the wobble only
        // on the face), but not on a screen that takes the sensor itself
        // (alarm, player, photo booth) or mid-turn (a firm touch while it
        // speaks is the barge-in). While media holds the mic it says so.
        if (g_touch != nullptr && !wifi_warning_active && now_ms >= next_nadenade_ms &&
            !app::screens::wants_head_touch() &&
            (!conv_active || conv_idle || g_state->audio_released.load(std::memory_order_relaxed))) {
            const auto reading = g_touch->read();
            const std::uint8_t f = reading.front(), mid = reading.middle(), bk = reading.back();
            const std::uint8_t mx = std::max({f, mid, bk});

            // Edge-triggered diagnostic — only log when the reading
            // actually changes, otherwise a chip that gets stuck at
            // `2 2 2` from RFI floods the serial port at 20 Hz.
            static std::uint8_t last_logged[3] = {0xFF, 0xFF, 0xFF};
            if (f != last_logged[0] || mid != last_logged[1] || bk != last_logged[2]) {
                if (reading.any_touched() ||
                    last_logged[0] != 0 || last_logged[1] != 0 || last_logged[2] != 0) {
                    ESP_LOGI(kTag, "touch raw: front=%u middle=%u back=%u", f, mid, bk);
                }
                last_logged[0] = f;
                last_logged[1] = mid;
                last_logged[2] = bk;
            }

            // Pat: untouched, then firm contact on kPatFirmPolls polls, let go
            // within kPatMaxMs. Needing the release (and a quiet start) keeps
            // the Si12T's stuck-high RF readings from counting.
            if (!reading.any_touched()) {
                if (pat_armed && pat_firm_polls >= kPatFirmPolls && now_ms - pat_start_ms <= kPatMaxMs) {
                    ESP_LOGI(kTag, "head pat (%d firm polls, %u ms)", pat_firm_polls,
                             static_cast<unsigned>(now_ms - pat_start_ms));
                    app::life::note(app::life::Event::Touch);
                    request_listen();
                }
                pat_armed = true;
                pat_firm_polls = 0;
            } else if (pat_armed) {
                if (mx >= kStrokePeakIntensity && pat_firm_polls++ == 0) pat_start_ms = now_ms;
                if (pat_firm_polls > 0 && now_ms - pat_start_ms > kPatMaxMs) pat_armed = false; // held: not a pat
            }

            // End (and clear) the gesture once the head's been all-quiet for
            // longer than the inter-zone gap.
            if (now_ms - stroke_active_ms > kStrokeGapMs) {
                stroke_hit_ms = {0, 0, 0};
            }
            if (mx > 0) stroke_active_ms = now_ms;

            // Record the first time each zone reaches a firm contact in this
            // gesture.
            if (f   >= kStrokePeakIntensity && stroke_hit_ms[0] == 0) stroke_hit_ms[0] = now_ms;
            if (mid >= kStrokePeakIntensity && stroke_hit_ms[1] == 0) stroke_hit_ms[1] = now_ms;
            if (bk  >= kStrokePeakIntensity && stroke_hit_ms[2] == 0) stroke_hit_ms[2] = now_ms;

            bool stroke_complete = false;
            if (stroke_hit_ms[0] && stroke_hit_ms[1] && stroke_hit_ms[2]) {
                // All three zones firmly touched within one gesture. Accept
                // only a monotonic onset order across the head, with the two
                // ends hit in different samples (so a single all-three RFI
                // spike — equal timestamps — can't qualify).
                const auto a = stroke_hit_ms[0], b = stroke_hit_ms[1], c = stroke_hit_ms[2];
                const bool fwd = a <= b && b <= c && a < c;   // front→middle→back
                const bool rev = a >= b && b >= c && a > c;   // back→middle→front
                stroke_complete = fwd || rev;
                if (!stroke_complete) {
                    // Hit all three but not cleanly ordered → drop so a noisy
                    // simultaneous lift can't linger and re-qualify.
                    stroke_hit_ms = {0, 0, 0};
                }
            }

            if (stroke_complete) {
                const char* direction =
                    stroke_hit_ms[0] < stroke_hit_ms[2] ? "front_to_back" : "back_to_front";
                ESP_LOGI(kTag, "nadenade! stroke %s (hit ms: f=%u m=%u b=%u)",
                         direction,
                         static_cast<unsigned>(stroke_hit_ms[0]),
                         static_cast<unsigned>(stroke_hit_ms[1]),
                         static_cast<unsigned>(stroke_hit_ms[2]));
                stackchan::wifi_config::mcp_events::publish_touch_stroke(direction);
                app::life::note(app::life::Event::Pet);
                request_listen();
                if (!allow_idle_demo) {
                    // Over a screen: no wobble, the face isn't showing.
                    stroke_hit_ms = {0, 0, 0};
                    stroke_active_ms = 0;
                    next_nadenade_ms = now_ms + kNadenadeCooldownMs;
                    continue;
                }
                speech.stop();
                const float prev_yaw = g_state->target_yaw_deg.load(std::memory_order_relaxed);
                const int prev_expr = g_state->expression.load(std::memory_order_relaxed);

                g_state->expression.store(static_cast<int>(avatar::Expression::Happy),
                                          std::memory_order_relaxed);
                g_state->servo_speed_override.store(800, std::memory_order_relaxed); // ~120°/s
                balloon_in_flight.store(true, std::memory_order_release);
                g_state->set_balloon_text("~pets~ ♡", /*hold_ms=*/2200, [] {
                    balloon_in_flight.store(false, std::memory_order_release);
                });

                // The happy wiggle only in Random mode: a locked head stays put.
                constexpr float kWobbleDeg = 8.0f;
                constexpr std::uint32_t kHalfPeriodMs = 160;
                const float prev_pitch = app::head::pitch();
                if (app::head::allowed(app::head::Source::Pet)) {
                    for (int i = 0; i < 4; ++i) {
                        (void)app::head::set_pose(-kWobbleDeg, prev_pitch, app::head::Source::Pet);
                        vTaskDelay(pdMS_TO_TICKS(kHalfPeriodMs));
                        (void)app::head::set_pose(+kWobbleDeg, prev_pitch, app::head::Source::Pet);
                        vTaskDelay(pdMS_TO_TICKS(kHalfPeriodMs));
                    }
                    (void)app::head::set_pose(prev_yaw, prev_pitch, app::head::Source::Pet);
                }
                vTaskDelay(pdMS_TO_TICKS(kHalfPeriodMs));
                g_state->servo_speed_override.store(0, std::memory_order_relaxed);
                g_state->expression.store(prev_expr, std::memory_order_relaxed);

                stroke_hit_ms = {0, 0, 0};
                stroke_active_ms = 0;
                const std::uint32_t after_ms = static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
                next_nadenade_ms = after_ms + kNadenadeCooldownMs;
                // Push back demo activity so the wobble doesn't fight a
                // freshly-scheduled random pose / babble.
                next_speech_ms = after_ms + 1500;
                next_pose_ms = std::max(next_pose_ms, after_ms + 2000);
                continue;
            }
        } else {
            pat_armed = false; // a touch that began elsewhere (alarm stop, cooldown) isn't a pat
        }

        // While the conversation is thinking / speaking it owns the avatar —
        // stand down completely.
        if (!allow_idle_demo) {
            // Stay responsive to touch while an app screen is up.
            const bool ui_up = app::screens::active() || app::launcher::active();
            vTaskDelay(pdMS_TO_TICKS(ui_up ? 30 : 100));
            continue;
        }

        if (allow_full_demo) {
            // Mouth opens with the current speech envelope; closed while silent.
            g_state->mouth_open.store(speech.current_mouth_open(), std::memory_order_relaxed);

            // The "Wi-Fi: 切断中" balloon and the babble suppression below only
            // make sense when the assistant actually needs the network — i.e.
            // when the conversation backend (OpenAI / Gemini / XiaoZhi) is on.
            // With conversation disabled the demo is fully self-contained
            // (local jtts babble), so we ignore Wi-Fi state entirely and let
            // the idle behaviour run from boot without waiting for an AP.
            const bool wifi_ok = !conversation_enabled || app::wifi_is_connected();
            if (!wifi_ok && !wifi_warning_active) {
                speech.stop();
                // hold_ms = UINT32_MAX so the balloon stays put until we clear it.
                g_state->set_balloon_text("Wi-Fi: Disconnected", /*hold_ms=*/UINT32_MAX);
                balloon_in_flight.store(false, std::memory_order_release);
                wifi_warning_active = true;
            } else if (wifi_ok && wifi_warning_active) {
                wifi_warning_active = false;
                next_speech_ms = now_ms + 6000;
                if (!ip_announced) {
                    ip_announced = true;
                    esp_netif_t* nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
                    esp_netif_ip_info_t ip_info{};
                    char ip_str[24] = {};
                    if (nif && esp_netif_get_ip_info(nif, &ip_info) == ESP_OK && ip_info.ip.addr != 0) {
                        std::snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&ip_info.ip));
                    }
                    if (ip_str[0] != '\0') {
                        const std::string msg = std::string("IP: ") + ip_str;
                        balloon_in_flight.store(true, std::memory_order_release);
                        g_state->set_balloon_text(msg, /*hold_ms=*/8000, [] {
                            balloon_in_flight.store(false, std::memory_order_release);
                        });
                    } else {
                        g_state->clear_balloon();
                    }
                } else {
                    g_state->clear_balloon();
                }
            }

            // Kick off a new babble + balloon once the previous balloon is done
            // (callback resets balloon_in_flight) AND audio is idle AND the
            // random dwell time has elapsed. Suppressed while Wi-Fi is down so
            // the disconnected balloon stays visible.
            if (!wifi_warning_active &&
                now_ms >= next_speech_ms &&
                !speech.is_speaking() &&
                !balloon_in_flight.load(std::memory_order_acquire)) {
                // Speak a phrase and show ITS display text in the balloon —
                // babble() returns the display (発話内容) of the same phrase
                // it synthesises (発声内容), so screen and voice always match.
                const std::string display = speech.babble(esp_random());
                if (!display.empty()) {
                    balloon_in_flight.store(true, std::memory_order_release);
                    g_state->set_balloon_text(display, /*hold_ms=*/0, [] {
                        balloon_in_flight.store(false, std::memory_order_release);
                    });
                }
                next_speech_ms = now_ms + rand_range_ms(kSpeechMinMs, kSpeechMaxMs);
            }
        }


        // Random yaw + pitch every 10–20 s.
        // Only in Random mode (head::set_pose refuses otherwise).
        if (now_ms >= next_pose_ms) {
            // Glances, not full sweeps: within ~45 deg of ahead, and from
            // level up to ~25 deg above it (the range allows far more).
            const auto lim = app::head::limits();
            const float glance_up = std::min<float>(lim.pitch_max_deg, lim.pitch_min_deg + 25.0f);
            (void)app::head::set_pose(rand_in(std::max(lim.yaw_min_deg, -45), std::min(lim.yaw_max_deg, 45)),
                                      rand_in(lim.pitch_min_deg, glance_up), app::head::Source::Random);
            next_pose_ms = now_ms + rand_range_ms(kPoseMinMs, kPoseMaxMs);
        }

        // Cycle expression every 5 s — full demo only; during a conversation
        // the model drives the expression via the set_expression tool.
        if (allow_full_demo && now_ms >= next_expression_ms) {
            g_state->expression.store(static_cast<int>(kCycle[expression_index]), std::memory_order_relaxed);
            expression_index = (expression_index + 1) % (sizeof(kCycle) / sizeof(kCycle[0]));
            next_expression_ms = now_ms + kExpressionPeriodMs;
        }

        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

// App launcher registration. One card per
// Stack-chan function; a horizontal swipe on the avatar opens the grid.
// Actions run on demo_loop's task, so anything that blocks for more than a
// frame goes through actions::*_async / its own task. The tier's apps come
// first (its init registers them), then the core's.
void init_app_launcher()
{
    namespace launcher = stackchan::app::launcher;
    namespace actions = stackchan::app::actions;
    // RGB565 accent for a card header (RichCanvas isn't available here).
    auto rgb = [](std::uint8_t r, std::uint8_t g, std::uint8_t b) -> std::uint16_t {
        return static_cast<std::uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    };

    launcher::init(*g_state);
    stackchan::app::tools::init(*g_state);
    // The tier's modules, apps, places, tools, LED effect and routes; before
    // led_ui::init so the LEDs app sees the tier's effect.
    if (g_tier.init != nullptr) g_tier.init(*g_state);
    stackchan::app::led_ui::init(*g_state);

    // Subtitles must fit a 75 px card (Font2); live statuses replace them.
    launcher::register_app({"Head", "move it", rgb(90, 150, 190),
                            [] { stackchan::app::head_ui::open(); },
                            [] { return std::string{stackchan::app::head::mode_name(stackchan::app::head::mode())}; },
                            "head"});
    launcher::register_app({"LEDs", "light ring", rgb(120, 200, 90),
                            [] { stackchan::app::led_ui::open(); }, {}, "leds"});
    launcher::register_app({"Settings", "device", rgb(110, 120, 140),
                            [] { stackchan::app::settings::open(); }, {}, "settings"});
}

} // namespace

namespace stackchan::app::tier {

const Hooks& get()
{
    return g_tier;
}

} // namespace stackchan::app::tier

std::uint32_t stackchan::app::last_touch_ms()
{
    return g_last_touch_ms.load(std::memory_order_relaxed);
}

const std::array<std::int16_t*, stackchan::app::kConversationSegmentBuffers>& stackchan::app::speaker_buffers()
{
    return g_speaker_buffers;
}

void stackchan::app::run(const tier::Hooks& hooks)
{
    stackchan::app::log_ring::init(); // keep the log for GET /api/<tier>/log
    g_tier = hooks;
    stackchan::ui::set_product(hooks.title, hooks.name); // title bars, Terminal's prompt
    // Surface why we (re)booted. After an unexpected reboot this pins the cause
    // — ESP_RST_BROWNOUT (power sag, e.g. sustained speaker/servo current),
    // ESP_RST_PANIC (crash/abort/assert), ESP_RST_INT_WDT / ESP_RST_TASK_WDT
    // (a task hogged the CPU). Note: opening the serial port with the repo's
    // monitor_log.py pulses DTR/RTS and shows up here as a USB/external reset,
    // so use `make monitor` (stays attached) to catch a *natural* crash reason.
    ESP_LOGW(kTag, "reset reason: %d", static_cast<int>(esp_reset_reason()));

    // Confirm the running image so the bootloader doesn't roll back on the
    // next reboot. CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y leaves freshly-OTA'd
    // images in PENDING_VERIFY until this call promotes them to VALID. We do
    // it unconditionally — for boot from the original factory partition it's
    // a no-op, for boot after an OTA it locks in the new firmware.
    esp_ota_mark_app_valid_cancel_rollback();

    // cJSON nodes are ~64 B each, below SPIRAM_MALLOC_ALWAYSINTERNAL, so
    // every Gemini / hub reply would otherwise be parsed into internal RAM.
    {
        static cJSON_Hooks hooks{
            .malloc_fn = [](std::size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); },
            .free_fn = [](void* p) { heap_caps_free(p); },
        };
        cJSON_InitHooks(&hooks);
    }

    auto board_result = stackchan::board::Board::begin();
    if (!board_result) {
        ESP_LOGE(kTag, "Board::begin() failed: %d", static_cast<int>(board_result.error()));
        for (;;) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
    auto& board = *board_result;

    stackchan::app::heap_checkpoint("board");
    // Reserve the conversation task's internal-RAM speaker ring *now*, before
    // anything else has a chance to chew up DRAM. The conversation task itself
    // doesn't start until Wi-Fi associates (~12 s in), and by then other
    // subsystems (camera link's IRAM overhead, mbedtls sessions, BLE pools,
    // SSE monitor stack, …) have driven the largest contiguous internal-RAM
    // block below the 8 KiB we need per segment, and the alloc fails. Doing it
    // here (right after Board::begin(), largest ≈ 29 KiB) is the only stable
    // window. Ownership lives here — conv-task only reads from these buffers
    // and never frees them. nullptr on failure → conv-task disables itself
    // cleanly, the rest of the firmware keeps running.
    auto& g_conv_seg_buf = g_speaker_buffers; // tiers can borrow it too (speaker_buffers())
    {
        bool all_ok = true;
        for (auto& buf : g_conv_seg_buf) {
            buf = static_cast<std::int16_t*>(heap_caps_malloc(
                stackchan::app::kConversationSegmentSamples * sizeof(std::int16_t),
                MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
            if (buf == nullptr) {
                all_ok = false;
            }
        }
        if (all_ok) {
            const std::size_t largest =
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            ESP_LOGI(kTag,
                     "seg_buf reserved early: %ux%u B internal (largest now=%u B)",
                     static_cast<unsigned>(stackchan::app::kConversationSegmentBuffers),
                     static_cast<unsigned>(stackchan::app::kConversationSegmentSamples *
                                           sizeof(std::int16_t)),
                     static_cast<unsigned>(largest));
        } else {
            ESP_LOGE(kTag,
                     "failed to reserve seg_buf at boot — conversation will be disabled");
        }
    }

    stackchan::app::heap_checkpoint("seg_buf");
    // CoreS3 Speaker and Mic share I2S_NUM_1 (BCK=GPIO34, WS=GPIO33),
    // so the side that's done has to release the bus before the other
    // side can install its own driver.

    // M5Unified's mic/speaker I2S tasks default to priority 2 — below the
    // render (5), conversation (5), servo (4) and WebSocket (5) tasks — so
    // they get starved and the I2S DMA underruns: choppy playback and gappy
    // capture (which whisper then mistranscribes). Lift them above the app
    // tasks and give the speaker extra DMA buffering for jitter margin.
    {
        auto spk = M5.Speaker.config();
        spk.task_priority = 6;
        spk.dma_buf_count = 16;
        // Pin to core 1. Default (tskNO_AFFINITY) lets the speaker task
        // land on core 0 where NimBLE + Wi-Fi live; at priority 6 it
        // out-prioritises NimBLE's host task and steals CPU during
        // audio playback, which drops BLE RX throughput from ~22 KiB/s
        // to ~10 KiB/s and turns BLE audio streaming choppy.
        spk.task_pinned_core = 1;
        M5.Speaker.config(spk);
        M5.Speaker.end();

        auto mic = M5.Mic.config();
        mic.task_priority = 6;
        mic.task_pinned_core = 1;
        M5.Mic.config(mic);
        M5.Mic.end();
    }

    // Quick audio sanity check: a short rising arpeggio so we can hear
    // immediately whether the speaker is wired up correctly.
    M5.Speaker.setVolume(128);
    for (float freq : {523.25f, 659.25f, 783.99f}) { // C5 – E5 – G5
        M5.Speaker.tone(freq, 150);
        vTaskDelay(pdMS_TO_TICKS(180));
    }
    while (M5.Speaker.isPlaying()) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    M5.Speaker.end();
    vTaskDelay(pdMS_TO_TICKS(20));
    stackchan::app::heap_checkpoint("audio");

    // NVS must be initialised exactly once, before NimBLE host and Wi-Fi.
    {
        esp_err_t nvs_err = nvs_flash_init();
        if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            nvs_flash_erase();
            nvs_flash_init();
        }
    }

    // Map the `assets` partition (balloon fonts) and CRC-check it now, off the
    // render path; logs what it found.
    stackchan::flash_assets::init();

    static stackchan::config::DeviceConfig cfg = stackchan::config::load();

    // SharedState must be live BEFORE config::start brings the BLE GATT
    // service online, so an early-connecting client's writes land on real
    // state rather than being silently dropped.
    g_state = new stackchan::app::SharedState{};
    // Seed the avatar face tuning from NVS (empty → built-in default face) and
    // register the live BLE update sink, both before config::start brings the
    // GATT service online so an early client write is applied immediately.
    g_state->set_face_config(cfg.face_config_json);
    g_state->battery_gauge_enabled.store(cfg.battery_gauge_enabled, std::memory_order_relaxed);
    // LED state: replay the persisted values so the strip lights up the same
    // way it did before the reboot. NVS-missing → DeviceConfig's struct
    // defaults (gradient @ ~10%) so a fresh-install device still glows.
    g_state->led_mode.store(cfg.led_mode, std::memory_order_relaxed);
    g_state->led_color.store(cfg.led_color, std::memory_order_relaxed);
    g_state->led_brightness.store(cfg.led_brightness, std::memory_order_relaxed);
    g_state->led_gradient_period_ds.store(
        cfg.led_gradient_period_ds == 0 ? 1 : cfg.led_gradient_period_ds,
        std::memory_order_relaxed);
    g_state->led_palette.store(cfg.led_palette < stackchan::app::led::kPaletteCount ? cfg.led_palette : 0);
    stackchan::config::set_face_config_sink(&on_face_config);
    stackchan::config::set_servo_range_mode_sink(&on_servo_range_mode);
    stackchan::config::set_servo_positions_getter(&servo_positions);
    stackchan::config::set_audio_metrics_getter(&audio_metrics_json);
    stackchan::config::set_led_state_getter(&read_led_state);
    stackchan::config::set_led_state_sink(&apply_led_patch);
    // Tell the settings services which board we're on so the web UIs can hide
    // sections that don't apply (e.g. servo config on Atom-nyan). Must happen
    // before config::start / wifi_config setup so the first central read sees
    // the right value.
    stackchan::config::set_board_kind(static_cast<std::uint8_t>(board.kind()));
    if (auto r = stackchan::config::start(cfg); !r) {
        ESP_LOGE(kTag, "BLE config service failed to start: %d (continuing without BLE)",
                 static_cast<int>(r.error()));
    }
    stackchan::app::heap_checkpoint("ble");

    stackchan::app::worker::init(); // tier jobs and assistant tools
    stackchan::app::remote::init(*g_state); // routes join the web server once Wi-Fi is up
    stackchan::app::wifi_start(cfg);
    stackchan::app::heap_checkpoint("wifi");
    // Same sink/getter on the Wi-Fi side. The Wi-Fi service starts on a worker
    // task after Wi-Fi STA gets an IP — the calls below race that; the setters
    // tolerate being called before the HTTP server is up (the values are
    // cached in static storage and applied once the handlers register).
    stackchan::wifi_config::set_servo_range_mode_sink(&on_servo_range_mode);
    stackchan::wifi_config::set_servo_positions_getter(&servo_positions);
    stackchan::wifi_config::set_audio_metrics_getter(&audio_metrics_json);
    stackchan::wifi_config::set_led_state_getter(&read_led_state);
    stackchan::wifi_config::set_led_state_sink(&apply_led_patch);
    stackchan::wifi_config::set_board_kind(static_cast<std::uint8_t>(board.kind()));

    // (Channel /mcp/events bring-up happens AFTER start_conversation_task so
    //  the conv-task gets first dibs on contiguous internal RAM for its 3 ×
    //  8 KB segment buffers + TLS handshake. See below.)


    // Avatar face DSL bytecode: restore any user-uploaded override from NVS
    // (no-op when the slot is empty), then register the upload sink so
    // POST /api/avatar-dsl can hot-swap the bytecode live. The render task
    // polls SharedState::face_bytecode_version() and feeds the bytes into
    // Avatar::load_face_bytecode (or reset_face_bytecode() when empty).
    if (auto loaded = stackchan::avatar_vm::storage::load(); loaded) {
        ESP_LOGI(kTag, "avatar_vm: restored %u bytes of face bytecode from NVS",
                 static_cast<unsigned>(loaded->size()));
        g_state->set_face_bytecode(*loaded);
    } else if (loaded.error() != stackchan::avatar_vm::storage::StorageError::NotFound) {
        ESP_LOGW(kTag, "avatar_vm: load failed (%s) — using firmware default",
                 stackchan::avatar_vm::storage::to_string(loaded.error()));
    }
    stackchan::wifi_config::set_avatar_bytecode_sink(
        [](const std::uint8_t* data, std::size_t len) -> bool {
            if (g_state == nullptr) return false;
            if (data == nullptr || len == 0) {
                g_state->clear_face_bytecode();
            } else {
                g_state->set_face_bytecode({data, len});
            }
            return true;
        });

    // Channel adapter (/mcp/*) sinks. Expression / balloon ride the existing
    // SharedState pipelines (render_task picks them up next frame). `say`
    // spawns a one-shot worker because synthesis + playback can take
    // hundreds of ms, way too long to block the HTTP server task.
    stackchan::wifi_config::set_mcp_expression_sink(
        [](std::string_view name) {
            if (g_state == nullptr) return;
            // Map enum names to the Expression integer. Unknown names fall
            // back to Neutral rather than rejecting — the HTTP handler has
            // already accepted the request, so silent fallback is the kinder
            // failure mode.
            using E = stackchan::avatar::Expression;
            int v = static_cast<int>(E::Neutral);
            if (name == "happy")        v = static_cast<int>(E::Happy);
            else if (name == "sad")     v = static_cast<int>(E::Sad);
            else if (name == "angry")   v = static_cast<int>(E::Angry);
            else if (name == "doubt")   v = static_cast<int>(E::Doubt);
            else if (name == "sleepy")  v = static_cast<int>(E::Sleepy);
            else if (name == "neutral") v = static_cast<int>(E::Neutral);
            g_state->expression.store(v, std::memory_order_relaxed);
        });

    stackchan::wifi_config::set_mcp_balloon_sink(
        [](std::string_view text, std::uint32_t hold_ms) {
            if (g_state == nullptr) return;
            g_state->set_balloon_text(text, hold_ms);
        });

    stackchan::wifi_config::set_mcp_say_kana_sink(
        [](std::string_view kana_utf8) {
            // Heap-copy the bytes — `kana_utf8` is owned by the HTTP request
            // and won't survive the handler return. The task frees it.
            auto* owned = new std::string{kana_utf8};
            // 12 KiB stack in PSRAM (not internal RAM): steady-state internal-
            // RAM largest is ~10 KiB after conversation_task brings up TLS, so
            // an internal-RAM 12 KiB stack alloc silently fails (the firmware
            // returns {"ok":true} but the worker is never scheduled, and the
            // owned string leaks). The worker only touches PSRAM-friendly
            // surfaces — jtts working buffers, PCM vector, M5.Speaker
            // playRaw enqueue — none of which disable cache, so PSRAM stack
            // is safe; vTaskDeleteWithCaps frees the stack at self-delete.
            constexpr UBaseType_t kCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
            const BaseType_t rc = xTaskCreatePinnedToCoreWithCaps(
                +[](void* arg) {
                    std::unique_ptr<std::string> kana_text{static_cast<std::string*>(arg)};
                    std::u32string kana = stackchan::app::decode_utf8(*kana_text);
                    if (kana.empty()) {
                        ESP_LOGW(kTag, "/mcp/say: empty / invalid utf8");
                        vTaskDeleteWithCaps(nullptr);
                        return;
                    }
                    constexpr std::uint32_t kRate = 16000;
                    stackchan::jtts::Options opt;
                    opt.voice = stackchan::jtts::Voice::Female;
                    opt.sample_rate_hz = kRate;
                    std::vector<std::int16_t> pcm;
                    if (auto r = stackchan::jtts::synthesize(kana, pcm, opt); !r) {
                        ESP_LOGW(kTag, "/mcp/say synth fail: %s",
                                 stackchan::jtts::to_string(r.error()));
                        vTaskDeleteWithCaps(nullptr);
                        return;
                    }
                    if (pcm.empty()) {
                        vTaskDeleteWithCaps(nullptr);
                        return;
                    }
                    // Wait for any in-flight audio to finish so we don't
                    // splice mid-utterance. playRaw queues internally so it
                    // returns quickly, but we still wait here on the worker
                    // to avoid two /mcp/say calls clobbering each other.
                    while (M5.Speaker.isPlaying()) vTaskDelay(pdMS_TO_TICKS(20));
                    M5.Speaker.playRaw(pcm.data(), pcm.size(), kRate, /*stereo=*/false);
                    // Wait for the speaker queue to drain so the say_done event
                    // matches the audible completion point (Claude can chain
                    // "wait until done, then ...").
                    while (M5.Speaker.isPlaying()) vTaskDelay(pdMS_TO_TICKS(20));
                    stackchan::wifi_config::mcp_events::publish_say_done();
                    vTaskDeleteWithCaps(nullptr);
                },
                // Pin to CPU 0 (not 1). CPU 1 hosts speaker/mic (prio 6),
                // render (5), servo (4) — adding a 12 KiB PSRAM-stack worker
                // there starves render long enough that touch taps get lost
                // and IDLE1 trips task_wdt (observed 2026-06-07). CPU 0 has
                // httpd + NimBLE event tasks but much more headroom.
                "mcp_say", 12 * 1024, owned, tskIDLE_PRIORITY + 2, nullptr, 0, kCaps);
            if (rc != pdPASS) {
                // Without this log the firmware silently swallows the request
                // (handler already returned 200 OK to the adapter). Surface
                // the failure mode + the PSRAM headroom to diagnose later.
                ESP_LOGE(kTag, "/mcp/say worker task create FAILED (PSRAM largest=%u)",
                         static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)));
                delete owned;
            }
        });

    // Mic / loopback sanity check at startup.
#if CONFIG_STACKCHAN_BOOT_MIC_TEST
    record_and_playback(2, "mic test");
#endif

    stackchan::app::heap_checkpoint("mic test");
    // Servo rail: head::tick() (demo_loop) powers it up or down live from the
    // head mode (Settings / quick panel), so nothing blocks boot here.
    if (cfg.head_mode == 0) ESP_LOGI(kTag, "head mode Off: servo rail stays off");

    g_render_args = new stackchan::app::RenderTaskArgs{.display = &board.display(), .state = g_state};
    const auto servo_limits = stackchan::app::parse_servo_limits(cfg.servo_limits_json);
    {
        const auto sb = board.servo_bus_config();
        g_servo_args = new stackchan::app::ServoTaskArgs{
            .state = g_state,
            .bus_cfg = {.uart = sb.uart, .tx = sb.tx, .rx = sb.rx, .baud = sb.baud,
                        .timeout_ms = 20, .echo_cancel = sb.echo_cancel},
            .limits = servo_limits,
        };
    }
    g_touch = board.touch_sensor();
    stackchan::app::head::init(*g_state, board, servo_limits, static_cast<stackchan::app::head::Mode>(cfg.head_mode),
                                 cfg.head_homes);
    if (cfg.day_backlight != 0) {
        g_state->day_backlight.store(cfg.day_backlight);
        g_state->display_brightness_req.store(cfg.day_backlight);
    } else {
        g_state->day_backlight.store(M5.Display.getBrightness());
    }
    g_state->night_clock_enabled.store(cfg.night_clock);
    g_state->screen_sleep_min.store(cfg.screen_sleep_min);
    g_state->night_backlight.store(std::max<std::uint8_t>(cfg.night_backlight, 2));
    g_state->clock_analog.store(cfg.clock_analog);
    g_state->clock_24h.store(cfg.clock_24h);
    stackchan::ui::set_theme(static_cast<stackchan::ui::ThemeId>(cfg.ui_theme));
    g_state->voice_volume.store(cfg.voice_volume);

    // openai_enabled (name kept for BLE compat) is the "AI voice" switch. It's
    // live: the conversation task always starts and sleeps while it's off.
    g_state->voice_enabled.store(cfg.openai_enabled, std::memory_order_relaxed);
    g_state->speak_replies.store(cfg.speak_replies, std::memory_order_relaxed);
    g_state->web_search.store(cfg.web_search, std::memory_order_relaxed);
    g_state->listen_always.store(cfg.listen_always, std::memory_order_relaxed);
    stackchan::app::senses::init(*g_state);
    stackchan::app::senses::set_auto_brightness(cfg.auto_brightness);
    stackchan::app::senses::set_motion_reactions(cfg.motion_reactions);
    stackchan::app::senses::set_knock_snooze(cfg.knock_snooze);
    const char* api_key = cfg.gemini_api_key.empty() ? CONFIG_STACKCHAN_GEMINI_API_KEY
                                                     : cfg.gemini_api_key.c_str();
    ESP_LOGI(kTag, "provider=Gemini Live, key=%s, AI voice %s", api_key[0] ? "set" : "empty",
             cfg.openai_enabled ? "on" : "off");

    g_conversation_args = new stackchan::app::ConversationTaskArgs{
        .state = g_state, .api_key = api_key, .touch = g_touch,
        .system_prompt = cfg.system_prompt.c_str(),
        .extra_headers = cfg.conv_extra_headers.c_str(),
        .voice = cfg.gemini_voice.c_str(),
        .seg_buf = g_conv_seg_buf};

    // Settings + the top-right quick panel.
    stackchan::app::settings::init(*g_state);
    stackchan::app::quick_panel::init(*g_state);
    stackchan::app::head_ui::init(*g_state);
    stackchan::app::life::init(*g_state);
    stackchan::app::life::set_liveliness(cfg.liveliness);
    init_app_launcher();
    stackchan::app::start_render_task(*g_render_args);
    // Always running (8 KB PSRAM stack): it idles while the rail is off, so
    // turning the head on later needs no reboot.
    if (g_servo_args != nullptr) stackchan::app::start_servo_task(*g_servo_args);
    // NeoPixel animation task. Driven by SharedState (led_mode / led_color /
    // led_brightness). Only spun up when the board actually has a strip
    // (CoreS3 nekomimi chain on GPIO9).
    if (auto* strip = board.led_strip(); strip != nullptr && !kLedTaskDisabledForDebug) {
        g_led_args = new stackchan::app::LedTaskArgs{g_state, strip};
        stackchan::app::start_led_task(*g_led_args);
    } else if (kLedTaskDisabledForDebug) {
        ESP_LOGW(kTag, "led_task intentionally NOT started (kLedTaskDisabledForDebug)");
    }
    // The conversation task waits for Wi-Fi internally, then takes over the
    // I2S bus for always-on voice chat. Started after the boot-time mic test
    // so the two never contend for the bus.
    stackchan::app::start_conversation_task(*g_conversation_args);

    stackchan::app::heap_checkpoint("tasks");
    // Channel /mcp/events bring-up — deferred until after conv-task is created
    // so the conv-task's seg_buf_ alloc (3 × 8 KB internal-RAM contiguous) and
    // initial TLS / WebSocket setup don't race the SSE queue + monitor-task
    // stack for the same pool. mcp_events::start allocates the queue (in
    // PSRAM) and a 3 KiB internal-RAM stack for the diff monitor — small but
    // fragmenting if it lands before the segment buffers.
    stackchan::wifi_config::mcp_events::start(+[]() -> int {
        return g_state == nullptr ? 0
                                  : static_cast<int>(g_state->conversation_status.load(
                                        std::memory_order_relaxed));
    });
    // Fire the boot event once Wi-Fi has an IP — Claude wants the address +
    // FW version up front, both meaningless before the IP is assigned.
    (void)stackchan::app::spawn_task(
        +[](void* arg) {
            const std::uint8_t kind = *static_cast<std::uint8_t*>(arg);
            delete static_cast<std::uint8_t*>(arg);
            while (!stackchan::app::wifi_is_connected()) {
                vTaskDelay(pdMS_TO_TICKS(500));
            }
            const auto* desc = esp_app_get_description();
            char ip[16] = "-";
            esp_netif_t* nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
            esp_netif_ip_info_t info{};
            if (nif != nullptr && esp_netif_get_ip_info(nif, &info) == ESP_OK && info.ip.addr != 0) {
                std::snprintf(ip, sizeof(ip), IPSTR, IP2STR(&info.ip));
            }
            stackchan::wifi_config::mcp_events::publish_boot(
                desc ? desc->version : "?", ip, kind);
            vTaskDeleteWithCaps(nullptr);
        },
        // 3 KiB minimum — esp_netif_* lookups + the heap_caps_xxx that
        // ESP_LOGI on the publish path may exercise tip a 2 KiB stack into
        // overflow (observed at boot on 2026-06-07).
        "mcp_boot", 3072, new std::uint8_t{static_cast<std::uint8_t>(board.kind())},
        tskIDLE_PRIORITY + 1, 0);

    ESP_LOGI(kTag, "ready");

    stackchan::app::heap_checkpoint("ready");

    demo_loop(cfg.jtts_config_json, board.has_battery(), cfg.openai_enabled, servo_limits);
    for (;;) vTaskDelay(portMAX_DELAY); // demo_loop never returns
}
