// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "senses.hpp"
#include "settings_screen.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>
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
using screens::kContentY;
using screens::kH;
using screens::kW;

SharedState* g_state = nullptr;
std::string g_ssid, g_host;
bool g_has_mcp_token = false;

std::uint32_t now_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

// Load, change, save: the whole config is one NVS record set.
template <typename F>
void save_cfg(F&& change)
{
    auto cfg = config::store::load();
    change(cfg);
    (void)config::store::save(cfg);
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

// ---- the row model -------------------------------------------------------

struct Page;

struct Row {
    enum class Kind { Toggle, Choice, Slider, Buttons, Link, Info } kind;
    std::string label;
    std::function<std::string()> sub;  // second line (Toggle/Link/Info) or value
    std::function<int()> get;           // Toggle 0/1, Choice index, Slider 0..100
    std::function<void(int)> set;       // Toggle/Choice/Slider value, Buttons index, Link: run
    std::vector<const char*> options;   // Choice / Buttons labels
    Page* link = nullptr;               // Link: open this page (else run set(0))
    std::function<void(int)> commit;    // Slider: on release (save); set() runs live while dragging
};

struct Page {
    std::string title;
    std::vector<Row> rows;
    bool tiles = false;                 // home: rows as 2-column tiles
    std::uint32_t refresh_ms = 1000;    // live values (0 = only on change)
    std::uint32_t idle_close_ms = 60000;
    bool range_mode = false;            // head limp (hand-positioned) while on top
    std::function<void()> on_enter;     // when navigated to
};

Row toggle(std::string label, std::function<bool()> get, std::function<void(bool)> set,
           std::function<std::string()> sub = {})
{
    return Row{Row::Kind::Toggle, std::move(label), std::move(sub), [get] { return get() ? 1 : 0; },
               [set](int v) { set(v != 0); }, {}, nullptr};
}
Row info(std::string label, std::function<std::string()> value)
{
    return Row{Row::Kind::Info, std::move(label), std::move(value), {}, {}, {}, nullptr};
}
Row link(std::string label, Page* page, std::function<std::string()> sub = {})
{
    return Row{Row::Kind::Link, std::move(label), std::move(sub), {}, {}, {}, page};
}
Row action(std::string label, std::function<void()> run, std::function<std::string()> sub = {})
{
    return Row{Row::Kind::Link, std::move(label), std::move(sub), {}, [run](int) { run(); }, {}, nullptr};
}
// Percent slider: set() while the finger moves, commit() once on release.
Row slider(std::string label, std::function<int()> get, std::function<void(int)> set, std::function<void(int)> commit)
{
    Row r{Row::Kind::Slider, std::move(label), {}, std::move(get), std::move(set), {}, nullptr};
    r.commit = std::move(commit);
    return r;
}

// ---- pages -------------------------------------------------------------------

Page g_home, g_assistant, g_head, g_calibrate, g_connections, g_display, g_sound, g_about;

constexpr std::array<std::uint8_t, 6> kSleepMinutes{0, 1, 2, 5, 10, 30}; // Display > Screen sleep

int pct_of(int level) { return (level * 100 + 127) / 255; }
int level_of(int pct) { return std::clamp(pct, 0, 100) * 255 / 100; }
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
        // A tap steps to the next theme (four segments would be too small).
        action(
            "Theme",
            [] {
                const int v = (static_cast<int>(ui::theme()) + 1) % ui::kThemeCount;
                ui::set_theme(static_cast<ui::ThemeId>(v));
                save_cfg([v](auto& c) { c.ui_theme = static_cast<std::uint8_t>(v); });
            },
            [] { return std::string{ui::theme_name(ui::theme())} + " (tap to change)"; }),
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
        // An alert from the desk lights it too. A tap cycles
        // the choices: six segments would be too small to hit.
        action(
            "Screen sleep",
            [] {
                const int m = g_state->screen_sleep_min.load();
                std::size_t i = 0;
                while (i < kSleepMinutes.size() && kSleepMinutes[i] != m) ++i;
                const std::uint8_t next = kSleepMinutes[(i + 1) % kSleepMinutes.size()]; // unknown -> Never
                g_state->screen_sleep_min.store(next);
                save_cfg([next](auto& c) { c.screen_sleep_min = next; });
            },
            [] {
                const int m = g_state->screen_sleep_min.load();
                if (m == 0) return std::string{"Never (tap to change)"};
                return fmt("After %d min idle", m);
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

// ---- the screen ----------------------------------------------------------------

class SettingsScreen final : public screens::Screen {
public:
    // over_app: opened from an app (the clock's gear): back returns to it.
    void show(Page& root, Page* sub, bool over_app = false)
    {
        over_app_ = over_app;
        nav_.clear();
        enter(root);
        if (sub != nullptr) enter(*sub);
        opening_ = true;
        screens::push(*this);
        opening_ = false;
        mark_dirty();
    }

    // Range mode (a limp head) only while the calibration page is actually
    // on screen: covered by another screen or closed, the head holds again.
    void on_hide() override { g_state->servo_range_mode.store(false); }
    void on_show() override
    {
        // Brought back some other way (a right-swipe on the face, or a screen
        // on top closing): never come back limp on the calibration page.
        if (!opening_) {
            while (nav_.size() > 1 && nav_.back()->range_mode) {
                nav_.pop_back();
                scroll_ = 0;
            }
        }
        apply_range_mode();
    }

    std::uint32_t idle_close_ms() const override { return nav_.empty() ? 60000 : nav_.back()->idle_close_ms; }

    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        if (nav_.empty()) return false;
        Page& p = *nav_.back();
        if (!take_dirty() && (p.refresh_ms == 0 || now - last_ms_ < p.refresh_ms)) return false;
        last_ms_ = now;

        ui::skin().background(cv);
        screens::Header hdr;
        hdr.title = p.title.c_str();
        hdr.back = nav_.size() > 1 || over_app_;
        screens::draw_header(cv, hdr);

        if (p.tiles) {
            for (std::size_t i = 0; i < p.rows.size(); ++i) draw_tile(cv, p.rows[i], i);
            return true;
        }
        const int n = static_cast<int>(p.rows.size());
        scroll_ = std::clamp(scroll_, 0, std::max(0, n - kVisible));
        for (int r = 0; r < kVisible && scroll_ + r < n; ++r) {
            draw_row(cv, p.rows[static_cast<std::size_t>(scroll_ + r)], kContentY + r * kRowH);
        }
        if (n > kVisible) { // scroll bar: swipe for more
            const int track = kH - kContentY - 4;
            const int th = std::max(16, track * kVisible / n);
            const int ty = kContentY + (track - th) * scroll_ / std::max(1, n - kVisible);
            cv.fillRoundRect(kW - 3, ty, 3, th, 1, themed() ? ui::c565(cv, ui::skin().ink(ui::Ink::Border)) : cv.color565(120, 125, 140));
        }
        return true;
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (nav_.size() > 1 && screens::hit_back(x, y)) {
            back();
            return;
        }
        if (over_app_ && screens::hit_back(x, y)) {
            screens::remove(*this);
            return;
        }
        if (nav_.empty() || y < kContentY) return;
        Page& p = *nav_.back();
        if (p.tiles) {
            for (std::size_t i = 0; i < p.rows.size(); ++i) {
                int tx, ty;
                tile_origin(i, tx, ty);
                if (hit(x, y, tx, ty, kTileW, kTileH)) {
                    activate(p.rows[i], x, 0);
                    return;
                }
            }
            return;
        }
        const int idx = scroll_ + (y - kContentY) / kRowH;
        if (idx < 0 || idx >= static_cast<int>(p.rows.size())) return;
        activate(p.rows[static_cast<std::size_t>(idx)], x, y);
    }

    void on_swipe(int dx, int dy) override
    {
        const int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        if (ady > adx) {
            scroll_ += dy < 0 ? 2 : -2;
            mark_dirty();
        } else if (dx > 0 && nav_.size() > 1) {
            back(); // swipe right = back, like the face's right swipe
        }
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
    void on_release(int x, int y) override
    {
        if (drag_row_ != nullptr) {
            const int v = static_cast<int>(screens::slider_frac(x, kCtrlX, kCtrlW) * 100.0f + 0.5f);
            drag_row_->set(v);
            if (drag_row_->commit) drag_row_->commit(v);
        }
        drag_row_ = nullptr;
        mark_dirty();
        (void)y;
    }

private:
    static constexpr int kRowH = 48, kVisible = 4;
    static constexpr int kCtrlX = 146, kCtrlW = kW - 12 - kCtrlX; // right-hand control column
    static constexpr int kTileW = 151, kTileH = 60;

    static void tile_origin(std::size_t i, int& x, int& y)
    {
        x = 6 + static_cast<int>(i % 2) * (kTileW + 6);
        y = kContentY + static_cast<int>(i / 2) * (kTileH + 4);
    }

    const Row* row_at(int y) const
    {
        if (nav_.empty() || nav_.back()->tiles || y < kContentY) return nullptr;
        const auto& rows = nav_.back()->rows;
        const int idx = scroll_ + (y - kContentY) / kRowH;
        return idx >= 0 && idx < static_cast<int>(rows.size()) ? &rows[static_cast<std::size_t>(idx)] : nullptr;
    }

    void apply_range_mode() { g_state->servo_range_mode.store(!nav_.empty() && nav_.back()->range_mode); }
    void enter(Page& p)
    {
        nav_.push_back(&p);
        scroll_ = 0;
        if (p.on_enter) p.on_enter();
        if (screens::is_top(*this)) apply_range_mode();
    }
    void back()
    {
        if (nav_.size() <= 1) return;
        nav_.pop_back();
        scroll_ = 0;
        apply_range_mode();
        mark_dirty();
    }

    void activate(Row& r, int x, int y)
    {
        switch (r.kind) {
        case Row::Kind::Toggle: r.set(r.get() ? 0 : 1); break;
        case Row::Kind::Choice: {
            const int row_y = kContentY + ((y - kContentY) / kRowH) * kRowH;
            const int i = screens::hit_segment(x, y, kCtrlX, row_y + 7, kCtrlW, kRowH - 14,
                                               static_cast<int>(r.options.size()));
            if (i >= 0) r.set(i);
            break;
        }
        case Row::Kind::Buttons: {
            const int n = static_cast<int>(r.options.size());
            const int i = std::clamp((x - 6) * n / (kW - 12), 0, n - 1);
            r.set(i);
            break;
        }
        case Row::Kind::Link:
            if (r.link != nullptr) enter(*r.link);
            else if (r.set) r.set(0);
            break;
        default: return;
        }
        mark_dirty();
    }

    // Not the Default theme: colours come from the skin (Default keeps its own).
    static bool themed() { return ui::theme() != ui::ThemeId::Default; }

    void draw_tile(avatar::RichCanvas& cv, const Row& r, std::size_t i)
    {
        int x, y;
        tile_origin(i, x, y);
        const ui::Skin& sk = ui::skin();
        sk.card(cv, x, y, kTileW, kTileH, ui::Level::Unknown);
        cv.setFont(sk.font(ui::Font::Bold));
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_left);
        cv.setTextColor(themed() ? ui::c565(cv, sk.ink(ui::Ink::Text)) : cv.color565(240, 240, 245));
        cv.drawString(r.label.c_str(), x + 12, y + 20);
        if (r.sub) {
            cv.setFont(sk.font(ui::Font::Body));
            cv.setTextColor(themed() ? ui::c565(cv, sk.ink(ui::Ink::Dim)) : cv.color565(150, 175, 220));
            cv.setClipRect(x + 12, y + 30, kTileW - 20, 22);
            cv.drawString(r.sub().c_str(), x + 12, y + 42);
            cv.clearClipRect();
        }
        screens::draw_chevron(cv, x + kTileW - 14, y + 20, 5, +1,
                              themed() ? ui::c565(cv, sk.ink(ui::Ink::Dim)) : cv.color565(120, 125, 140));
    }

    void draw_row(avatar::RichCanvas& cv, const Row& r, int y)
    {
        const ui::Skin& sk = ui::skin();
        const auto fg = themed() ? ui::c565(cv, sk.ink(ui::Ink::Text)) : cv.color565(240, 240, 245);
        const auto dim = themed() ? ui::c565(cv, sk.ink(ui::Ink::Dim)) : cv.color565(150, 155, 170);
        if (r.kind != Row::Kind::Buttons) sk.row(cv, 6, y + 2, kW - 12, kRowH - 4, 0);
        cv.setFont(sk.font(ui::Font::Body));
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_left);

        // Label (and second line) on the left, clipped short of the control.
        const bool wide_ctrl = r.kind == Row::Kind::Choice || r.kind == Row::Kind::Slider;
        const int label_w = (wide_ctrl ? kCtrlX : r.kind == Row::Kind::Toggle ? kW - 90 : kW - 40) - 18;
        const std::string sub = (r.sub && r.kind != Row::Kind::Info) ? r.sub() : std::string{};
        if (r.kind != Row::Kind::Buttons) {
            cv.setTextColor(fg);
            cv.setClipRect(16, y, label_w, kRowH);
            cv.drawString(r.label.c_str(), 16, sub.empty() && r.kind != Row::Kind::Info ? y + kRowH / 2 : y + 16);
            if (!sub.empty()) {
                cv.setTextColor(dim);
                cv.drawString(sub.c_str(), 16, y + 33);
            }
            cv.clearClipRect();
        }

        switch (r.kind) {
        case Row::Kind::Toggle:
            screens::draw_switch(cv, kW - 16 - screens::kSwitchW, y + (kRowH - screens::kSwitchH) / 2, r.get() != 0);
            break;
        case Row::Kind::Choice: {
            std::vector<const char*> opts = r.options;
            screens::draw_segmented(cv, kCtrlX, y + 7, kCtrlW, kRowH - 14, opts.data(), static_cast<int>(opts.size()),
                                    r.get(), cv.color565(50, 120, 200));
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
        case Row::Kind::Link:
            screens::draw_chevron(cv, kW - 26, y + kRowH / 2, 6, +1, dim);
            break;
        case Row::Kind::Info: {
            cv.setTextColor(dim);
            cv.setClipRect(16, y, kW - 32, kRowH);
            cv.drawString(r.sub ? r.sub().c_str() : "", 16, y + 33);
            cv.clearClipRect();
            break;
        }
        }
    }

    std::vector<Page*> nav_;
    bool over_app_ = false;
    bool opening_ = false; // inside show(): on_show keeps the requested page
    int scroll_ = 0;
    std::uint32_t last_ms_ = 0;
    Row* drag_row_ = nullptr;
};

SettingsScreen g_screen;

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

void open(Section s)
{
    Page* sub = nullptr;
    switch (s) {
    case Section::Home: break;
    case Section::Assistant: sub = &g_assistant; break;
    case Section::Head: sub = &g_head; break;
    case Section::Connections: sub = &g_connections; break;
    case Section::Display: sub = &g_display; break;
    case Section::Sound: sub = &g_sound; break;
    case Section::About: sub = &g_about; break;
    }
    g_screen.show(g_home, sub);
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
