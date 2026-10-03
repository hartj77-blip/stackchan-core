// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "screens.hpp"

#include "app_launcher.hpp"

#include <esp_timer.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <vector>

namespace stackchan::app::screens {

namespace {

std::recursive_mutex g_mutex;
std::vector<Screen*> g_stack;
std::atomic<bool> g_active{false};
Screen* g_drag = nullptr;          // screen that took the current gesture as a drag
std::uint32_t g_last_input_ms = 0; // for idle_close_ms

std::uint32_t now_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}
// The new top may have been covered by another screen, so it always repaints.
void set_top_changed()
{
    g_drag = nullptr; // a gesture never carries over to another screen
    g_last_input_ms = now_ms();
    g_active.store(!g_stack.empty(), std::memory_order_relaxed);
    if (!g_stack.empty()) {
        g_stack.back()->mark_dirty();
        g_stack.back()->on_show();
    }
}

} // namespace

Screen* g_last_root = nullptr; // g_mutex

void push(Screen& s)
{
    std::lock_guard lock{g_mutex};
    if (!g_stack.empty() && g_stack.back() == &s) return;
    if (g_stack.empty() && s.remember()) g_last_root = &s;
    if (!g_stack.empty()) g_stack.back()->on_hide();
    g_stack.erase(std::remove(g_stack.begin(), g_stack.end(), &s), g_stack.end());
    g_stack.push_back(&s);
    set_top_changed();
}

void pop()
{
    std::lock_guard lock{g_mutex};
    if (g_stack.empty()) return;
    g_stack.back()->on_hide();
    g_stack.pop_back();
    set_top_changed();
}

void remove(Screen& s)
{
    std::lock_guard lock{g_mutex};
    if (!g_stack.empty() && g_stack.back() == &s) {
        pop();
        return;
    }
    g_stack.erase(std::remove(g_stack.begin(), g_stack.end(), &s), g_stack.end());
    g_active.store(!g_stack.empty(), std::memory_order_relaxed);
}

bool reopen_last()
{
    Screen* s;
    {
        std::lock_guard lock{g_mutex};
        s = g_last_root;
    }
    if (s == nullptr) return false;
    s->mark_dirty();
    push(*s);
    return true;
}

void close_all()
{
    std::lock_guard lock{g_mutex};
    if (!g_stack.empty()) g_stack.back()->on_hide();
    g_stack.clear();
    set_top_changed();
}

bool active()
{
    return g_active.load(std::memory_order_relaxed);
}

bool is_top(const Screen& s)
{
    std::lock_guard lock{g_mutex};
    return !g_stack.empty() && g_stack.back() == &s;
}

bool has_below(const Screen& s)
{
    std::lock_guard lock{g_mutex};
    const auto it = std::find(g_stack.begin(), g_stack.end(), &s);
    return it != g_stack.end() && it != g_stack.begin();
}

struct Rect {
    int x, y, w, h;
};
std::optional<Rect> g_present; // render task only

bool draw(avatar::RichCanvas& cv, std::uint32_t now_ms)
{
    std::lock_guard lock{g_mutex};
    g_present.reset();
    if (g_stack.empty()) return false;
    if (const std::uint32_t idle = g_stack.back()->idle_close_ms();
        idle != 0 && g_drag == nullptr && now_ms - g_last_input_ms > idle) {
        close_all();
        return false;
    }
    return g_stack.back()->draw(cv, now_ms);
}

void set_present_rect(int x, int y, int w, int h)
{
    g_present = Rect{x, y, w, h};
}

bool take_present_rect(int& x, int& y, int& w, int& h)
{
    if (!g_present) return false;
    x = g_present->x;
    y = g_present->y;
    w = g_present->w;
    h = g_present->h;
    g_present.reset();
    return true;
}

void handle_tap(int x, int y)
{
    {
        std::lock_guard lock{g_mutex};
        g_last_input_ms = now_ms();
        const ui::Rect menu = ui::skin().menu_hit();
        if (g_stack.empty() || !(menu.w > 0 && menu.hit(x, y))) {
            if (!g_stack.empty()) g_stack.back()->on_tap(x, y);
            return;
        }
    }
    // The theme's start button: the launcher replaces the open app.
    close_all();
    launcher::open();
}

void handle_swipe(int dx, int dy)
{
    std::lock_guard lock{g_mutex};
    g_last_input_ms = now_ms();
    if (!g_stack.empty()) g_stack.back()->on_swipe(dx, dy);
}

bool handle_press(int x, int y)
{
    std::lock_guard lock{g_mutex};
    g_last_input_ms = now_ms();
    g_drag = nullptr;
    if (g_stack.empty() || !g_stack.back()->wants_drag(x, y)) return false;
    g_drag = g_stack.back();
    g_drag->on_press(x, y);
    return true;
}

bool handle_move(int x0, int y0, int x, int y)
{
    std::lock_guard lock{g_mutex};
    if (g_drag != nullptr || g_stack.empty() || !g_stack.back()->claims_drag(x0, y0, x - x0, y - y0)) return false;
    g_last_input_ms = now_ms();
    g_drag = g_stack.back();
    g_drag->on_press(x0, y0);
    g_drag->on_drag(x, y);
    return true;
}

void handle_drag(int x, int y)
{
    std::lock_guard lock{g_mutex};
    g_last_input_ms = now_ms();
    if (g_drag != nullptr && !g_stack.empty() && g_stack.back() == g_drag) g_drag->on_drag(x, y);
}

void handle_release(int x, int y)
{
    std::lock_guard lock{g_mutex};
    g_last_input_ms = now_ms();
    Screen* s = g_drag;
    g_drag = nullptr;
    if (s != nullptr && !g_stack.empty() && g_stack.back() == s) s->on_release(x, y);
}

bool wants_head_touch()
{
    std::lock_guard lock{g_mutex};
    return !g_stack.empty() && g_stack.back()->wants_head_touch();
}

void handle_head_touch()
{
    std::lock_guard lock{g_mutex};
    if (!g_stack.empty()) g_stack.back()->on_head_touch();
}

bool yield_to_assistant()
{
    std::lock_guard lock{g_mutex};
    if (g_stack.empty() || !g_stack.back()->yields_to_assistant()) return false;
    Screen* top = g_stack.back();
    top->on_yield();
    if (top->yield_closes_all()) close_all();
    else pop();
    return true;
}

bool yield_to_listening()
{
    std::lock_guard lock{g_mutex};
    if (g_stack.empty() || !g_stack.back()->yields_to_listening()) return false;
    pop();
    return true;
}

// ---- shared look -------------------------------------------------------

namespace {

// A thick line from (x0,y0) to (x1,y1): two triangles (the canvas has no lines).
void thick_line(avatar::RichCanvas& cv, int x0, int y0, int x1, int y1, int t, std::uint16_t c)
{
    const float dx = static_cast<float>(x1 - x0), dy = static_cast<float>(y1 - y0);
    const float len = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
    const int ox = static_cast<int>(std::lround(-dy / len * t / 2)), oy = static_cast<int>(std::lround(dx / len * t / 2));
    cv.fillTriangle(x0 + ox, y0 + oy, x1 + ox, y1 + oy, x1 - ox, y1 - oy, c);
    cv.fillTriangle(x0 + ox, y0 + oy, x1 - ox, y1 - oy, x0 - ox, y0 - oy, c);
}

} // namespace

void draw_cross(avatar::RichCanvas& cv, int cx, int cy, int r, std::uint16_t color)
{
    thick_line(cv, cx - r, cy - r, cx + r, cy + r, 4, color);
    thick_line(cv, cx - r, cy + r, cx + r, cy - r, 4, color);
}

void draw_chevron(avatar::RichCanvas& cv, int cx, int cy, int r, int dir, std::uint16_t color)
{
    const int tip = cx + dir * r / 2, tail = cx - dir * r / 2;
    thick_line(cv, tail, cy - r, tip, cy, 4, color);
    thick_line(cv, tip, cy, tail, cy + r, 4, color);
}

void draw_header(avatar::RichCanvas& cv, const Header& h)
{
    if (ui::theme() != ui::ThemeId::Default) {
        ui::skin().header(cv, ui::HeaderSpec{h.title, h.back, h.close, h.action, h.action_level, h.icon});
        return;
    }
    const auto fg = cv.color565(230, 230, 235);
    cv.fillRect(0, 0, kW, kBarH, cv.color565(32, 36, 46));
    int title_x = 12;
    if (h.back) {
        cv.fillRect(0, 0, kBackW, kBarH, cv.color565(50, 54, 66));
        draw_chevron(cv, kBackW / 2, kBarH / 2, 9, -1, fg);
        title_x = kBackW + 10;
    }
    int title_end = kW - 6;
    if (h.close) {
        cv.fillRect(kW - kCloseW, 0, kCloseW, kBarH, cv.color565(120, 60, 60));
        draw_cross(cv, kW - kCloseW / 2, kBarH / 2, 8, fg);
        title_end = kW - kCloseW - 6;
    }
    if (h.action != nullptr) {
        draw_button(cv, kActionX, 4, kActionW, kBarH - 8, h.action,
                    h.action_bg != 0 ? h.action_bg : cv.color565(50, 130, 200));
        title_end = kActionX - 6;
    }
    if (h.title != nullptr && h.title[0] != '\0') {
        cv.setFont(&fonts::Font4);
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_left);
        cv.setTextColor(fg);
        cv.setClipRect(title_x, 0, std::max(0, title_end - title_x), kBarH);
        cv.drawString(h.title, title_x, kBarH / 2 + 1);
        cv.clearClipRect();
    }
}

void draw_header(avatar::RichCanvas& cv, const char* title, bool with_close)
{
    Header h;
    h.title = title;
    h.close = with_close;
    draw_header(cv, h);
}

bool hit(int x, int y, int rx, int ry, int rw, int rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

bool hit_close(int x, int y)
{
    return ui::skin().close_hit().hit(x, y);
}

bool hit_back(int x, int y)
{
    return ui::skin().back_hit().hit(x, y);
}

bool hit_header_action(int x, int y)
{
    return ui::skin().action_hit().hit(x, y);
}

std::vector<std::string> wrap(avatar::RichCanvas& cv, const std::string& text, int max_w, std::size_t max_lines)
{
    std::vector<std::string> lines;
    std::string line, word;
    auto flush_word = [&] {
        if (word.empty()) return;
        const std::string trial = line.empty() ? word : line + " " + word;
        if (cv.textWidth(trial.c_str()) <= max_w || line.empty()) {
            line = trial;
        } else {
            lines.push_back(line);
            line = word;
        }
        word.clear();
    };
    for (const char c : text) {
        if (c == ' ' || c == '\n') flush_word();
        else word += c;
    }
    flush_word();
    if (!line.empty()) lines.push_back(line);
    if (lines.size() > max_lines) {
        lines.resize(max_lines);
        std::string& last = lines.back();
        while (!last.empty() && cv.textWidth((last + "...").c_str()) > max_w) last.pop_back();
        last += "...";
    }
    return lines;
}

void draw_button(avatar::RichCanvas& cv, int x, int y, int w, int h, const char* label,
                 std::uint16_t bg, const lgfx::IFont* font)
{
    if (ui::theme() != ui::ThemeId::Default) {
        ui::skin().button(cv, x, y, w, h, label, false);
        return;
    }
    cv.fillRoundRect(x, y, w, h, 8, bg);
    cv.setFont(font != nullptr ? font : &fonts::Font2);
    cv.setTextSize(1);
    cv.setTextDatum(lgfx::textdatum_t::middle_center);
    cv.setTextColor(cv.color565(245, 245, 245));
    cv.setClipRect(x + 2, y, std::max(0, w - 4), h);
    cv.drawString(label, x + w / 2, y + h / 2);
    cv.clearClipRect();
}

void draw_switch(avatar::RichCanvas& cv, int x, int y, bool on)
{
    if (ui::theme() != ui::ThemeId::Default) {
        ui::skin().toggle(cv, x, y, on);
        return;
    }
    cv.fillRoundRect(x, y, kSwitchW, kSwitchH, kSwitchH / 2, on ? cv.color565(76, 200, 110) : cv.color565(70, 72, 82));
    const int r = kSwitchH / 2 - 4;
    cv.fillCircle(on ? x + kSwitchW - kSwitchH / 2 : x + kSwitchH / 2, y + kSwitchH / 2, r, cv.color565(245, 245, 245));
}

void draw_slider(avatar::RichCanvas& cv, int x, int y, int w, int h, float frac, std::uint16_t fill,
                 const char* label)
{
    if (ui::theme() != ui::ThemeId::Default) {
        ui::skin().slider(cv, x, y, w, h, frac, label);
        return;
    }
    frac = std::clamp(frac, 0.0f, 1.0f);
    cv.fillRoundRect(x, y, w, h, 8, cv.color565(40, 44, 54));
    const int f = static_cast<int>(frac * static_cast<float>(w));
    if (f > 0) cv.fillRoundRect(x, y, std::max(16, f), h, 8, fill);
    if (label == nullptr) {
        // A handle at the fill edge says "drag me" (a label would collide).
        const int hx = std::clamp(x + f, x + 5, x + w - 5);
        cv.fillRoundRect(hx - 3, y + 5, 6, h - 10, 3, cv.color565(245, 245, 245));
    } else {
        cv.setFont(&fonts::Font4);
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(cv.color565(245, 245, 245));
        cv.drawString(label, x + w / 2, y + h / 2 + 1);
    }
}

float slider_frac(int touch_x, int x, int w)
{
    return std::clamp(static_cast<float>(touch_x - x) / static_cast<float>(std::max(1, w)), 0.0f, 1.0f);
}

void draw_segmented(avatar::RichCanvas& cv, int x, int y, int w, int h, const char* const* labels, int n,
                    int selected, std::uint16_t on_bg)
{
    if (ui::theme() != ui::ThemeId::Default) {
        ui::skin().segmented(cv, x, y, w, h, labels, n, selected);
        return;
    }
    cv.fillRoundRect(x, y, w, h, 10, cv.color565(40, 44, 54));
    const int seg = w / std::max(1, n);
    for (int i = 0; i < n; ++i) {
        const int sx = x + i * seg, sw = i == n - 1 ? w - seg * (n - 1) : seg;
        if (i == selected) cv.fillRoundRect(sx + 3, y + 3, sw - 6, h - 6, 8, on_bg);
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(i == selected ? cv.color565(250, 250, 250) : cv.color565(170, 175, 188));
        cv.drawString(labels[i], sx + sw / 2, y + h / 2);
    }
}

int hit_segment(int tx, int ty, int x, int y, int w, int h, int n)
{
    if (!hit(tx, ty, x, y - 4, w, h + 8)) return -1;
    return std::clamp((tx - x) * n / std::max(1, w), 0, n - 1);
}

} // namespace stackchan::app::screens
