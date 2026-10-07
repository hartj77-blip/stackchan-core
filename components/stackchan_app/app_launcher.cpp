// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "app_launcher.hpp"
#include "tier.hpp"

#include "screens.hpp"
#include "quick_panel.hpp"
#include "settings_screen.hpp"
#include "ui_theme/theme.hpp"

#include <esp_timer.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <cstddef>
#include <utility>
#include <vector>

namespace stackchan::app::launcher {

namespace {

using screens::kH;
using screens::kW;

using screens::kBarH;

// Live status lines (clock, next alarm, lights) refresh this often while open.
constexpr std::uint32_t kStatusRefreshMs = 5000;

SharedState* g_state = nullptr;
std::atomic<bool> g_active{false};
std::atomic<int> g_page{0};
std::atomic<bool> g_dirty{true};

// Registered at boot (before any touch can arrive), read-only afterwards —
// safe to read from both the demo loop (hit-test) and the render task (draw).
std::vector<AppDef> g_apps;
std::vector<PlaceDef> g_places;

// Where the skin drew things (render task writes, demo loop reads).
std::mutex g_hits_mu;
ui::LauncherHits g_hits; // g_hits_mu

// The skin decides the layout (a card grid, a Dock, a start menu, a list);
// pages follow its per-page count, which it reports through the hits.
int per_page()
{
    std::lock_guard lock{g_hits_mu};
    return g_hits.per_page > 0 ? g_hits.per_page : 9;
}

int num_pages()
{
    const int pp = std::max(1, per_page());
    return g_apps.empty() ? 1 : (static_cast<int>(g_apps.size()) + pp - 1) / pp;
}

void render(avatar::RichCanvas& cv)
{
    std::vector<ui::AppView> apps;
    apps.reserve(g_apps.size());
    for (const AppDef& a : g_apps) {
        apps.push_back({a.label, a.subtitle, a.status ? a.status() : std::string{}, a.color, a.icon});
    }
    std::vector<ui::PlaceView> places;
    for (const PlaceDef& p : g_places) places.push_back({p.id, p.label, p.icon});
    ui::LauncherHits hits;
    const ui::Skin& s = ui::skin();
    s.launcher(cv, apps, places, g_page.load(std::memory_order_relaxed), hits);
    s.finish(cv);
    std::lock_guard lock{g_hits_mu};
    g_hits = hits;
}

} // namespace

void init(SharedState& state)
{
    g_state = &state;
}

void register_app(AppDef def)
{
    g_apps.push_back(std::move(def));
}

void register_place(PlaceDef def)
{
    g_places.push_back(std::move(def));
}

namespace {

bool same(const char* a, const std::string& b)
{
    if (a == nullptr || std::strlen(a) != b.size() || b.empty()) return false;
    for (std::size_t i = 0; i < b.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

} // namespace

bool open_id(const std::string& id)
{
    for (const AppDef& a : g_apps) {
        if ((same(a.icon, id) || same(a.label, id)) && a.action) {
            close();
            a.action();
            return true;
        }
    }
    for (const PlaceDef& p : g_places) {
        if ((same(p.id, id) || same(p.label, id)) && p.action) {
            close();
            p.action();
            return true;
        }
    }
    return false;
}

std::vector<std::string> app_ids()
{
    std::vector<std::string> out;
    for (const AppDef& a : g_apps) {
        if (a.icon != nullptr && a.icon[0] != '\0') out.emplace_back(a.icon);
    }
    return out;
}

std::vector<AppInfo> apps()
{
    std::vector<AppInfo> out;
    for (const AppDef& a : g_apps) {
        if (a.icon != nullptr && a.icon[0] != '\0') out.push_back({a.icon, a.label != nullptr ? a.label : a.icon});
    }
    return out;
}

bool active()
{
    return g_active.load(std::memory_order_relaxed);
}

void open()
{
    g_page.store(0, std::memory_order_relaxed);
    g_active.store(true, std::memory_order_relaxed);
    g_dirty.store(true, std::memory_order_relaxed);
}

void close()
{
    g_active.store(false, std::memory_order_relaxed);
}

void handle_swipe(int dir)
{
    if (!g_active.load(std::memory_order_relaxed)) return;
    const int np = num_pages();
    g_page.store((g_page.load(std::memory_order_relaxed) + dir + np) % np,
                 std::memory_order_relaxed);
    g_dirty.store(true, std::memory_order_relaxed);
}

void open_by_swipe(int start_x)
{
    const auto& t = tier::get();
    if (start_x < kW / 2) {
        open();
    } else if (t.resume != nullptr && t.resume()) {
        // the tier's (Roombot: the player)
    } else if (!screens::reopen_last()) {
        open(); // nothing opened yet this boot
    }
}

void handle_tap(int x, int y)
{
    if (!g_active.load(std::memory_order_relaxed)) return;
    ui::LauncherHits hits;
    {
        std::lock_guard lock{g_hits_mu};
        hits = g_hits;
    }
    if (hits.close.w > 0 && hits.close.hit(x, y)) {
        close();
        return;
    }
    for (int i = 0; i < hits.place_count; ++i) {
        if (!hits.places[i].hit(x, y) || hits.place_ids[i] == nullptr) continue;
        const std::string id = hits.place_ids[i];
        close();
        if (id == "settings") settings::open();
        else if (id == "quick") quick_panel::open();
        else if (id != "face") {
            for (const PlaceDef& p : g_places) {
                if (id == p.id && p.action) p.action();
            }
        }
        return;
    }
    for (int i = 0; i < hits.count; ++i) {
        if (!hits.apps[i].hit(x, y)) continue;
        const std::size_t idx = static_cast<std::size_t>(hits.first + i);
        if (idx < g_apps.size() && g_apps[idx].action) {
            // Close first so an action that opens another screen (e.g.
            // the settings UI) isn't immediately covered by the launcher.
            close();
            g_apps[idx].action();
        }
        return;
    }
}

bool draw(avatar::RichCanvas& canvas)
{
    static std::uint32_t last_ms = 0, seen_theme = 0;
    const auto now = static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
    const bool theme_changed = seen_theme != ui::version();
    const bool need = g_dirty.exchange(false, std::memory_order_relaxed) || theme_changed ||
                      now - last_ms > kStatusRefreshMs;
    if (need) {
        last_ms = now;
        seen_theme = ui::version();
        render(canvas);
    }
    return need;
}

} // namespace stackchan::app::launcher
