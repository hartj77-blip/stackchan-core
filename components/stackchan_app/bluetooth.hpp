// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

// On-demand Bluetooth. BLE costs ~68 KB of internal RAM, and it's only for
// phone setup (Wi-Fi, keys) — the web settings page covers everything else.
// So it's off unless asked for, or Wi-Fi hasn't come up 30 s after boot, and
// it switches itself off after a while with no phone connected.
namespace stackchan::app::bluetooth {

// Ask for Bluetooth for `minutes` (from any task; the switch happens on the
// next tick). 0 = off now. kForever = on until switched off (the Settings
// switch); it still starts off after a reboot.
constexpr std::uint32_t kForever = 0x7FFFFFFF;
void request(std::uint32_t minutes);

// For the Settings switch: on (or switching on), and a phone connected.
bool on();
bool connected();

// Drive the state machine. Call from demo_loop (main task: internal-RAM
// stack, which NimBLE bring-up/teardown needs).
void tick(std::uint32_t now_ms);

} // namespace stackchan::app::bluetooth
