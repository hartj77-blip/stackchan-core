// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "input.hpp"

#include <M5Unified.h>

#include <algorithm>
#include <cstdlib>

#include "app_launcher.hpp"
#include "hud.hpp"
#include "life.hpp"
#include "quick_panel.hpp"
#include "screens.hpp"
#include "tier.hpp"

namespace stackchan::app::input {

namespace {

SharedState* g_state = nullptr;

// Under this much travel a touch is a tap (at the touch-down point); more is
// a swipe. M5Unified calls anything over 8 px a drag and anything held over
// 500 ms a hold, and neither counts as a click, so wobbly or slow taps were
// dropped: we classify on release ourselves.
constexpr int kSwipeMin = 40;

bool mid_reply()
{
    return g_state->conversation_active.load(std::memory_order_relaxed) &&
           !g_state->conversation_idle.load(std::memory_order_relaxed);
}

// A rightward swipe from the left edge: Back, whatever the screen.
bool edge_back(int x0, int dx, int dy)
{
    return x0 < screens::kEdgeBackW && dx > 0 && std::abs(dx) > std::abs(dy);
}

void face_tap(int x, int y)
{
    if (hud::quick_hit(x, y)) {
        quick_panel::open();
    } else if (hud::admin_hit(x, y)) {
        hud::end_admin(); // the countdown chip: give admin rights back now
    } else if (hud::start_hit(x, y)) {
        launcher::open(); // the theme's start button
    } else if (hud::strip_hit(x, y) && !mid_reply()) {
        // The strip under the face: the tier's (Roombot: the player or the
        // forecast; Server Bot: the dashboards).
        if (const auto& t = tier::get(); t.strip_tap != nullptr) t.strip_tap();
    } else if (mid_reply()) {
        // Voice input is paused for the whole turn, so a tap on the face is
        // how the user interrupts ("TAP TO STOP"); the conversation task
        // consumes this during playback.
        g_state->barge_in_request.store(true, std::memory_order_relaxed);
    }
}

} // namespace

void init(SharedState& state)
{
    g_state = &state;
}

void tap(int x, int y)
{
    if (screens::active()) screens::handle_tap(x, y);
    else face_tap(x, y);
}

void swipe(int x0, int /*y0*/, int dx, int dy)
{
    if (screens::active()) {
        if (edge_back(x0, dx, dy)) screens::back();
        else screens::handle_swipe(dx, dy);
    } else if (std::abs(dx) > std::abs(dy)) {
        launcher::open(); // either direction, anywhere on the face
    }
}

void poll(std::uint32_t now_ms)
{
    const auto td = M5.Touch.getDetail();
    const bool released = td.wasReleased();
    if (td.wasPressed()) life::note(life::Event::Touch);

    // A screen can take a gesture as a live drag (sliders, the head pad):
    // press / move / release instead of tap / swipe. Not from the left edge,
    // which is Back's.
    static bool dragging = false;
    static std::uint32_t last_drag_ms = 0;
    static int last_x = -1, last_y = -1;
    auto start_drag = [&](int x, int y) {
        dragging = true;
        last_x = x;
        last_y = y;
        last_drag_ms = now_ms;
    };
    if (td.wasPressed() && screens::active() && td.x >= screens::kEdgeBackW && screens::handle_press(td.x, td.y)) {
        start_drag(td.x, td.y);
    }
    if (dragging) {
        if (released) {
            screens::handle_release(td.x, td.y);
            dragging = false;
        } else if (td.isPressed() && now_ms - last_drag_ms >= 30 && (td.x != last_x || td.y != last_y)) {
            screens::handle_drag(td.x, td.y);
            last_x = td.x;
            last_y = td.y;
            last_drag_ms = now_ms;
        }
        return;
    }
    // A moving finger the screen claims as a drag (the player's slides),
    // unless it's heading right from the left edge.
    if (td.isPressed() && !released && screens::active() &&
        !edge_back(td.base_x, td.x - td.base_x, td.y - td.base_y) &&
        screens::handle_move(td.base_x, td.base_y, td.x, td.y)) {
        start_drag(td.x, td.y);
        return;
    }
    if (!released) return;
    const int dx = td.distanceX(), dy = td.distanceY();
    if (std::max(std::abs(dx), std::abs(dy)) >= kSwipeMin) swipe(td.base_x, td.base_y, dx, dy);
    else tap(td.base_x, td.base_y);
}

} // namespace stackchan::app::input
