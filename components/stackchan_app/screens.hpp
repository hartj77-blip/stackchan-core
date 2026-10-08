// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "avatar/canvas.hpp"
#include "ui_theme/theme.hpp"

// Full-screen apps (settings, LEDs, head, ...) and the launcher. One stack:
// the top screen owns the display and the LCD touch. Popping the last screen
// returns to the face.
//
// Navigation is the same everywhere (input.hpp routes the finger):
//   - Back (header top-left, shown when has_below() or the screen has a level
//     of its own to go back to; or a rightward swipe from the left edge) runs
//     back(): the top screen's on_back(), else it pops.
//   - Close (header top-right) is close_all(): always the face.
//   - An idle screen (idle_close_ms) pops itself; the one below starts its
//     own timer.
//
//   - draw(): called from the render task every frame while the screen is on
//     top. Repaint only when something changed and return whether it drew, so
//     the caller presents only then (same contract as the launcher).
//   - on_tap() / on_swipe() / on_head_touch(): called from demo_loop (the task
//     that runs M5.update()). Keep them short — no network I/O here.
//
// Both entry points run under one recursive mutex, so a screen never sees a
// touch while it's halfway through a draw and needs no locking of its own for
// state that only those two touch.
namespace stackchan::app::screens {

class Screen {
public:
    virtual ~Screen() = default;

    virtual bool draw(avatar::RichCanvas& cv, std::uint32_t now_ms) = 0;
    virtual void on_tap(int /*x*/, int /*y*/) {}
    // dx / dy: finger travel on release (dx < 0 = swipe left, dy < 0 = swipe up).
    virtual void on_swipe(int /*dx*/, int /*dy*/) {}
    // Wants the Si12T head sensor forwarded (polled only while this is true).
    virtual bool wants_head_touch() const { return false; }
    virtual void on_head_touch() {}
    // Called when the screen becomes / stops being the top of the stack.
    virtual void on_show() {}
    virtual void on_hide() {}
    // Step aside (close) when the assistant starts answering, so the face is
    // visible for the reply: the ambient clock, a paused player.
    virtual bool yields_to_assistant() const { return false; }
    // Also step aside while it's only listening (a pat opened the mic): just
    // the night clock. A paused player stays put so the user keeps their place.
    virtual bool yields_to_listening() const { return false; }
    // When it yields, close every screen (not just this one) so the face,
    // not whatever is below, shows the reply. Called just before.
    virtual bool yield_closes_all() const { return false; }
    virtual void on_yield() {}

    // Live touch (sliders, the head pad): if wants_drag() is true for the
    // touch-down point, the screen gets on_press, then on_drag while the
    // finger moves (~30 ms apart), then on_release, and no tap / swipe for
    // that gesture. Anywhere else, taps and swipes arrive as usual.
    virtual bool wants_drag(int /*x*/, int /*y*/) const { return false; }
    virtual void on_press(int /*x*/, int /*y*/) {}
    virtual void on_drag(int /*x*/, int /*y*/) {}
    virtual void on_release(int /*x*/, int /*y*/) {}
    // A touch wants_drag() didn't take can still become a drag once it moves
    // (the player's volume / brightness slides, where a tap must stay a tap):
    // claims_drag() sees the start point and the travel so far, and on true
    // the gesture carries on as on_press(start), on_drag..., on_release.
    virtual bool claims_drag(int /*x0*/, int /*y0*/, int /*dx*/, int /*dy*/) const { return false; }
    // Pop this screen after this long with no touch (the one below then gets
    // its own full time); 0 = never. Settings-style screens use it so nothing
    // is left open; ambient ones (player, clock) don't.
    virtual std::uint32_t idle_close_ms() const { return 0; }

    // Back (the header's "<" or an edge swipe): go back one level inside the
    // screen (a folder, a sub-page, a sheet) and return true, or return
    // false and the stack pops it.
    virtual bool on_back() { return false; }
    void mark_dirty() { dirty_.store(true, std::memory_order_relaxed); }

protected:
    // Consume the dirty flag (true once after mark_dirty / on_show).
    bool take_dirty() { return dirty_.exchange(false, std::memory_order_relaxed); }

private:
    std::atomic<bool> dirty_{true};
};

// Screens are long-lived singletons owned by their modules; the stack only
// holds pointers. Pushing a screen already on the stack moves it to the top.
void push(Screen& s);
void pop();             // remove the top screen
void remove(Screen& s); // remove wherever it is
void close_all();
// Back one level: the top screen's on_back(), else pop it.
void back();
bool active();
// How many screens are open (0 = the face). For the remote API's status.
int depth();
bool is_top(const Screen& s);
// Is another screen under this one? Such a screen shows "<" back to it; the
// close button always means close_all (back to the face).
bool has_below(const Screen& s);
// Does this screen show Back? Same as has_below(); a screen with levels of
// its own ORs in its own state.
inline bool show_back(const Screen& s) { return has_below(s); }

// Render-task entry: draws the top screen. Returns whether it repainted.
bool draw(avatar::RichCanvas& cv, std::uint32_t now_ms);

// A screen that repainted only part of the frame (video) can say so from
// inside draw(); the render task then pushes just that rectangle.
void set_present_rect(int x, int y, int w, int h);
// Render task: the rectangle set during the last draw(), if any.
bool take_present_rect(int& x, int& y, int& w, int& h);

// demo_loop entry points; each is a no-op when no screen is active.
void handle_tap(int x, int y);
void handle_swipe(int dx, int dy);
// A rightward swipe that starts this close to the left edge is Back on every
// screen (input.cpp checks it before the screen sees the swipe).
constexpr int kEdgeBackW = 24;
// Returns whether the top screen took the gesture as a drag.
bool handle_press(int x, int y);
void handle_drag(int x, int y);
void handle_release(int x, int y);
// Finger down and moving, no drag yet: offer it to claims_drag(). Returns
// whether the top screen took it (it's then a drag like handle_press's).
bool handle_move(int x0, int y0, int x, int y);
bool wants_head_touch();
void handle_head_touch();
// Closes the top screen if it yields to the assistant. Returns whether it did.
bool yield_to_assistant();
// Same, for a screen that yields to a listening assistant (yields_to_listening).
bool yield_to_listening();

// ---- shared look -----------------------------------------------------------
// Every app screen uses the same header: [back] title [action] [close],
// drawn by the theme. kBarH / kContentY are the Default theme's; lay content
// out from content_y() (the current theme's) where it can move.
constexpr int kW = 320;
constexpr int kH = 240;
constexpr int kBarH = 40;
constexpr int kContentY = kBarH + 4;
constexpr int kCloseW = 56;
constexpr int kBackW = 56;
constexpr int kActionW = 92;
constexpr int kActionX = kW - kCloseW - kActionW - 6;

struct Header {
    const char* title = "";
    bool back = false;              // sub-pages: "<" on the left
    bool close = true;
    const char* action = nullptr;   // one labelled button left of close
    ui::Level action_level = ui::Level::Unknown; // the themes colour the action by this (Crit: destructive)
    const char* icon = nullptr;     // the app's icon (Luna's title bar), as AppView::icon
};
// A colour / font for screens that predate themes: the skin's token, or the
// Default literal they always used (so Default looks exactly as before).
inline std::uint16_t tc(avatar::RichCanvas& cv, ui::Ink ink, std::uint16_t dflt)
{
    return ui::theme() == ui::ThemeId::Default ? dflt : ui::c565(cv, ui::skin().ink(ink));
}
inline const lgfx::IFont* tf(ui::Font f, const lgfx::IFont* dflt)
{
    return ui::theme() == ui::ThemeId::Default ? dflt : ui::skin().font(f);
}

// Where content starts under the current theme's header (Default: kContentY).
// Screens with a fixed layout may keep kContentY; the header just sits higher.
inline int content_y() { return ui::skin().content_y(); }
void draw_header(avatar::RichCanvas& cv, const Header& h);
void draw_header(avatar::RichCanvas& cv, const char* title, bool with_close = true);
// Where the last header drew Back / Close / the action (at least 44 px for a
// finger; false when it wasn't drawn).
bool hit_close(int x, int y);
bool hit_back(int x, int y);
bool hit_header_action(int x, int y);
bool hit(int x, int y, int rx, int ry, int rw, int rh);
// Word-wrap `text` to `max_w` px in the canvas's current font, at most
// `max_lines` (the last one gets "..." if it had to be cut).
std::vector<std::string> wrap(avatar::RichCanvas& cv, const std::string& text, int max_w, std::size_t max_lines);

void draw_button(avatar::RichCanvas& cv, int x, int y, int w, int h, const char* label,
                 std::uint16_t bg, const lgfx::IFont* font = nullptr);
// A thick diagonal-cross / chevron, drawn (the fonts' "x" and "<" are thin).
void draw_cross(avatar::RichCanvas& cv, int cx, int cy, int r, std::uint16_t color);
void draw_chevron(avatar::RichCanvas& cv, int cx, int cy, int r, int dir /* -1 left, +1 right */, std::uint16_t color);

// On/off switch. 56 x 30.
constexpr int kSwitchW = 56, kSwitchH = 30;
void draw_switch(avatar::RichCanvas& cv, int x, int y, bool on);

// Horizontal slider: frac 0..1 filled; `label` centred on it (may be null).
// Pair with wants_drag() over its rect and slider_frac() in on_press/on_drag.
void draw_slider(avatar::RichCanvas& cv, int x, int y, int w, int h, float frac, std::uint16_t fill,
                 const char* label = nullptr);
float slider_frac(int touch_x, int x, int w);

// Segmented choice ("Off | Random | Locked"). hit_segment: index or -1.
void draw_segmented(avatar::RichCanvas& cv, int x, int y, int w, int h, const char* const* labels, int n,
                    int selected, std::uint16_t on_bg);
int hit_segment(int tx, int ty, int x, int y, int w, int h, int n);

} // namespace stackchan::app::screens
