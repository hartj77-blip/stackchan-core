// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include "shared_state.hpp"

// Quick settings, opened from the top-right corner of the face.
namespace stackchan::app::quick_panel {

// A tap on the face in this corner opens the panel.
constexpr int kCornerW = 64, kCornerH = 64;

void init(SharedState& state);
void open();

} // namespace stackchan::app::quick_panel
