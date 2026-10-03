// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <string>
#include <vector>

#include "shared_state.hpp"

// The back LED ring's menu: pick a pattern, a colour and the brightness.
// Changes apply at once and are saved (same NVS slot as the web settings).
namespace stackchan::app::led_ui {

void init(SharedState& state);
void open();

// For the assistant and cards (any task): change the ring live; the NVS
// write goes through settings::save_later. Empty / negative = leave as is.
// effect: one of effect_names() (the tier's own effect or alive, solid,
// breathe, wave, chase, sparkle, rainbow, police, off);
// rgb 0xRRGGBB (a colour of its own); theme: a palette name (Fire, Ocean...);
// liveliness: calm, normal, expressive. Returns an error, or empty.
std::string apply(const std::string& effect, long rgb, int brightness_pct, const std::string& theme,
                  const std::string& liveliness);
// The effects the LEDs app offers, lowercase, in its order.
std::vector<std::string> effect_names();
std::string describe(); // "Wave, 60%, theme Ocean, liveliness normal"

} // namespace stackchan::app::led_ui
