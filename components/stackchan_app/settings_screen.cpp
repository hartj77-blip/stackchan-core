// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "senses.hpp"
#include "settings_screen.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <config_service/config_service.hpp>
#include <config_service/config_store.hpp>
#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_timer.h>

#include "bluetooth.hpp"
#include "head.hpp"
#include "head_screen.hpp"
#include "screens.hpp"
#include "ui_theme/theme.hpp"
#include "wifi_sta.hpp"

namespace stackchan::app::settings {

namespace {

using screens::hit;
using screens::kH;
using screens::kW;

SharedState* g_state = nullptr;
std::string g_ssid, g_host;
bool g_has_mcp_token = false;

std::uint32_t now_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

std::string current_ip()
{
    esp_netif_t* nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t info{};
    if (nif != nullptr && esp_netif_get_ip_info(nif, &info) == ESP_OK && info.ip.addr != 0) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), IPSTR, IP2STR(&info.ip));
        return buf;
    }
    return "Not connected";
}

std::string fmt(const char* f, int a, int b = 0)
{
    char buf[48];
    std::snprintf(buf, sizeof(buf), f, a, b);
    return buf;
}

// ---- pages -------------------------------------------------------------------

Page g_home, g_assistant, g_head, g_calibrate, g_connections, g_display, g_sound, g_about;

constexpr std::array<std::uint8_t, 6> kSleepMinutes{0, 1, 2, 5, 10, 30}; // Display > Screen sleep

ServoLimits g_stage; // calibration in progress

void build_pages()
{
    // Assistant
    g_assistant.title = "Assistant";
    g_assistant.rows = {
        toggle("AI assistant", [] { return g_state->voice_enabled.load(); }, set_ai,
               [] { return std::string{"Talk to Stack-chan (Gemini)"}; }),
        toggle("Speak replies", [] { return g_state->speak_replies.load(); }, set_speak,
               [] { return std::string{g_state->speak_replies.load() ? "Answers out loud" : "Answers as text only"}; }),
        toggle("Always listening", [] { return g_state->listen_always.load(); }, set_listen_always,
               [] { return std::string{g_state->listen_always.load() ? "Hears the room all the time"
                                                                     : "Pat my head, then talk"}; }),
        toggle("Live web answers", [] { return g_state->web_search.load(); }, set_web_search,
               [] { return std::string{g_state->web_search.load() ? "News, scores, facts via Google" : "Built-in knowledge only"}; }),
        info("Status", [] {
            return assistant_status() + ", " +
                   fmt("%d reconnects", static_cast<int>(g_state->conversation_reconnects.load()));
        }),
    };

    // Head
    g_head.title = "Head";
    g_head.rows = {
        Row{Row::Kind::Choice, "Movement", {}, [] { return static_cast<int>(head::mode()); },
            [](int m) { head::set_mode(static_cast<head::Mode>(m)); }, {"Off", "Random", "Locked"}, nullptr},
        action("Head control", [] { head_ui::open(); },
               [] { return std::string{"Point it, or pick up / down / left / right"}; }),
        link("Calibrate range", &g_calibrate, [] { return std::string{"Set centre and limits by hand"}; }),
        toggle("Reactions", [] { return senses::motion_reactions(); },
               [](bool on) {
                   senses::set_motion_reactions(on);
                   save_cfg([on](auto& c) { c.motion_reactions = on; });
               },
               [] { return std::string{"Faces when picked up, shaken or tipped over"}; }),
    };

    // Calibrate: the head goes limp (range mode) so it can be moved by hand.
    g_calibrate.title = "Calibrate";
    g_calibrate.refresh_ms = 150;
    g_calibrate.idle_close_ms = 180000;
    g_calibrate.range_mode = true;
    g_calibrate.on_enter = [] { g_stage = head::limits(); };
    auto axis_line = [](bool yaw) {
        return [yaw] {
            if (!head::ready()) return std::string{"Turn the head on first (Head > Movement)"};
            const int raw = yaw ? g_state->servo_yaw_raw.load() : g_state->servo_pitch_raw.load();
            const int zero = yaw ? g_stage.yaw_zero : g_stage.pitch_zero;
            const int lo = yaw ? g_stage.yaw_min_deg : g_stage.pitch_min_deg;
            const int hi = yaw ? g_stage.yaw_max_deg : g_stage.pitch_max_deg;
            char buf[64];
            if (raw < 0) std::snprintf(buf, sizeof(buf), "now --, range %d to %d", lo, hi);
            else std::snprintf(buf, sizeof(buf), "now %+d, range %d to %d", (raw - zero) * 5 / 16, lo, hi);
            return std::string{buf};
        };
    };
    auto capture = [](bool yaw) {
        return [yaw](int which) {
            const int raw = yaw ? g_state->servo_yaw_raw.load() : g_state->servo_pitch_raw.load();
            if (raw < 0) return;
            std::uint16_t& zero = yaw ? g_stage.yaw_zero : g_stage.pitch_zero;
            int& lo = yaw ? g_stage.yaw_min_deg : g_stage.pitch_min_deg;
            int& hi = yaw ? g_stage.yaw_max_deg : g_stage.pitch_max_deg;
            const float d = (raw - zero) * 5.0f / 16.0f;
            const int deg = static_cast<int>(d >= 0 ? d + 0.5f : d - 0.5f);
            if (which == 0) zero = static_cast<std::uint16_t>(raw);
            else if (which == 1) lo = deg;
            else hi = deg;
            if (lo > hi) std::swap(lo, hi);
        };
    };
    g_calibrate.rows = {
        info("Yaw (turn)", axis_line(true)),
        Row{Row::Kind::Buttons, "", {}, {}, capture(true), {"Centre", "Min", "Max"}, nullptr},
        info("Pitch (nod)", axis_line(false)),
        Row{Row::Kind::Buttons, "", {}, {}, capture(false), {"Centre", "Min", "Max"}, nullptr},
        action("Save range", [] { head::set_limits(g_stage); },
               [] { return std::string{"Applies at once"}; }),
        action("Use full range", [] {
            // M5's full range, keeping this unit's centre and measured floor.
            g_stage.yaw_min_deg = kYawHardMinDeg;
            g_stage.yaw_max_deg = kYawHardMaxDeg;
            g_stage.pitch_max_deg = kPitchHardMaxDeg;
            head::set_limits(g_stage);
        }, [] { return std::string{"Turn and look up as far as it goes"}; }),
    };

    // Connections
    g_connections.title = "Connections";
    g_connections.rows = {
        info("Wi-Fi", [] { return (g_ssid.empty() ? std::string{"Not set"} : g_ssid) +
                                  (wifi_is_connected() ? "" : " (offline)"); }),
        info("Address", [] { return current_ip(); }),
        toggle("Bluetooth", [] { return bluetooth::on(); }, set_bluetooth, [] {
            if (bluetooth::connected()) return std::string{"Phone connected"};
            return std::string{bluetooth::on() ? "On until you turn it off" : "Phone setup; uses memory"};
        }),
        info("Name", [] { return g_host; }),
    };

    // Display
    g_display.title = "Display";
    g_display.rows = {
        // UI theme: every screen, the launcher, the HUD and the face colours.
        pick("Theme", {"Default", "Aqua", "Luna", "Terminal"}, [] { return static_cast<int>(ui::theme()); },
             [](int v) {
                 ui::set_theme(static_cast<ui::ThemeId>(v));
                 save_cfg([v](auto& c) { c.ui_theme = static_cast<std::uint8_t>(v); });
             }),
        slider("Brightness", [] { return pct_of(g_state->day_backlight.load()); },
               [](int pct) { set_day_backlight(level_of(std::max(pct, 3)), false); },
               [](int pct) { set_day_backlight(level_of(std::max(pct, 3)), true); }),
        toggle("Auto brightness", [] { return senses::auto_brightness(); },
               [](bool on) {
                   senses::set_auto_brightness(on);
                   save_cfg([on](auto& c) { c.auto_brightness = on; });
               },
               [] {
                   const auto r = senses::reading();
                   if (!r.light_ok) return std::string{"No light sensor found"};
                   return fmt("Follows the room light (%d lux now)", r.lux);
               }),
        // Screen sleep: the backlight goes off after this long without a
        // touch; any touch (eaten, not a tap), pet or voice lights it again.
        // An alert from the desk lights it too.
        pick("Screen sleep", {"Never", "1 min", "2 min", "5 min", "10 min", "30 min"},
             [] {
                 const int m = g_state->screen_sleep_min.load();
                 for (std::size_t i = 0; i < kSleepMinutes.size(); ++i) {
                     if (kSleepMinutes[i] == m) return static_cast<int>(i);
                 }
                 return 0;
             },
             [](int i) {
                 const std::uint8_t m = kSleepMinutes[static_cast<std::size_t>(std::clamp(i, 0, 5))];
                 g_state->screen_sleep_min.store(m);
                 save_cfg([m](auto& c) { c.screen_sleep_min = m; });
             }),
        toggle("Battery gauge", [] { return g_state->battery_gauge_enabled.load(); },
               [](bool on) {
                   g_state->battery_gauge_enabled.store(on);
                   save_cfg([on](auto& c) { c.battery_gauge_enabled = on; });
               }),
        Row{Row::Kind::Choice, "Hours", {}, [] { return g_state->clock_24h.load() ? 1 : 0; },
            [](int v) {
                g_state->clock_24h.store(v != 0);
                save_cfg([v](auto& c) { c.clock_24h = v != 0; });
            },
            {"12 h", "24 h"}, nullptr},
    };

    // Sound: the speaker is shared, so each user of it has its own level.
    g_sound.title = "Sound";
    g_sound.rows = {
        slider("Assistant", [] { return pct_of(g_state->voice_volume.load()); },
               [](int pct) { g_state->voice_volume.store(static_cast<std::uint8_t>(level_of(pct))); },
               [](int pct) { save_cfg([pct](auto& c) { c.voice_volume = static_cast<std::uint8_t>(level_of(pct)); }); }),
    };

    // About
    g_about.title = "About";
    g_about.rows = {
        info("Battery", [] {
            const int pct = g_state->battery_pct.load(), mv = g_state->battery_mv.load();
            return pct < 0 ? std::string{"Unknown"} : fmt("%d%%, %d mV", pct, mv);
        }),
        info("Firmware", [] {
            const esp_app_desc_t* app = esp_app_get_description();
            return std::string{app != nullptr ? app->version : "?"};
        }),
        info("Up for", [] {
            const std::uint32_t s = now_ms() / 1000;
            return s >= 3600 ? fmt("%dh %02dm", static_cast<int>(s / 3600), static_cast<int>(s / 60 % 60))
                             : fmt("%dm %02ds", static_cast<int>(s / 60), static_cast<int>(s % 60));
        }),
        info("Free memory", [] {
            return fmt("%d KB internal, %d KB PSRAM",
                       static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                       static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        }),
        info("Remote API", [] { return std::string{g_has_mcp_token ? "Token set" : "No token"}; }),
    };

    // Home: one tile per page, each with its state at a glance.
    g_home.title = "Settings";
    g_home.tiles = true;
    g_home.rows = {
        link("Assistant", &g_assistant, [] {
            if (!g_state->voice_enabled.load()) return std::string{"Off"};
            return std::string{g_state->speak_replies.load() ? "On, speaks" : "On, text only"};
        }),
        link("Head", &g_head, [] { return std::string{head::mode_name(head::mode())}; }),
        link("Connections", &g_connections, [] {
            return std::string{wifi_is_connected() ? "Wi-Fi on" : "No Wi-Fi"} + (bluetooth::on() ? ", BT on" : "");
        }),
        link("Display", &g_display, [] { return fmt("Brightness %d%%", pct_of(g_state->day_backlight.load())); }),
        link("Sound", &g_sound, [] {
            return fmt("Voice %d%%", pct_of(g_state->voice_volume.load()));
        }),
        link("About", &g_about, [] {
            const esp_app_desc_t* app = esp_app_get_description();
            return std::string{app != nullptr ? app->version : ""};
        }),
    };
}

// ---- the screens ---------------------------------------------------------------
//
// Each page is its own screen on the stack, so Back (the header or an edge
// swipe) is the stack's: a sub-page goes back to the page it came from, the
// home page to whatever opened Settings (the launcher, an app), and Close
// always to the face.

// Not the Default theme: colours come from the skin (Default keeps its own).
bool themed() { return ui::theme() != ui::ThemeId::Default; }

// A Pick row's choices, as big tiles; a tap picks and goes back.
class ChooserScreen final : public screens::Screen {
public:
    void show(Row& r)
    {
        row_ = &r;
        screens::push(*this);
        mark_dirty();
    }
    std::uint32_t idle_close_ms() const override { return 30000; }

    bool draw(avatar::RichCanvas& cv, std::uint32_t) override
    {
        if (!take_dirty() || row_ == nullptr) return false;
        ui::skin().background(cv);
        screens::draw_header(cv, screens::Header{.title = row_->label.c_str(), .back = true, .icon = "settings"});
        const int cur = row_->get();
        for (std::size_t i = 0; i < row_->options.size(); ++i) {
            ui::TileSpec t;
            t.label = row_->options[i];
            t.selected = static_cast<int>(i) == cur;
            t.tint = {50, 120, 200};
            t.tinted = t.selected;
            ui::skin().tile(cv, rect(i), t);
        }
        ui::skin().finish(cv);
        return true;
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (screens::hit_back(x, y)) {
            screens::back();
            return;
        }
        for (std::size_t i = 0; row_ != nullptr && i < row_->options.size(); ++i) {
            if (!rect(i).hit(x, y, 2)) continue;
            row_->set(static_cast<int>(i));
            screens::back();
            return;
        }
    }

private:
    // Two columns, rows sharing the height under the header.
    ui::Rect rect(std::size_t i) const
    {
        const int n = static_cast<int>(row_->options.size());
        const int rows = (n + 1) / 2;
        const int top = screens::content_y() + 2;
        const int h = std::min(64, (kH - 6 - top) / std::max(1, rows) - 6);
        const int w = (kW - 18) / 2;
        return {6 + static_cast<int>(i % 2) * (w + 6), top + static_cast<int>(i / 2) * (h + 6), w, h};
    }

    Row* row_ = nullptr;
};

ChooserScreen g_chooser;

class PageScreen final : public screens::Screen {
public:
    explicit PageScreen(Page& p) : page_(p) {}
    Page& page() { return page_; }

    void open()
    {
        scroll_ = 0;
        if (page_.on_enter) page_.on_enter();
        screens::push(*this);
        mark_dirty();
    }

    // Range mode (a limp head) only while the calibration page is on screen.
    void on_hide() override { g_state->servo_range_mode.store(false); }
    void on_show() override { g_state->servo_range_mode.store(page_.range_mode); }

    std::uint32_t idle_close_ms() const override { return page_.idle_close_ms; }

    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override;

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (screens::show_back(*this) && screens::hit_back(x, y)) {
            screens::back();
            return;
        }
        if (y < top()) return;
        if (page_.tiles) {
            for (std::size_t i = 0; i < page_.rows.size(); ++i) {
                if (tile_rect(i).hit(x, y)) {
                    activate(page_.rows[i], i, x, y);
                    return;
                }
            }
            return;
        }
        const int idx = scroll_ + (y - top()) / kRowH;
        if (idx < 0 || idx >= static_cast<int>(page_.rows.size())) return;
        activate(page_.rows[static_cast<std::size_t>(idx)], static_cast<std::size_t>(idx), x, y);
    }

    void on_swipe(int dx, int dy) override
    {
        const int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        if (ady <= adx) return;
        scroll_ += dy < 0 ? 2 : -2;
        mark_dirty();
    }

    // Sliders drag.
    bool wants_drag(int x, int y) const override
    {
        const Row* r = row_at(y);
        return r != nullptr && r->kind == Row::Kind::Slider && x >= kCtrlX - 8;
    }
    void on_press(int x, int y) override
    {
        drag_row_ = const_cast<Row*>(row_at(y));
        on_drag(x, y);
    }
    void on_drag(int x, int) override
    {
        if (drag_row_ == nullptr) return;
        drag_row_->set(static_cast<int>(screens::slider_frac(x, kCtrlX, kCtrlW) * 100.0f + 0.5f));
        mark_dirty();
    }
    void on_release(int x, int) override
    {
        if (drag_row_ != nullptr) {
            const int v = static_cast<int>(screens::slider_frac(x, kCtrlX, kCtrlW) * 100.0f + 0.5f);
            drag_row_->set(v);
            if (drag_row_->commit) drag_row_->commit(v);
        }
        drag_row_ = nullptr;
        mark_dirty();
    }

private:
    // 44 px rows: four whole ones and part of a fifth, so a cut-off row
    // shows there is more to scroll to.
    static constexpr int kRowH = 44;
    static constexpr int kCtrlX = 146, kCtrlW = kW - 12 - kCtrlX; // right-hand control column
    static constexpr int kTileW = 151, kTileH = 60;
    static constexpr std::size_t kMaxVisible = 6;

    static int top() { return screens::content_y(); }
    static int whole_rows() { return (kH - top()) / kRowH; }

    static ui::Rect tile_rect(std::size_t i)
    {
        return {6 + static_cast<int>(i % 2) * (kTileW + 6), top() + static_cast<int>(i / 2) * (kTileH + 4), kTileW,
                kTileH};
    }

    const Row* row_at(int y) const
    {
        if (page_.tiles || y < top()) return nullptr;
        const int idx = scroll_ + (y - top()) / kRowH;
        return idx >= 0 && idx < static_cast<int>(page_.rows.size()) ? &page_.rows[static_cast<std::size_t>(idx)] : nullptr;
    }

    void activate(Row& r, std::size_t idx, int x, int y)
    {
        switch (r.kind) {
        case Row::Kind::Toggle: r.set(r.get() ? 0 : 1); break;
        case Row::Kind::Choice: {
            const std::size_t slot = idx - static_cast<std::size_t>(scroll_);
            if (slot >= kMaxVisible || seg_w_[slot] == 0) return;
            const int row_y = top() + static_cast<int>(slot) * kRowH;
            const int i = screens::hit_segment(x, y, seg_x_[slot], row_y + 7, seg_w_[slot], kRowH - 14,
                                               static_cast<int>(r.options.size()));
            if (i >= 0) r.set(i);
            break;
        }
        case Row::Kind::Pick: g_chooser.show(r); return;
        case Row::Kind::Buttons: {
            const int n = static_cast<int>(r.options.size());
            const int i = std::clamp((x - 6) * n / (kW - 12), 0, n - 1);
            r.set(i);
            break;
        }
        case Row::Kind::Link:
            if (r.link != nullptr) {
                open_page(*r.link);
                return;
            }
            if (r.set) r.set(0);
            break;
        default: return;
        }
        mark_dirty();
    }

    void draw_tile(avatar::RichCanvas& cv, const Row& r, std::size_t i);
    void draw_row(avatar::RichCanvas& cv, const Row& r, int y, std::size_t slot);

    Page& page_;
    int scroll_ = 0;
    std::uint32_t last_ms_ = 0;
    Row* drag_row_ = nullptr;
    // Where each visible Choice row's segmented control went (it is sized
    // from its labels), for the tap.
    int seg_x_[kMaxVisible] = {}, seg_w_[kMaxVisible] = {};
};

bool PageScreen::draw(avatar::RichCanvas& cv, std::uint32_t now)
{
    if (!take_dirty() && (page_.refresh_ms == 0 || now - last_ms_ < page_.refresh_ms)) return false;
    last_ms_ = now;

    ui::skin().background(cv);
    screens::Header hdr;
    hdr.title = page_.title.c_str();
    hdr.icon = "settings";
    hdr.back = screens::show_back(*this);
    screens::draw_header(cv, hdr);

    if (page_.tiles) {
        for (std::size_t i = 0; i < page_.rows.size(); ++i) draw_tile(cv, page_.rows[i], i);
        ui::skin().finish(cv);
        return true;
    }
    const int n = static_cast<int>(page_.rows.size());
    scroll_ = std::clamp(scroll_, 0, std::max(0, n - whole_rows()));
    std::fill(std::begin(seg_w_), std::end(seg_w_), 0);
    cv.setClipRect(0, top(), kW, kH - top());
    for (std::size_t slot = 0; slot < kMaxVisible && scroll_ + static_cast<int>(slot) < n; ++slot) {
        const int y = top() + static_cast<int>(slot) * kRowH;
        if (y >= kH) break;
        draw_row(cv, page_.rows[static_cast<std::size_t>(scroll_) + slot], y, slot);
        cv.setClipRect(0, top(), kW, kH - top());
    }
    cv.clearClipRect();
    if (n > whole_rows()) { // scroll bar: swipe up for more
        const int track = kH - top() - 4;
        const int th = std::max(16, track * whole_rows() / n);
        const int ty = top() + (track - th) * scroll_ / std::max(1, n - whole_rows());
        cv.fillRoundRect(kW - 4, ty, 4, th, 2,
                         themed() ? ui::c565(cv, ui::skin().ink(ui::Ink::Border)) : cv.color565(120, 125, 140));
    }
    ui::skin().finish(cv);
    return true;
}

void PageScreen::draw_tile(avatar::RichCanvas& cv, const Row& r, std::size_t i)
{
    const ui::Rect t = tile_rect(i);
    const ui::Skin& sk = ui::skin();
    sk.card(cv, t.x, t.y, t.w, t.h, ui::Level::Unknown);
    cv.setFont(sk.font(ui::Font::Bold));
    cv.setTextSize(1);
    cv.setTextDatum(lgfx::textdatum_t::middle_left);
    cv.setTextColor(themed() ? ui::c565(cv, sk.ink(ui::Ink::Text)) : cv.color565(240, 240, 245));
    cv.drawString(r.label.c_str(), t.x + 12, t.y + 20);
    if (r.sub) {
        cv.setFont(sk.font(ui::Font::Body));
        cv.setTextColor(themed() ? ui::c565(cv, sk.ink(ui::Ink::Dim)) : cv.color565(150, 175, 220));
        cv.drawString(ui::fit(cv, r.sub(), t.w - 20).c_str(), t.x + 12, t.y + 42);
    }
    screens::draw_chevron(cv, t.x + t.w - 14, t.y + 20, 5, +1,
                          themed() ? ui::c565(cv, sk.ink(ui::Ink::Dim)) : cv.color565(120, 125, 140));
}

void PageScreen::draw_row(avatar::RichCanvas& cv, const Row& r, int y, std::size_t slot)
{
    const ui::Skin& sk = ui::skin();
    const auto fg = themed() ? ui::c565(cv, sk.ink(ui::Ink::Text)) : cv.color565(240, 240, 245);
    const auto dim = themed() ? ui::c565(cv, sk.ink(ui::Ink::Dim)) : cv.color565(150, 155, 170);
    if (r.kind != Row::Kind::Buttons) sk.row(cv, 6, y + 2, kW - 12, kRowH - 4, 0);
    cv.setFont(sk.font(ui::Font::Body));
    cv.setTextSize(1);
    cv.setTextDatum(lgfx::textdatum_t::middle_left);

    // A segmented control is as wide as its labels need (at least the
    // control column); the row label gets what is left.
    int ctrl_x = kCtrlX;
    if (r.kind == Row::Kind::Choice) {
        int need = 0;
        for (const char* o : r.options) need = std::max(need, ui::text_w(cv, o) + 18);
        need *= static_cast<int>(r.options.size());
        ctrl_x = std::clamp(kW - 12 - need, 16 + ui::text_w(cv, r.label) + 10, kCtrlX);
    }
    const int ctrl_w = kW - 12 - ctrl_x;

    // Label (and second line) on the left, cut with ".." short of the control
    // (a Pick row's value sits at the right, before its chevron).
    int label_w = (r.kind == Row::Kind::Choice || r.kind == Row::Kind::Slider ? ctrl_x
                   : r.kind == Row::Kind::Toggle                          ? kW - 90
                                                                          : kW - 44) - 22;
    if (r.kind == Row::Kind::Pick) {
        const int v = r.get();
        if (v >= 0 && v < static_cast<int>(r.options.size())) {
            label_w = kW - 40 - ui::text_w(cv, r.options[static_cast<std::size_t>(v)]) - 12 - 16;
        }
    }
    const std::string sub = r.sub ? r.sub() : std::string{};
    const bool two_lines = !sub.empty();
    if (r.kind != Row::Kind::Buttons) {
        cv.setTextColor(fg);
        cv.drawString(ui::fit(cv, r.label, label_w).c_str(), 16, two_lines ? y + 14 : y + kRowH / 2);
        if (two_lines) {
            cv.setTextColor(dim);
            cv.drawString(ui::fit(cv, sub, r.kind == Row::Kind::Info ? kW - 32 : label_w).c_str(), 16, y + 31);
        }
    }

    switch (r.kind) {
    case Row::Kind::Toggle:
        screens::draw_switch(cv, kW - 16 - screens::kSwitchW, y + (kRowH - screens::kSwitchH) / 2, r.get() != 0);
        break;
    case Row::Kind::Choice: {
        std::vector<const char*> opts = r.options;
        screens::draw_segmented(cv, ctrl_x, y + 7, ctrl_w, kRowH - 14, opts.data(), static_cast<int>(opts.size()),
                                r.get(), cv.color565(50, 120, 200));
        if (slot < kMaxVisible) {
            seg_x_[slot] = ctrl_x;
            seg_w_[slot] = ctrl_w;
        }
        break;
    }
    case Row::Kind::Slider: {
        const int v = r.get();
        char pct[8];
        std::snprintf(pct, sizeof(pct), "%d%%", v);
        screens::draw_slider(cv, kCtrlX, y + 8, kCtrlW, kRowH - 16, v / 100.0f, cv.color565(90, 140, 220), pct);
        break;
    }
    case Row::Kind::Buttons: {
        const int n = static_cast<int>(r.options.size());
        const int w = (kW - 12 - (n - 1) * 6) / n;
        for (int i = 0; i < n; ++i) {
            screens::draw_button(cv, 6 + i * (w + 6), y + 4, w, kRowH - 8, r.options[static_cast<std::size_t>(i)],
                                 cv.color565(60, 90, 150));
        }
        break;
    }
    case Row::Kind::Pick: {
        // The current value on the right, then a chevron: it opens a chooser.
        const int v = r.get();
        const char* val = v >= 0 && v < static_cast<int>(r.options.size()) ? r.options[static_cast<std::size_t>(v)] : "";
        cv.setTextColor(dim);
        cv.setTextDatum(lgfx::textdatum_t::middle_right);
        cv.drawString(val, kW - 40, y + kRowH / 2);
        screens::draw_chevron(cv, kW - 26, y + kRowH / 2, 6, +1, dim);
        break;
    }
    case Row::Kind::Link:
        screens::draw_chevron(cv, kW - 26, y + kRowH / 2, 6, +1, dim);
        break;
    case Row::Kind::Info: break;
    }
}

// One screen per page, made the first time it opens (pages live for good).
std::mutex g_screens_mu;
std::vector<std::unique_ptr<PageScreen>> g_screens; // g_screens_mu

PageScreen& screen_for(Page& p)
{
    std::lock_guard lock{g_screens_mu};
    for (auto& s : g_screens) {
        if (&s->page() == &p) return *s;
    }
    g_screens.push_back(std::make_unique<PageScreen>(p));
    return *g_screens.back();
}

} // namespace

void init(SharedState& state)
{
    g_state = &state;
    const config::DeviceConfig cfg = config::load();
    g_ssid = cfg.wifi_ssid;
    g_has_mcp_token = !cfg.mcp_api_token.empty();
    std::uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char host[40];
    std::snprintf(host, sizeof(host), "stackchan-%02x%02x%02x.local", mac[3], mac[4], mac[5]);
    g_host = host;
    build_pages();
}

Page& page(Section s)
{
    switch (s) {
    case Section::Home: break;
    case Section::Assistant: return g_assistant;
    case Section::Head: return g_head;
    case Section::Connections: return g_connections;
    case Section::Display: return g_display;
    case Section::Sound: return g_sound;
    case Section::About: return g_about;
    }
    return g_home;
}

Row* find_row(Page& p, const std::string& label)
{
    for (auto& r : p.rows) {
        if (r.label == label) return &r;
    }
    return nullptr;
}

void open(Section s)
{
    screen_for(g_home).open();
    if (s != Section::Home) screen_for(page(s)).open();
}

void open_page(Page& p)
{
    screen_for(p).open();
}

std::mutex g_later_mutex;
std::vector<std::function<void()>> g_later; // g_later_mutex

void save_later(std::function<void()> save)
{
    std::lock_guard lock{g_later_mutex};
    g_later.push_back(std::move(save));
}

void tick(std::uint32_t /*now_ms*/)
{
    {
        std::vector<std::function<void()>> todo;
        {
            std::lock_guard lock{g_later_mutex};
            todo.swap(g_later);
        }
        for (auto& f : todo) f(); // here: demo_loop's internal-RAM stack
    }
}

void set_ai(bool on)
{
    g_state->voice_enabled.store(on);
    save_cfg([on](auto& c) { c.openai_enabled = on; });
}

void set_speak(bool on)
{
    g_state->speak_replies.store(on);
    save_cfg([on](auto& c) { c.speak_replies = on; });
}

void set_web_search(bool on)
{
    g_state->web_search.store(on);
    save_cfg([on](auto& c) { c.web_search = on; });
}

bool request_listen() { return g_state->request_listen(); }

void set_listen_always(bool on)
{
    g_state->listen_always.store(on);
    g_state->listen_until_ms.store(0); // either way, start from a closed window
    save_cfg([on](auto& c) { c.listen_always = on; });
}

void set_bluetooth(bool on)
{
    bluetooth::request(on ? bluetooth::kForever : 0);
}

void set_day_backlight(int level, bool save)
{
    level = std::clamp(level, 8, 255);
    senses::manual_backlight();
    g_state->day_backlight.store(static_cast<std::uint8_t>(level));
    g_state->display_brightness_req.store(level);
    if (save) save_cfg([level](auto& c) { c.day_backlight = static_cast<std::uint8_t>(level); });
}

std::string set_display(std::optional<int> brightness_pct, std::optional<int> sleep_min)
{
    if (sleep_min && std::find(kSleepMinutes.begin(), kSleepMinutes.end(), *sleep_min) == kSleepMinutes.end()) {
        return "screen sleep must be 0 (never), 1, 2, 5, 10 or 30 minutes";
    }
    if (brightness_pct) {
        const int level = std::clamp(*brightness_pct, 3, 100) * 255 / 100;
        set_day_backlight(level, false);
        save_later([level] { save_cfg([level](auto& c) { c.day_backlight = static_cast<std::uint8_t>(level); }); });
    }
    if (sleep_min) {
        const auto m = static_cast<std::uint8_t>(*sleep_min);
        g_state->screen_sleep_min.store(m);
        save_later([m] { save_cfg([m](auto& c) { c.screen_sleep_min = m; }); });
    }
    return {};
}

void set_voice_volume(int level)
{
    const auto v = static_cast<std::uint8_t>(std::clamp(level, 0, 255));
    g_state->voice_volume.store(v);
    save_later([v] { save_cfg([v](auto& c) { c.voice_volume = v; }); });
}

int day_backlight()
{
    return g_state->day_backlight.load();
}

std::string assistant_status()
{
    switch (g_state->conversation_status.load()) {
    case ConvStatus::Disabled: return "Off";
    case ConvStatus::WaitingWifi: return "Waiting for Wi-Fi";
    case ConvStatus::Connecting: return "Connecting";
    case ConvStatus::Listening: return "Listening";
    case ConvStatus::Thinking: return "Thinking";
    case ConvStatus::Speaking: return "Speaking";
    case ConvStatus::Reconnecting: return "Reconnecting";
    case ConvStatus::Error: return "Can't reach Gemini";
    case ConvStatus::Standby: return "Waiting for a pat";
    }
    return "?";
}

} // namespace stackchan::app::settings
