// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include "shared_state.hpp"

// The Head app (see head.hpp for the modes).
namespace stackchan::app::head_ui {

void init(SharedState& state);
void open();

} // namespace stackchan::app::head_ui
