// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "quick_panel.hpp"

#include <algorithm>
#include <cstdio>

#include "bluetooth.hpp"
#include "head.hpp"
#include "screens.hpp"
#include "ui_theme/theme.hpp"
#include "settings_screen.hpp"

// The top-right corner of the face opens this: the switches people flip
// day to day, on one screen, plus a way into everything else.
namespace stackchan::app::quick_panel {

namespace {

using screens::hit;
using screens::kContentY;
using screens::kW;

SharedState* g_state = nullptr;

class QuickPanel final : public screens::Screen {
public:
    std::uint32_t idle_close_ms() const override { return 30000; }

    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        // Bluetooth / head state settle a moment after a tap: poll a little.
        if (!take_dirty() && now - last_ms_ < 700) return false;
        last_ms_ = now;
        ui::skin().background(cv);
        screens::draw_header(cv, screens::Header{.title = "Quick settings", .back = screens::has_below(*this), .icon = "settings"});

        const Tile tiles[] = {
            {"AI", g_state->voice_enabled.load()},
            {"Speak", g_state->speak_replies.load()},
            {"Listen", g_state->listen_always.load()},
            {"Bluetooth", bluetooth::on()},
        };
        for (int i = 0; i < kTiles; ++i) {
            const int x = tile_x(i);
            const bool on = tiles[i].on;
            // Listen: on = always, off = only after a pat.
            const char* sub = i == 2 ? (on ? "Always" : "On pat") : (on ? "On" : "Off");
            if (ui::theme() != ui::ThemeId::Default) {
                ui::TileSpec t;
                t.label = tiles[i].label;
                t.sub = sub;
                t.selected = on;
                ui::skin().tile(cv, ui::Rect{x, kTileY, kTileW, kTileH}, t);
                continue;
            }
            cv.fillRoundRect(x, kTileY, kTileW, kTileH, 10, on ? screens::tc(cv, ui::Ink::Accent, cv.color565(50, 120, 200)) : screens::tc(cv, ui::Ink::Surface2, cv.color565(40, 44, 54)));
            cv.setFont(screens::tf(ui::Font::Bold, &fonts::FreeSansBold9pt7b));
            cv.setTextSize(1);
            if (cv.textWidth(tiles[i].label) > kTileW - 6) cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
            cv.setTextDatum(lgfx::textdatum_t::middle_center);
            cv.setTextColor(screens::tc(cv, ui::Ink::Text, cv.color565(245, 245, 250)));
            cv.drawString(tiles[i].label, x + kTileW / 2, kTileY + 20);
            cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
            cv.setTextColor(on ? screens::tc(cv, ui::Ink::OnAccent, cv.color565(210, 230, 255)) : screens::tc(cv, ui::Ink::Dim, cv.color565(140, 145, 158)));
            cv.drawString(sub, x + kTileW / 2, kTileY + 40);
        }

        // Head mode.
        cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
        cv.setTextDatum(lgfx::textdatum_t::middle_left);
        cv.setTextColor(screens::tc(cv, ui::Ink::Text, cv.color565(200, 205, 215)));
        cv.drawString("Head", 10, kHeadY + kCtlH / 2);
        static const char* const kModes[] = {"Off", "Random", "Locked"};
        screens::draw_segmented(cv, kCtlX, kHeadY, kCtlW, kCtlH, kModes, 3, static_cast<int>(head::mode()),
                                screens::tc(cv, ui::Ink::Accent, cv.color565(50, 120, 200)));

        // Screen brightness.
        cv.setTextDatum(lgfx::textdatum_t::middle_left);
        cv.setTextColor(screens::tc(cv, ui::Ink::Text, cv.color565(200, 205, 215)));
        cv.drawString("Screen", 10, kBrightY + kCtlH / 2);
        const int pct = g_state->day_backlight.load() * 100 / 255;
        char label[8];
        std::snprintf(label, sizeof(label), "%d%%", pct);
        screens::draw_slider(cv, kCtlX, kBrightY, kCtlW, kCtlH, pct / 100.0f, screens::tc(cv, ui::Ink::Accent, cv.color565(90, 140, 220)), label);

        screens::draw_button(cv, 6, kAllY, kW - 12, kAllH, "All settings", screens::tc(cv, ui::Ink::Surface2, cv.color565(55, 60, 75)),
                             &fonts::FreeSansBold9pt7b);
        ui::skin().finish(cv);
        return true;
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (screens::has_below(*this) && screens::hit_back(x, y)) {
            screens::remove(*this);
            return;
        }
        for (int i = 0; i < kTiles; ++i) {
            if (!hit(x, y, tile_x(i) - 2, kTileY - 2, kTileW + 4, kTileH + 4)) continue;
            if (i == 0) settings::set_ai(!g_state->voice_enabled.load());
            else if (i == 1) settings::set_speak(!g_state->speak_replies.load());
            else if (i == 2) settings::set_listen_always(!g_state->listen_always.load());
            else settings::set_bluetooth(!bluetooth::on());
            mark_dirty();
            return;
        }
        if (const int m = screens::hit_segment(x, y, kCtlX, kHeadY, kCtlW, kCtlH, 3); m >= 0) {
            head::set_mode(static_cast<head::Mode>(m));
            mark_dirty();
            return;
        }
        if (hit(x, y, 6, kAllY - 4, kW - 12, kAllH + 8)) {
            screens::remove(*this);
            settings::open();
        }
    }

    bool wants_drag(int x, int y) const override { return hit(x, y, kCtlX - 6, kBrightY - 4, kCtlW + 12, kCtlH + 8); }
    void on_press(int x, int y) override { on_drag(x, y); }
    void on_drag(int x, int) override
    {
        settings::set_day_backlight(level_at(x), false);
        mark_dirty();
    }
    void on_release(int x, int) override
    {
        settings::set_day_backlight(level_at(x), true);
        mark_dirty();
    }

private:
    struct Tile {
        const char* label;
        bool on;
    };
    static constexpr int kTiles = 4;
    static constexpr int kTileY = kContentY, kTileH = 54, kTileW = (kW - 6 * (kTiles + 1)) / kTiles;
    static constexpr int kCtlX = 70, kCtlW = kW - 6 - kCtlX, kCtlH = 36;
    static constexpr int kHeadY = kTileY + kTileH + 8, kBrightY = kHeadY + kCtlH + 8;
    static constexpr int kAllY = kBrightY + kCtlH + 8, kAllH = 236 - kAllY;

    static int tile_x(int i) { return 6 + i * (kTileW + 6); }
    static int level_at(int x)
    {
        return std::clamp(static_cast<int>(screens::slider_frac(x, kCtlX, kCtlW) * 255.0f), 8, 255);
    }

    std::uint32_t last_ms_ = 0;
};

QuickPanel g_panel;

} // namespace

void init(SharedState& state)
{
    g_state = &state;
}

void open()
{
    screens::push(g_panel);
}

} // namespace stackchan::app::quick_panel
