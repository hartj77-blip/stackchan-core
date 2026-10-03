// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

#include "avatar/canvas_m5gfx.hpp"
#include "shared_state.hpp"

namespace stackchan::app::hud {

// Ambient assistant HUD composited over the avatar face each frame (called by
// the render task after the battery gauge, before end_frame):
//
//   - Status chip (top-center): coloured dot + short label mirroring
//     SharedState::conversation_status, so "is it listening?" is answerable
//     at a glance without opening the settings UI. Hidden while the
//     conversation feature is Disabled to keep the idle face clean.
//   - Clock (top-right): HH:MM once SNTP has synced. Doubles as a visible
//     landmark for the otherwise-invisible tap-to-open-settings corner.
//   - Stats strip (bottom-center) and countdown chip: whatever the firmware
//     tier fills in (tier::Hooks::hud; Server Bot: the server's health,
//     CPU %, hottest temperature, fullest disk, the admin window). A tap on
//     the strip runs tier::Hooks::strip_tap.
//   - Boot hint (bottom-center, first ~12 s): teaches the two hidden
//     gestures (swipe → app launcher, top-right tap → settings). Suppressed
//     while a balloon is showing and never returns after it times out.
//
// On narrow panels (< 200 px, e.g. AtomS3R) only the status dot is drawn.
void draw(avatar::RichCanvas& canvas, SharedState& state, std::uint32_t now_ms);

// Is (x, y) on the stats strip as last drawn? (demo_loop, for face taps.)
bool strip_hit(int x, int y);
// The theme's start button / tray on the face (Luna's taskbar), if drawn.
bool start_hit(int x, int y);
bool tray_hit(int x, int y);
// The tier's countdown chip, if drawn and tier::Hooks::chip_active();
// end_admin() runs tier::Hooks::chip_tap (Server Bot: give admin rights back).
bool admin_hit(int x, int y);
void end_admin();

} // namespace stackchan::app::hud
