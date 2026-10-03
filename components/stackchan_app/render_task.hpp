// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <vector>

#include <M5GFX.h>

#include "shared_state.hpp"

namespace stackchan::app {

struct RenderTaskArgs {
    M5GFX* display;
    SharedState* state;
};

// Pinned to core 1, 33 ms period.
void start_render_task(RenderTaskArgs& args);

// Copy the current frame (RGB565, byte-swapped as lgfx stores it) into `out`.
// Blocks up to timeout_ms for the render task; false if the canvas isn't
// buffered or the render task didn't answer.
bool capture_screenshot(std::vector<std::uint16_t>& out, int& width, int& height, std::uint32_t timeout_ms = 1000);

} // namespace stackchan::app
