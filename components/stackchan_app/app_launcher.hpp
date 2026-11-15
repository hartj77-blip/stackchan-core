// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "avatar/canvas.hpp"
#include "shared_state.hpp"

// On-device app launcher: a horizontal swipe on the face opens it; the skin
// lays the apps out (a card grid, a Dock, a start menu, a list) and a swipe
// pages. It is a screen at the bottom of the stack: an app opened from it
// sits on top, so the app's Back returns here and Close goes to the face.
// It closes itself after 30 s untouched or when the assistant answers.
//
//   - register_app(): called once at boot (app_main) for each app. Actions
//     run on the task that drives touch (demo_loop); keep them short; long
//     choreographies go through actions::*_async. An action that opens no
//     screen leaves the face showing.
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
    // What open_id / the assistant / NFC cards call it; empty = the icon's
    // name. Give one when two apps share an icon ("videos", "player").
    const char* id = "";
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
// "Server"), from the face (whatever was open closes first). For the
// assistant, NFC cards and the remote API; false if none matches.
bool open_id(const std::string& id);
// The registered apps' ids (AppDef::icon), for the assistant's open_app.
std::vector<std::string> app_ids();
// Each app's id and card title, in launcher order (the NFC cards app's list).
struct AppInfo {
    std::string id, label;
};
std::vector<AppInfo> apps();

// Is the launcher the top screen?
bool active();
// From the face: closes whatever is open, then shows the launcher.
void open();
void close();

} // namespace stackchan::app::launcher
