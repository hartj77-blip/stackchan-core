// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

#include "shared_state.hpp"

// Borrow the I2S bus (speaker) from the conversation task. Mic and speaker
// share I2S1 and the conversation normally keeps the mic streaming, so a
// app that wants to make sound must take the bus first.
namespace stackchan::app::audio_owner {

// Asks the conversation to pause and waits (up to timeout_ms) for it to let
// go. Returns once the bus is free; M5.Speaker is NOT begun — the caller does
// that. Holds nest: every acquire() needs a matching release().
void acquire(SharedState& state, std::uint32_t timeout_ms = 2000);
void release(SharedState& state);

} // namespace stackchan::app::audio_owner
