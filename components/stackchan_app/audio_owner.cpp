// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "audio_owner.hpp"

#include <M5Unified.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace stackchan::app::audio_owner {

namespace {
constexpr const char* kTag = "audio-owner";
}

void acquire(SharedState& state, std::uint32_t timeout_ms)
{
    state.audio_hold.fetch_add(1, std::memory_order_relaxed);
    for (std::uint32_t waited = 0; waited < timeout_ms; waited += 20) {
        if (state.audio_released.load(std::memory_order_relaxed)) return;
        // No live session (no API key, still waiting for Wi-Fi, failed
        // connect): nothing is using the mic, the bus is ours already.
        const auto st = state.conversation_status.load(std::memory_order_relaxed);
        if (st == ConvStatus::Disabled || st == ConvStatus::WaitingWifi || st == ConvStatus::Error) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    // Mid-reconnect the conversation task can't answer; make sure the mic is
    // off ourselves. It checks audio_hold before touching I2S again.
    ESP_LOGW(kTag, "conversation did not release I2S in %u ms; forcing mic off",
             static_cast<unsigned>(timeout_ms));
    M5.Mic.end();
}

void release(SharedState& state)
{
    if (state.audio_hold.fetch_sub(1, std::memory_order_relaxed) <= 0) {
        state.audio_hold.store(0, std::memory_order_relaxed); // unbalanced release
    }
}

} // namespace stackchan::app::audio_owner
