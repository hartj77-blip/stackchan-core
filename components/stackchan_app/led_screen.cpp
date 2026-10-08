// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "led_screen.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include <config_service/config_store.hpp>

#include "colour_wheel.hpp"
#include "led_modes.hpp"
#include "led_fx.hpp"
#include "life.hpp"
#include "screens.hpp"
#include "ui_theme/theme.hpp"
#include "settings_screen.hpp"

namespace stackchan::app::led_ui {

namespace {

using screens::hit;
using screens::kContentY;
using screens::kW;

SharedState* g_state = nullptr;
void repaint_led_screen(); // the LED screen repaints (after the wheel picked)

// The effects offered, in the order shown (3 x 3). The first tile is the
// tier's own effect (led::TierEffect, e.g. Server Bot's ring language) or,
// without one, Alive. Heartbeat is for alerts only.
struct EffectDef {
    std::uint8_t id;
    const char* name;
    bool themed; // draws from the colour theme
};
// UI id of the tier's effect: never stored in led_mode.
constexpr std::uint8_t kTierId = led::kEffectCount;
EffectDef kEffects[] = {
    {led::kAlive, "Alive", false},     {led::kSolid, "Solid", true},     {led::kBreathe, "Breathe", true},
    {led::kWave, "Wave", true},        {led::kChase, "Chase", true},     {led::kSparkle, "Sparkle", true},
    {led::kRainbow, "Rainbow", false}, {led::kPolice, "Police", false}, {led::kOff, "Off", false},
};
constexpr int kEffectCount = sizeof(kEffects) / sizeof(kEffects[0]);

const led::TierEffect* tier() { return led::tier_effect(); }
bool tier_on() { return tier() != nullptr && tier()->enabled != nullptr && tier()->enabled(); }
void tier_set(bool on)
{
    if (tier() != nullptr && tier()->set_enabled != nullptr && (on || tier_on())) tier()->set_enabled(on);
}

// The first tile: the tier's effect if it has one.
void use_tier_tile()
{
    if (tier() != nullptr) kEffects[0] = {kTierId, tier()->name, false};
}

bool themed(std::uint8_t mode)
{
    for (const auto& e : kEffects) {
        if (e.id == mode) return e.themed;
    }
    return false;
}

// Apply + persist. Runs on demo_loop (on_tap), an internal-RAM stack, so the
// NVS write is safe.
void save()
{
    const std::uint8_t mode = g_state->led_mode.load(std::memory_order_relaxed);
    const std::uint32_t color = g_state->led_color.load(std::memory_order_relaxed);
    const std::uint8_t bright = g_state->led_brightness.load(std::memory_order_relaxed);
    const std::uint8_t period = g_state->led_gradient_period_ds.load(std::memory_order_relaxed);
    (void)config::store::save_led_state(mode, color, bright, period);
}

void save_theme()
{
    auto cfg = config::store::load();
    cfg.led_palette = g_state->led_palette.load();
    (void)config::store::save(cfg);
}

std::uint8_t g_liveliness = 1; // mirrors life's; loaded in init()

// What the grid shows as picked: the tier's effect, else the saved effect.
std::uint8_t current_mode()
{
    return tier_on() ? kTierId : g_state->led_mode.load(std::memory_order_relaxed);
}

std::uint16_t c565(avatar::RichCanvas& cv, std::uint32_t c)
{
    return cv.color565((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

class LedScreen final : public screens::Screen {
public:
    bool draw(avatar::RichCanvas& cv, std::uint32_t /*now_ms*/) override
    {
        if (!take_dirty()) return false;
        const std::uint8_t mode = current_mode();
        const int bright = g_state->led_brightness.load(std::memory_order_relaxed);
        const std::uint8_t pal = g_state->led_palette.load(std::memory_order_relaxed);

        ui::skin().background(cv);
        const bool legend = tier() != nullptr && tier()->legend != nullptr;
        screens::draw_header(cv, screens::Header{.title = "LEDs", .back = screens::show_back(*this),
                                                 .action = legend ? "Legend" : nullptr, .icon = "leds"});

        // Off: the bar is empty and says so (a drag still sets the level for
        // when an effect is picked).
        char pct[16];
        if (mode == led::kOff) std::snprintf(pct, sizeof(pct), "Off");
        else std::snprintf(pct, sizeof(pct), "%d%%", bright * 100 / 255);
        screens::draw_slider(cv, 6, kTopY, kW - 12, kTopH, mode == led::kOff ? 0.0f : bright / 255.0f,
                             screens::tc(cv, ui::Ink::Ok, cv.color565(90, 170, 80)), pct);

        // Effects, 3 x 3.
        for (int i = 0; i < kEffectCount; ++i) {
            int x, y;
            effect_origin(i, x, y);
            const bool current = kEffects[i].id == mode;
            if (ui::theme() == ui::ThemeId::Default) {
                screens::draw_button(cv, x, y, kEffW, kEffH, kEffects[i].name,
                                     current ? cv.color565(60, 120, 200) : cv.color565(40, 44, 54));
            } else {
                // The skin's tile shows "picked" in its own way (themed
                // buttons have no selected look).
                ui::TileSpec t;
                t.label = kEffects[i].name;
                t.selected = current;
                ui::skin().tile(cv, ui::Rect{x, y, kEffW, kEffH}, t);
            }
        }

        // Colour themes: the first is your own colour (opens the wheel).
        const bool active = themed(mode);
        for (int i = 0; i < led::kPaletteCount; ++i) {
            const int x = theme_x(i);
            const auto& def = led::kPalettes[i];
            if (active && i == pal) cv.fillRoundRect(x - 3, kThemeY - 3, kThemeW + 6, kThemeH + 6, 9, cv.color565(240, 240, 240));
            if (i == led::kCustom) {
                cv.fillRoundRect(x, kThemeY, kThemeW, kThemeH, 7, c565(cv, g_state->led_color.load()));
                // A little wheel mark: this one opens the picker.
                cv.fillCircle(x + kThemeW / 2, kThemeY + kThemeH / 2, 7, cv.color565(20, 22, 28));
                for (int k = 0; k < 6; ++k) {
                    static constexpr std::uint32_t kHues[] = {0xFF3030, 0xFFD030, 0x30E050, 0x30D0FF, 0x4050FF, 0xE040FF};
                    const float ang = k * 1.0472f;
                    cv.fillCircle(x + kThemeW / 2 + static_cast<int>(4 * std::cos(ang)),
                                  kThemeY + kThemeH / 2 + static_cast<int>(4 * std::sin(ang)), 2, c565(cv, kHues[k]));
                }
            } else {
                // Stripes of the theme's colours.
                const int sw = kThemeW / def.count;
                for (int k = 0; k < def.count; ++k) {
                    cv.fillRect(x + k * sw, kThemeY + 3, k == def.count - 1 ? kThemeW - k * sw : sw, kThemeH - 6,
                                c565(cv, active ? def.colors[k] : (def.colors[k] >> 2) & 0x3F3F3F));
                }
            }
        }
        // How much of its inner life the ring shows (a tier's effect breathes with it too).
        const bool lively = mode == led::kAlive || mode == kTierId;
        cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_left);
        cv.setTextColor(lively ? screens::tc(cv, ui::Ink::Text, cv.color565(230, 230, 235)) : screens::tc(cv, ui::Ink::Dim, cv.color565(110, 115, 125)));
        cv.drawString("Liveliness", 8, kReactY + kLiveH / 2);
        static const char* const kLive[] = {"Calm", "Normal", "Lively"}; // fits beside its label in every theme
        screens::draw_segmented(cv, kLiveX, kReactY, kW - 6 - kLiveX, kLiveH, kLive, 3, g_liveliness,
                                lively ? screens::tc(cv, ui::Ink::Accent, cv.color565(60, 120, 200)) : screens::tc(cv, ui::Ink::Surface, cv.color565(60, 64, 76)));
        return true;
    }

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
        if (tier() != nullptr && tier()->legend != nullptr && screens::hit_header_action(x, y)) {
            tier()->legend();
            return;
        }
        for (int i = 0; i < kEffectCount; ++i) {
            int ex, ey;
            effect_origin(i, ex, ey);
            if (!hit(x, y, ex, ey - 2, kEffW, kEffH + 4)) continue;
            pick_mode(kEffects[i].id);
            return;
        }
        if (y >= kThemeY - 3 && y < kThemeY + kThemeH + 4) {
            for (int i = 0; i < led::kPaletteCount; ++i) {
                if (!hit(x, y, theme_x(i) - 3, kThemeY - 3, kThemeW + 6, kThemeH + 7)) continue;
                pick_theme(static_cast<std::uint8_t>(i));
                return;
            }
        }
        if (const int i = screens::hit_segment(x, y, kLiveX, kReactY, kW - 6 - kLiveX, kLiveH, 3); i >= 0) {
            g_liveliness = static_cast<std::uint8_t>(i);
            life::set_liveliness(g_liveliness);
            auto cfg = config::store::load();
            cfg.liveliness = g_liveliness;
            (void)config::store::save(cfg);
            mark_dirty();
        }
    }

    // Brightness: drag the bar (live on the ring; saved once, on release).
    bool wants_drag(int x, int y) const override { return hit(x, y, 6, kTopY - 4, kW - 12, kTopH + 8); }
    void on_press(int x, int y) override { on_drag(x, y); }
    void on_drag(int x, int) override
    {
        const int b = std::clamp(static_cast<int>(screens::slider_frac(x, 6, kW - 12) * 255.0f + 0.5f), 5, 255);
        g_state->led_brightness.store(static_cast<std::uint8_t>(b), std::memory_order_relaxed);
        mark_dirty();
    }
    void on_release(int x, int y) override
    {
        on_drag(x, y);
        save();
    }

private:
    static constexpr int kTopY = kContentY, kTopH = 30;
    static constexpr int kEffY = kTopY + kTopH + 4, kEffW = 100, kEffH = 28, kGap = 3;
    static constexpr int kThemeY = kEffY + 3 * (kEffH + kGap) + 3, kThemeW = 32, kThemeH = 26;
    static constexpr int kReactY = 205, kLiveH = 31, kLiveX = 92;

    static void effect_origin(int i, int& x, int& y)
    {
        x = 6 + (i % 3) * (kEffW + kGap + 1);
        y = kEffY + (i / 3) * (kEffH + kGap);
    }

    static int theme_x(int i)
    {
        constexpr int kGapT = (kW - 12 - led::kPaletteCount * kThemeW) / (led::kPaletteCount - 1);
        return 6 + i * (kThemeW + kGapT);
    }

    // A colour theme: shown on the ring at once (Off or a theme-less effect
    // becomes Wave). Your own colour opens the wheel first and changes
    // nothing until a colour is picked there.
    static void apply_theme(std::uint8_t p)
    {
        g_state->led_palette.store(p);
        tier_set(false); // a theme means a manual effect
        if (!themed(g_state->led_mode.load())) g_state->led_mode.store(led::kWave); // show it off
        save();
        save_theme();
    }

    void pick_theme(std::uint8_t p)
    {
        if (p != led::kCustom) {
            apply_theme(p);
            mark_dirty();
            return;
        }
        colour_wheel::open("LED colour", g_state->led_color.load(), [](std::uint32_t rgb, bool final) {
            g_state->led_color.store(rgb); // live on the ring while dragging (if it shows your colour)
            if (final) {
                apply_theme(led::kCustom);
                repaint_led_screen();
            }
        });
    }

    void pick_mode(std::uint8_t m)
    {
        if (m == kTierId) {
            tier_set(true);
            mark_dirty();
            return;
        }
        tier_set(false);
        // Colour effects from the boot defaults (dim grey at 26/255) look dead.
        if (themed(m)) {
            if (g_state->led_color.load(std::memory_order_relaxed) == 0x00404040u) {
                g_state->led_color.store(0x2878FF, std::memory_order_relaxed);
            }
            if (g_state->led_brightness.load(std::memory_order_relaxed) < 60) {
                g_state->led_brightness.store(90, std::memory_order_relaxed);
            }
        }
        g_state->led_mode.store(m, std::memory_order_relaxed);
        save();
        mark_dirty();
    }
};

LedScreen g_screen;

void repaint_led_screen() { g_screen.mark_dirty(); }

} // namespace

void init(SharedState& state)
{
    g_state = &state;
    g_liveliness = config::store::load().liveliness;
    use_tier_tile();
}

void open()
{
    g_screen.mark_dirty();
    screens::push(g_screen);
}

namespace {

bool same(const char* a, const std::string& b)
{
    if (std::strlen(a) != b.size()) return false;
    for (std::size_t i = 0; i < b.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

constexpr const char* kLive[] = {"calm", "normal", "expressive"};

} // namespace

std::string apply(const std::string& effect, long rgb, int brightness_pct, const std::string& theme,
                  const std::string& liveliness)
{
    int mode = -1, palette = -1, live = -1;
    if (!effect.empty()) {
        for (const auto& e : kEffects) {
            if (same(e.name, effect)) mode = e.id;
        }
        if (mode < 0) return "unknown effect \"" + effect + "\"";
    }
    if (!theme.empty()) {
        for (int i = 0; i < led::kPaletteCount; ++i) {
            if (same(led::kPalettes[i].name, theme)) palette = i;
        }
        if (palette < 0) return "unknown theme \"" + theme + "\"";
    }
    if (!liveliness.empty()) {
        for (int i = 0; i < 3; ++i) {
            if (same(kLive[i], liveliness)) live = i;
        }
        if (live < 0) return "liveliness is calm, normal or expressive";
    }
    if (rgb >= 0) {
        g_state->led_color.store(static_cast<std::uint32_t>(rgb) & 0xFFFFFF);
        if (palette < 0) palette = led::kCustom; // a colour of its own
    }
    if (palette >= 0) {
        g_state->led_palette.store(static_cast<std::uint8_t>(palette));
        // A theme or colour shows on a theme effect; keep one that already is.
        if (mode < 0 && !themed(g_state->led_mode.load())) mode = rgb >= 0 ? led::kSolid : led::kWave;
    }
    if (mode == kTierId) {
        tier_set(true);
        mode = -1;
    } else if (mode >= 0 || palette >= 0) {
        tier_set(false);
    }
    if (mode >= 0) g_state->led_mode.store(static_cast<std::uint8_t>(mode));
    if (brightness_pct >= 0) {
        g_state->led_brightness.store(static_cast<std::uint8_t>(std::clamp(brightness_pct * 255 / 100, 5, 255)));
    }
    if (live >= 0) {
        g_liveliness = static_cast<std::uint8_t>(live);
        life::set_liveliness(g_liveliness);
    }
    g_screen.mark_dirty();
    settings::save_later([theme_changed = palette >= 0, live] {
        save();
        if (theme_changed) save_theme();
        if (live >= 0) {
            auto cfg = config::store::load();
            cfg.liveliness = static_cast<std::uint8_t>(live);
            (void)config::store::save(cfg);
        }
    });
    return {};
}

std::vector<std::string> effect_names()
{
    std::vector<std::string> out;
    for (const auto& e : kEffects) {
        std::string n = e.name;
        for (auto& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        out.push_back(std::move(n));
    }
    return out;
}

std::string describe()
{
    const std::uint8_t mode = current_mode();
    std::string name = "?";
    for (const auto& e : kEffects) {
        if (e.id == mode) name = e.name;
    }
    std::string out = name + ", " + std::to_string(g_state->led_brightness.load() * 100 / 255) + "%";
    if (themed(mode)) {
        const std::uint8_t p = g_state->led_palette.load();
        if (p == led::kCustom) {
            char hex[8];
            std::snprintf(hex, sizeof(hex), "%06lX", static_cast<unsigned long>(g_state->led_color.load() & 0xFFFFFF));
            out += ", colour #" + std::string(hex);
        } else if (p < led::kPaletteCount) {
            out += std::string(", theme ") + led::kPalettes[p].name;
        }
    }
    return out + ", liveliness " + kLive[std::min<int>(g_liveliness, 2)];
}

} // namespace stackchan::app::led_ui
