// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "app_launcher.hpp"

#include "screens.hpp"
#include "quick_panel.hpp"
#include "settings_screen.hpp"
#include "ui_theme/theme.hpp"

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

// Live status lines (clock, next alarm, lights) refresh this often while open.
constexpr std::uint32_t kStatusRefreshMs = 5000;

std::atomic<int> g_page{0};

// Registered at boot (before any touch can arrive), read-only afterwards —
// safe to read from both the demo loop (hit-test) and the render task (draw).
std::vector<AppDef> g_apps;
std::vector<PlaceDef> g_places;

// Where the skin drew things (render task writes, demo loop reads).
std::mutex g_hits_mu;
ui::LauncherHits g_hits; // g_hits_mu

// The skin decides the layout (a card grid, a Dock, a start menu, a list)
// and how many pages that makes; it reports them through the hits.
int num_pages()
{
    std::lock_guard lock{g_hits_mu};
    if (g_hits.pages > 0) return g_hits.pages;
    const int pp = g_hits.per_page > 0 ? g_hits.per_page : 9;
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

void init(SharedState& /*state*/)
{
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

// An app's id: its own, else its icon's name.
const char* id_of(const AppDef& a)
{
    return a.id != nullptr && a.id[0] != '\0' ? a.id : a.icon;
}

} // namespace

bool open_id(const std::string& id)
{
    for (const AppDef& a : g_apps) {
        if ((same(id_of(a), id) || same(a.label, id)) && a.action) {
            screens::close_all();
            a.action();
            return true;
        }
    }
    for (const PlaceDef& p : g_places) {
        if ((same(p.id, id) || same(p.label, id)) && p.action) {
            screens::close_all();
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
        const char* id = id_of(a);
        if (id == nullptr || id[0] == '\0') continue;
        if (std::find(out.begin(), out.end(), id) == out.end()) out.emplace_back(id);
    }
    return out;
}

std::vector<AppInfo> apps()
{
    std::vector<AppInfo> out;
    for (const AppDef& a : g_apps) {
        const char* id = id_of(a);
        if (id != nullptr && id[0] != '\0') out.push_back({id, a.label != nullptr ? a.label : id});
    }
    return out;
}

namespace {

// Runs a place by id: the tier's places, then the core's own ("settings",
// "quick"). Called with the launcher still on the stack, so what it opens
// lands on top and Back returns to the launcher.
void run_place(const std::string& id)
{
    for (const PlaceDef& p : g_places) {
        if (id == p.id && p.action) {
            p.action();
            return;
        }
    }
    if (id == "settings") settings::open();
    else if (id == "quick") quick_panel::open();
}

// The launcher is the bottom of the stack: an app opened from it sits on top,
// so its Back comes here and its Close goes to the face.
class LauncherScreen final : public screens::Screen {
public:
    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        const bool theme_changed = seen_theme_ != ui::version();
        if (!take_dirty() && !theme_changed && now - last_ms_ <= kStatusRefreshMs) return false;
        last_ms_ = now;
        seen_theme_ = ui::version();
        render(cv);
        return true;
    }

    void on_show() override { last_ms_ = 0; }

    void on_tap(int x, int y) override
    {
        ui::LauncherHits hits;
        {
            std::lock_guard lock{g_hits_mu};
            hits = g_hits;
        }
        if (hits.close.w > 0 && hits.close.hit(x, y)) {
            screens::close_all();
            return;
        }
        for (int i = 0; i < hits.place_count; ++i) {
            if (!hits.places[i].hit(x, y) || hits.place_ids[i] == nullptr) continue;
            run(std::string{hits.place_ids[i]}, -1);
            return;
        }
        for (int i = 0; i < hits.count; ++i) {
            if (!hits.apps[i].hit(x, y)) continue;
            run({}, hits.first + i);
            return;
        }
    }

    void on_swipe(int dx, int dy) override
    {
        if ((dx < 0 ? -dx : dx) <= (dy < 0 ? -dy : dy)) return;
        // Swipe left (finger moves -x) = next page.
        const int np = num_pages();
        g_page.store((g_page.load(std::memory_order_relaxed) + (dx < 0 ? 1 : -1) + np) % np, std::memory_order_relaxed);
        mark_dirty();
    }

    std::uint32_t idle_close_ms() const override { return 30000; }
    // Out of the way when the assistant answers, so the face shows the reply.
    bool yields_to_assistant() const override { return true; }

private:
    // An app or place: it opens over the launcher. One that opens nothing
    // (a scene, a dance) leaves the face showing instead.
    void run(const std::string& place, int app)
    {
        if (!place.empty()) {
            run_place(place);
        } else if (app >= 0 && static_cast<std::size_t>(app) < g_apps.size() && g_apps[static_cast<std::size_t>(app)].action) {
            g_apps[static_cast<std::size_t>(app)].action();
        }
        if (screens::is_top(*this)) screens::remove(*this);
    }

    std::uint32_t last_ms_ = 0, seen_theme_ = 0;
};

LauncherScreen g_screen;

} // namespace

bool active()
{
    return screens::is_top(g_screen);
}

void open()
{
    g_page.store(0, std::memory_order_relaxed);
    screens::close_all();
    screens::push(g_screen);
}

void close()
{
    screens::remove(g_screen);
}

} // namespace stackchan::app::launcher
