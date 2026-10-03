// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <functional>
#include <string>

// A colour picker screen: drag on the wheel (hue round it, saturation out
// from the centre) or pick a white. Shared by the LEDs and Lights apps.
namespace stackchan::app::colour_wheel {

// on_pick(rgb 0xRRGGBB, final): called while dragging (final = false, for a
// live preview) and once when the finger lifts or a quick pick is tapped
// (final = true: save / send it).
using Callback = std::function<void(std::uint32_t rgb, bool final)>;
void open(std::string title, std::uint32_t initial, Callback on_pick);

} // namespace stackchan::app::colour_wheel
