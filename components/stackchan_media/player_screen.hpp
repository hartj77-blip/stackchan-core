// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

#include "screens.hpp"
#include "shared_state.hpp"

// The player screen, shared by every tier: what's playing from any provider
// (the SD card, Roombot's hub), drawn by the theme's skin (Skin::player),
// with More, the volume / details sheets, the full-screen cover and video.
// It can be minimised for audio so music keeps going under the face.
namespace stackchan::app::media_ui {

void open_player(); // the player for whatever is playing (nothing if idle)
// For a browser that started something: screens::push(player_screen()).
screens::Screen& player_screen();
// A tier's tick: after the paused player stepped aside for an answer, reopen
// it once `assistant_done` (not thinking, speaking or pat-listening).
void reopen_after_assistant(bool assistant_done);

// For a tier's tick hook: media a pat paused resumes once the conversation
// is over (not thinking / speaking, the listen gate shut, no pat waiting),
// and the paused player that stepped aside for the answer comes back.
void talk_tick(SharedState& state, std::uint32_t now_ms);

// Since boot: pauses toggled by touching the head, and seeks from dragging
// the progress bar (to tell phantom head touches from stray taps).
std::uint32_t head_pauses();
std::uint32_t bar_seeks();

} // namespace stackchan::app::media_ui
