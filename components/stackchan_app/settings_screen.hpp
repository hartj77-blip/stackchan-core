// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <config_service/config_store.hpp>

#include "shared_state.hpp"

// Settings: a screen of pages made from rows (switch, choice, slider,
// buttons, link, info). A new setting is one Row in settings_screen.cpp's
// page table, not new drawing or hit-test code. Everything here is live and
// saved at once; nothing needs a reboot.
//
// The quick panel (the face's quick-settings button) shares the setters below.
namespace stackchan::app::settings {

enum class Section { Home, Assistant, Head, Connections, Display, Sound, About };

// ---- the row model (also for a tier's own rows and pages) ----

struct Page;

struct Row {
    enum class Kind { Toggle, Choice, Slider, Buttons, Link, Info, Pick } kind;
    std::string label;
    std::function<std::string()> sub;  // second line (Toggle/Link/Info) or value
    std::function<int()> get;           // Toggle 0/1, Choice index, Slider 0..100
    std::function<void(int)> set;       // Toggle/Choice/Slider value, Buttons index, Link: run
    std::vector<const char*> options;   // Choice / Buttons / Pick labels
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

inline Row toggle(std::string label, std::function<bool()> get, std::function<void(bool)> set,
           std::function<std::string()> sub = {})
{
    return Row{Row::Kind::Toggle, std::move(label), std::move(sub), [get] { return get() ? 1 : 0; },
               [set](int v) { set(v != 0); }, {}, nullptr, {}};
}
inline Row info(std::string label, std::function<std::string()> value)
{
    return Row{Row::Kind::Info, std::move(label), std::move(value), {}, {}, {}, nullptr, {}};
}
inline Row link(std::string label, Page* page, std::function<std::string()> sub = {})
{
    return Row{Row::Kind::Link, std::move(label), std::move(sub), {}, {}, {}, page, {}};
}
inline Row action(std::string label, std::function<void()> run, std::function<std::string()> sub = {})
{
    return Row{Row::Kind::Link, std::move(label), std::move(sub), {}, [run](int) { run(); }, {}, nullptr, {}};
}
// One of several values, too many for a segmented control: the row shows the
// current one; a tap opens a chooser (big tiles) and a pick goes back.
inline Row pick(std::string label, std::vector<const char*> options, std::function<int()> get, std::function<void(int)> set)
{
    return Row{Row::Kind::Pick, std::move(label), {}, std::move(get), std::move(set), std::move(options), nullptr, {}};
}
// Percent slider: set() while the finger moves, commit() once on release.
inline Row slider(std::string label, std::function<int()> get, std::function<void(int)> set, std::function<void(int)> commit)
{
    Row r{Row::Kind::Slider, std::move(label), {}, std::move(get), std::move(set), {}, nullptr, {}};
    r.commit = std::move(commit);
    return r;
}

// Percent <-> 0..255 levels, as the sliders use them.
inline int pct_of(int level) { return (level * 100 + 127) / 255; }
inline int level_of(int pct) { return std::clamp(pct, 0, 100) * 255 / 100; }

// Load, change, save: the whole config is one NVS record set. Internal-RAM
// stacks only (demo_loop, httpd); elsewhere hand it to save_later().
template <typename F>
void save_cfg(F&& change)
{
    auto cfg = config::store::load();
    change(cfg);
    (void)config::store::save(cfg);
}

// A tier adds its settings by appending rows to these pages (at its init,
// after the core built them), or by linking a Page of its own from one.
Page& page(Section s); // Home = the tiles
Row* find_row(Page& p, const std::string& label); // e.g. to change a tile's subtitle
// Opens a page (a tier's own) on top of whatever is showing: Back returns to it.
void open_page(Page& p);


void init(SharedState& state);
// demo_loop: runs the saves handed to save_later().
void tick(std::uint32_t now_ms);
// Pushes the home page (and the section's page over it) onto the stack.
void open(Section s = Section::Home);

// Shared with the quick panel. Each applies at once and saves to NVS; call
// from demo_loop or the httpd task (internal-RAM stacks).
void set_ai(bool on);
void set_speak(bool on);
// Google Search grounding; applies from the next Gemini session.
void set_web_search(bool on);
// Listen gate: true = the mic always streams; false = only after a pat.
void set_listen_always(bool on);
// A pat: open the listen gate. False when the AI is off or always listening.
bool request_listen();
void set_bluetooth(bool on);
// 0..255. `save` false while a slider is still moving.
void set_day_backlight(int level, bool save);
int day_backlight(); // 0..255
std::string assistant_status(); // "Listening", "Off", ...

// Run `save` on demo_loop's next tick. NVS writes assert on a PSRAM stack
// (the assistant's tools, the hub worker, the conversation task): those
// change the live value themselves and hand the write here.
void save_later(std::function<void()> save);

// For the assistant (any task): apply now, saved via save_later.
// Brightness is the daytime level in percent; sleep_min one of 0 (never),
// 1, 2, 5, 10, 30.
std::string set_display(std::optional<int> brightness_pct, std::optional<int> sleep_min);
void set_voice_volume(int level); // 0..255

} // namespace stackchan::app::settings
