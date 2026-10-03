// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <string>

// The last ~24 KB of ESP_LOG output, kept in PSRAM so the log can be read
// over Wi-Fi (GET /api/<tier>/log) when no USB cable is on the robot. Lines
// still go to the serial port as before.
namespace stackchan::app::log_ring {

void init();          // first thing at boot
std::string text();   // oldest first

} // namespace stackchan::app::log_ring
