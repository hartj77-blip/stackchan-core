// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "bluetooth.hpp"

#include <atomic>

#include <config_service/config_service.hpp>
#include <esp_log.h>

#include "task_util.hpp"
#include "wifi_sta.hpp"

namespace stackchan::app::bluetooth {

namespace {

constexpr const char* kTag = "bluetooth";
constexpr std::uint32_t kNoWifiAfterMs = 30'000;  // boot → Bluetooth if still offline
constexpr std::uint32_t kNoWifiMinutes = 10;
constexpr std::uint32_t kIdleGraceMs = 60'000;    // after a phone disconnects

// -1 = nothing pending; 0 = off; n = on for n minutes. Written by request().
std::atomic<std::int32_t> g_pending{-1};
std::uint32_t g_off_at_ms = 0; // tick-only
bool g_wifi_seen = false;      // tick-only
bool g_auto_done = false;      // tick-only: the boot "no Wi-Fi" check ran
std::atomic<bool> g_forever{false};  // the Settings switch: no idle timeout
std::atomic<bool> g_want_on{false};  // last request, for on() before tick runs

} // namespace

void request(std::uint32_t minutes)
{
    g_forever.store(minutes == kForever);
    g_want_on.store(minutes != 0);
    g_pending.store(static_cast<std::int32_t>(minutes), std::memory_order_relaxed);
}

bool on()
{
    return g_want_on.load() || stackchan::config::ble_enabled();
}

bool connected()
{
    return stackchan::config::ble_enabled() && stackchan::config::ble_connected();
}

void tick(std::uint32_t now_ms)
{
    namespace cfg = stackchan::config;

    if (wifi_is_connected()) g_wifi_seen = true;
    if (!g_auto_done && now_ms >= kNoWifiAfterMs) {
        g_auto_done = true;
        if (!g_wifi_seen) {
            ESP_LOGW(kTag, "no Wi-Fi 30 s after boot: turning Bluetooth on for setup");
            request(kNoWifiMinutes);
        }
    }

    const std::int32_t want = g_pending.exchange(-1, std::memory_order_relaxed);
    if (want == 0) {
        g_forever.store(false);
        cfg::ble_stop();
        heap_checkpoint("bluetooth off");
    } else if (want > 0) {
        if (!g_forever.load()) g_off_at_ms = now_ms + static_cast<std::uint32_t>(want) * 60'000;
        if (!cfg::ble_enabled()) {
            if (auto r = cfg::ble_start(); !r) {
                ESP_LOGE(kTag, "Bluetooth start failed: %d", static_cast<int>(r.error()));
            }
            heap_checkpoint("bluetooth on");
        }
    }

    if (!cfg::ble_enabled()) {
        if (want < 0 && !g_forever.load()) g_want_on.store(false); // timed out earlier
        return;
    }
    if (g_forever.load()) return; // stays on until switched off
    if (cfg::ble_connected()) {
        // Never cut off a phone mid-setup; count down again once it leaves.
        if (g_off_at_ms < now_ms + kIdleGraceMs) g_off_at_ms = now_ms + kIdleGraceMs;
    } else if (static_cast<std::int32_t>(now_ms - g_off_at_ms) >= 0) {
        ESP_LOGI(kTag, "Bluetooth idle: switching off");
        g_want_on.store(false);
        cfg::ble_stop();
        heap_checkpoint("bluetooth off");
    }
}

} // namespace stackchan::app::bluetooth
