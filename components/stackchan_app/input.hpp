// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

#include "shared_state.hpp"

// Where a finger on the LCD goes. One router for the real touch (poll(), from
// demo_loop) and the remote API's tap / swipe, so a remote test does exactly
// what a finger does.
//
//   - A screen is up (the launcher is one): a rightward swipe from the left
//     edge is Back; everything else goes to the top screen (live drags, taps,
//     swipes).
//   - The face: a horizontal swipe anywhere opens the launcher; a tap only
//     does something on a drawn target (the gear: quick settings; Luna's
//     start button; the tier's strip and chip), or stops a
//     reply while the assistant is speaking ("TAP TO STOP").
namespace stackchan::app::input {

void init(SharedState& state);

// demo_loop, after M5.update(): reads M5.Touch and routes it.
void poll(std::uint32_t now_ms);

// Whole gestures (the remote API). (x0, y0) is where the finger came down.
void tap(int x, int y);
void swipe(int x0, int y0, int dx, int dy);

} // namespace stackchan::app::input
