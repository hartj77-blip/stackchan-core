// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "actions.hpp"
#include "task_util.hpp"

#include <atomic>
#include <cstdint>

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "avatar/expression.hpp"
#include "head.hpp"

namespace stackchan::app::actions {

namespace {

constexpr const char* kTag = "actions";

// One choreography at a time — the servos can't do two, and overlapping
// restores would fight over the saved LED / pose state.
std::atomic<bool> g_running{false};

// Choreographies move the head through head::set_pose (Source::Choreo): they
// run in Random and Locked mode and always put the pose back afterwards.
void pose(float yaw, float pitch)
{
    (void)head::set_pose(yaw, pitch, head::Source::Choreo);
}

struct AsyncArgs {
    void (*fn)(SharedState&);
    SharedState* state;
};

void action_task_entry(void* arg)
{
    auto* a = static_cast<AsyncArgs*>(arg);
    a->fn(*a->state);
    delete a;
    g_running.store(false, std::memory_order_release);
    vTaskDeleteWithCaps(nullptr);
}

bool spawn(void (*fn)(SharedState&), SharedState& state)
{
    bool expected = false;
    if (!g_running.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        ESP_LOGW(kTag, "choreography already running — request dropped");
        return false;
    }
    auto* args = new AsyncArgs{fn, &state};
    if (!spawn_task(action_task_entry, "action", 4096, args, tskIDLE_PRIORITY + 1, 0)) {
        delete args;
        g_running.store(false, std::memory_order_release);
        return false;
    }
    return true;
}

} // namespace

// Dance: oscillate yaw / pitch in a short choreographed sequence + sparkle LEDs.
void dance(SharedState& state)
{
    if (!head::allowed(head::Source::Choreo)) return;

    const auto orig_led    = state.led_mode.load(std::memory_order_relaxed);
    const auto orig_color  = state.led_color.load(std::memory_order_relaxed);
    const float orig_yaw   = head::yaw();
    const float orig_pitch = head::pitch();

    state.led_mode.store(6 /*sparkle*/, std::memory_order_relaxed);
    state.led_color.store(0x00FF00FF /*magenta*/, std::memory_order_relaxed);
    state.set_balloon_text("Let's dance!", 3000);

    struct Step { float yaw; float pitch; std::uint16_t speed; std::uint32_t hold_ms; };
    static constexpr Step kSequence[] = {
        {25, 0,  900, 200}, {-25, 0,  900, 200},
        {25, 15, 900, 200}, {-25, 15, 900, 200},
        {0, 30,  800, 300}, {20, 5, 900, 200},   // pitch 0 = level: the head
        {-20, 5, 900, 200}, {0, 0, 700, 300},    // can't look below it
        {18, 0,  1000, 150}, {-18, 0, 1000, 150},
        {18, 0,  1000, 150}, {-18, 0, 1000, 150},
        {0, 0,   600, 500},
    };

    for (const auto& s : kSequence) {
        state.servo_speed_override.store(s.speed, std::memory_order_relaxed);
        pose(s.yaw, s.pitch);
        vTaskDelay(pdMS_TO_TICKS(s.hold_ms));
    }

    state.servo_speed_override.store(0, std::memory_order_relaxed);
    pose(orig_yaw, orig_pitch);
    state.led_mode.store(orig_led, std::memory_order_relaxed);
    state.led_color.store(orig_color, std::memory_order_relaxed);
}

// Hello greeting: wave head, show happy expression, say hello.
void hello(SharedState& state)
{
    const auto orig_expr = state.expression.load(std::memory_order_relaxed);
    state.expression.store(static_cast<int>(avatar::Expression::Happy),
                           std::memory_order_relaxed);
    state.set_balloon_text("Hello! Nice to meet you!", 3000);

    if (head::allowed(head::Source::Choreo)) {
        const float orig_yaw = head::yaw(), orig_pitch = head::pitch();
        state.servo_speed_override.store(700, std::memory_order_relaxed);
        for (int i = 0; i < 3; ++i) {
            pose(-20.0f, orig_pitch);
            vTaskDelay(pdMS_TO_TICKS(200));
            pose(20.0f, orig_pitch);
            vTaskDelay(pdMS_TO_TICKS(200));
        }
        pose(orig_yaw, orig_pitch); // back where it was (a locked head stays locked)
        state.servo_speed_override.store(0, std::memory_order_relaxed);
    }

    vTaskDelay(pdMS_TO_TICKS(1500));
    state.expression.store(orig_expr, std::memory_order_relaxed);
}

// Attention alert: red heartbeat LEDs + head shake, ~6 s, then restore.
void alert(SharedState& state)
{
    const auto orig_led    = state.led_mode.load(std::memory_order_relaxed);
    const auto orig_color  = state.led_color.load(std::memory_order_relaxed);
    const auto orig_bright = state.led_brightness.load(std::memory_order_relaxed);

    state.led_color.store(0x00FF2010u /*alarm red*/, std::memory_order_relaxed);
    state.led_brightness.store(120, std::memory_order_relaxed);
    state.led_mode.store(7 /*heartbeat*/, std::memory_order_relaxed);

    if (head::allowed(head::Source::Choreo)) {
        const float orig_yaw = head::yaw(), orig_pitch = head::pitch();
        state.servo_speed_override.store(900, std::memory_order_relaxed);
        for (int i = 0; i < 4; ++i) {
            pose(-15.0f, orig_pitch);
            vTaskDelay(pdMS_TO_TICKS(250));
            pose(15.0f, orig_pitch);
            vTaskDelay(pdMS_TO_TICKS(250));
        }
        pose(orig_yaw, orig_pitch);
        state.servo_speed_override.store(0, std::memory_order_relaxed);
        vTaskDelay(pdMS_TO_TICKS(4000));
    } else {
        vTaskDelay(pdMS_TO_TICKS(6000));
    }

    state.led_mode.store(orig_led, std::memory_order_relaxed);
    state.led_color.store(orig_color, std::memory_order_relaxed);
    state.led_brightness.store(orig_bright, std::memory_order_relaxed);
}

bool dance_async(SharedState& state) { return spawn(dance, state); }
bool hello_async(SharedState& state) { return spawn(hello, state); }
bool alert_async(SharedState& state) { return spawn(alert, state); }

} // namespace stackchan::app::actions
