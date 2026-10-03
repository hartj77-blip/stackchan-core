// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <functional>
#include <optional>
#include <string>

#include "shared_state.hpp"

// Settings: a screen of pages made from rows (switch, choice, slider,
// buttons, link, info). A new setting is one Row in settings_screen.cpp's
// page table, not new drawing or hit-test code. Everything here is live and
// saved at once; nothing needs a reboot.
//
// The quick panel (top-right corner of the face) shares the setters below.
namespace stackchan::app::settings {

enum class Section { Home, Assistant, Head, Connections, Display, Sound, About };

void init(SharedState& state);
// demo_loop: runs the saves handed to save_later().
void tick(std::uint32_t now_ms);
void open(Section s = Section::Home);

// Shared with the quick panel. Each applies at once and saves to NVS; call
// from demo_loop or the httpd task (internal-RAM stacks).
void set_ai(bool on);
void set_speak(bool on);
// Google Search grounding; applies from the next Gemini session.
void set_web_search(bool on);
// Listen gate: true = the mic always streams; false = only after a pat.
void set_listen_always(bool on);
// A pat: open the listen gate. False when the AI is off or always listening.
bool request_listen();
void set_bluetooth(bool on);
// 0..255. `save` false while a slider is still moving.
void set_day_backlight(int level, bool save);
int day_backlight(); // 0..255
std::string assistant_status(); // "Listening", "Off", ...

// Run `save` on demo_loop's next tick. NVS writes assert on a PSRAM stack
// (the assistant's tools, the hub worker, the conversation task): those
// change the live value themselves and hand the write here.
void save_later(std::function<void()> save);

// For the assistant (any task): apply now, saved via save_later.
// Brightness is the daytime level in percent; sleep_min one of 0 (never),
// 1, 2, 5, 10, 30.
std::string set_display(std::optional<int> brightness_pct, std::optional<int> sleep_min);
void set_voice_volume(int level); // 0..255

} // namespace stackchan::app::settings
