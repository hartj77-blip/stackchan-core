// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "conversation_task.hpp"

#include "shared_state.hpp"

namespace stackchan::ui {
struct HudView;
}

// One firmware tier (Gemini, Roombot, Server Bot) on the shared core. The
// core boots the robot (board, audio, settings services, face, head, LEDs,
// Gemini Live, the remote API, the screens and launcher) and calls these
// hooks where a tier adds its own things. Every hook is optional.
//
//   extern "C" void app_main() { stackchan::app::run(my_tier()); }
namespace stackchan::app::tier {

struct Hooks {
    // Short lowercase name: the remote API lives under /api/<name>/*, and
    // Terminal's prompt shows it.
    const char* name = "stackchan";
    // The name in the themes' title bars (Aqua's menu bar, Luna's start menu).
    const char* title = "Stack-chan";
    // Bearer token the remote API asks for; nullptr or "" = the core's
    // CONFIG_STACKCHAN_REMOTE_TOKEN (empty = open to the LAN).
    const char* remote_token = nullptr;
    // The web page may get that token by a tap on Allow on the robot's screen
    // (/api/pair). False where the token opens more than the robot (Server Bot's
    // is its desk's): the page then asks for it to be typed.
    bool pairing = true;

    // After the core's screens are set up and before the launcher's own apps
    // (Head, LEDs, Settings) are registered: init the tier's modules and
    // register its apps, launcher places, assistant tools, LED effect, HUD
    // extras and remote routes. Runs on app_main (internal stack).
    void (*init)(SharedState&) = nullptr;
    // Every demo_loop frame (~30 ms), on demo_loop's internal stack.
    void (*tick)(SharedState&, std::uint32_t now_ms) = nullptr;
    // Quiet hours: lights dim, Aqua goes Graphite. nullptr = night only.
    bool (*quiet)() = nullptr;
    // A tap on the HUD's stats strip (only drawn when hud() fills it).
    void (*strip_tap)() = nullptr;
    // Fills the tier's parts of the face HUD (stats strip, admin chip).
    void (*hud)(ui::HudView&) = nullptr;
    // The HUD's countdown chip (e.g. Server Bot's admin window): is it on,
    // and what a tap on it does.
    bool (*chip_active)() = nullptr;
    void (*chip_tap)() = nullptr;
    // POST /api/<name>/open {app, page}: the tier's own screens. Return
    // false if `app` isn't one (the core then tries its own and the
    // launcher's apps by id).
    bool (*open)(const std::string& app, const std::string& page) = nullptr;

    // ---- what the tier is doing, for the core's own behaviour ----
    // Something is going on (media playing, an alarm ringing): it doesn't
    // fall asleep (inner life).
    bool (*busy)() = nullptr;
    // The tier is driving the backlight (a night clock, a ringing alarm):
    // auto brightness leaves it alone.
    bool (*owns_backlight)() = nullptr;
    // Keep the screen from sleeping (a video playing, the night clock).
    bool (*keep_awake)() = nullptr;
    // A double knock on the body; true = the tier took it (snooze).
    bool (*knock)() = nullptr;
    // The Alive glow goes quieter (watching / listening along).
    bool (*quiet_glow)() = nullptr;
    // A pat opened the listen gate (Roombot: pause the music for the talk).
    void (*listen_opened)() = nullptr;
};

const Hooks& get();

} // namespace stackchan::app::tier

namespace stackchan::app {

// Boots the robot and runs demo_loop forever. Call it from app_main().
[[noreturn]] void run(const tier::Hooks& hooks);

// When the screen was last touched (ms since boot; 0 = not yet), for a
// tier's idle behaviour (Roombot's ambient night clock).
std::uint32_t last_touch_ms();

// The conversation's internal-RAM speaker ring (reserved at boot, before
// RAM fragments). A tier that plays audio while the conversation is paused
// (Roombot's media player, under audio_owner) may borrow it.
const std::array<std::int16_t*, kConversationSegmentBuffers>& speaker_buffers();

} // namespace stackchan::app
