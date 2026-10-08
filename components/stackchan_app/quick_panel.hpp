// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include "shared_state.hpp"

// Quick settings, opened from the button every theme draws at the top right
// of the face (HudHits::quick).
namespace stackchan::app::quick_panel {

void init(SharedState& state);
void open();

} // namespace stackchan::app::quick_panel
