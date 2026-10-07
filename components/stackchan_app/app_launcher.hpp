// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "avatar/canvas.hpp"
#include "shared_state.hpp"

// On-device app launcher: a horizontal swipe on the avatar opens a grid of app
// cards (4 x 3, all on one page; more apps page with a swipe); tapping a card
// runs its action and closes the launcher.
//
//   - register_app(): called once at boot (app_main) for each app. Actions
//     run on the task that drives touch (demo_loop) — keep them short; long
//     choreographies go through actions::*_async.
//   - handle_tap() / handle_swipe(): called from the task that runs
//     M5.update() (demo_loop). Taps fire on release so a flick never also
//     counts as a tap.
//   - active() / draw(): same contract as screens — the render task draws
//     the launcher instead of the avatar while active, presenting only when
//     draw() returns true.
namespace stackchan::app::launcher {

struct AppDef {
    const char* label;    // card title, e.g. "QR Scan"
    const char* subtitle; // one-line description under the title
    std::uint16_t color;  // RGB565 accent for the card header strip
    std::function<void()> action;
    // Optional live line shown instead of the subtitle ("7:00 AM", "On 60%").
    // Called from the render task while the launcher is up: no I/O, no waits.
    std::function<std::string()> status = {};
    // Icon for themes that show icons (ui_theme art): "server", "glance",
    // "head", "leds", "settings".
    const char* icon = "";
};

// A shortcut besides the apps (Aqua's desktop icons, Luna's start-menu
// places): same action rules as an app. Skins show the first two or three.
struct PlaceDef {
    const char* id;    // "problems"
    const char* label; // "Problems"
    const char* icon;  // art name, like AppDef::icon
    std::function<void()> action;
};

void init(SharedState& state);
void register_app(AppDef def);
void register_place(PlaceDef def);

// Opens an app or place by its icon / id or its label, any case ("leds",
// "Server"). For the assistant and the remote API; false if none matches.
bool open_id(const std::string& id);
// The registered apps' ids (AppDef::icon), for the assistant's open_app.
std::vector<std::string> app_ids();
// Each app's id and card title, in launcher order (the NFC cards app's list).
struct AppInfo {
    std::string id, label;
};
std::vector<AppInfo> apps();

bool active();
void open();
// A horizontal swipe on the face, by where it started: the left half opens
// the apps; the right half goes back to what you were doing (the player if
// something is playing, else the last app you opened, else the apps).
void open_by_swipe(int start_x);
void close();

// dir: +1 = next page (swipe left), -1 = previous page (swipe right).
void handle_swipe(int dir);
void handle_tap(int x, int y);

bool draw(avatar::RichCanvas& canvas);

} // namespace stackchan::app::launcher
