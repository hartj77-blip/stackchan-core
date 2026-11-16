// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

#include "avatar/canvas.hpp"

// UI themes: one look for every screen, picked in Settings.
//
//   Default   the robot's own dark look
//   Aqua      Mac OS X 10.0-10.4: gel controls, traffic lights, pinstripes,
//             Activity Monitor; Graphite at night and in quiet hours
//   Luna      Windows XP: blue title bars, task-pane panels, Task Manager,
//             a start menu and taskbar
//   Terminal  btop on a phosphor CRT
//
// A theme is a Skin. Screens keep their data and touch handling and hand the
// skin plain view data (below); the skin owns every pixel. Small widgets
// (header, buttons, toggles, sliders, rows) go through the skin too, so a
// screen that only uses those changes with the theme for free.
//
// Everything is drawn from scratch: original art (tools/theme_art), open
// fonts. No Apple or Microsoft logos, icons, wallpapers or fonts.
//
// This component depends only on the avatar canvas and M5GFX, so the other
// Stack-chans can take it as is.
namespace stackchan::ui {

using Canvas = avatar::RichCanvas;

enum class ThemeId : std::uint8_t { Default = 0, Aqua = 1, Luna = 2, Terminal = 3 };
constexpr int kThemeCount = 4;
const char* theme_name(ThemeId id);

enum class Level : std::uint8_t { Ok, Warn, Crit, Unknown, Section };
Level level_of(const std::string& s); // "ok" | "warn" | "crit" | "section" | other

// 4 bytes on purpose: a 3-byte struct constant can land in a literal pool in
// flash code and be read with a 16-bit load, which the ESP32-S3 instruction
// bus refuses (LoadStoreError panic). With the pad it is one 32-bit literal.
struct Rgb {
    std::uint8_t r = 0, g = 0, b = 0;
    std::uint8_t pad = 0;
};
Rgb mix(Rgb a, Rgb b, float t);
std::uint16_t c565(Canvas& cv, Rgb c, float k = 1.0f);

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool hit(int px, int py, int pad = 0) const
    {
        return px >= x - pad && px < x + w + pad && py >= y - pad && py < y + h + pad;
    }
};

// ---- view data: screens fill these, skins draw them ------------------------

struct Series {
    std::vector<float> v; // NaN = no data
    float lo = 0, hi = 1;
};

struct TileView {
    std::string key, label, value, unit, sub;
    Level level = Level::Unknown;
    Series spark;
    float bar = -1; // 0..1: a fill bar instead of the sparkline
};

struct NamedLevel {
    std::string label;
    Level level = Level::Unknown;
};

struct OverviewView {
    bool have = false;   // false: show `waiting` instead
    bool failed = false; // the last fetch didn't get through (numbers are old)
    const char* waiting = "";
    Level level = Level::Unknown;
    std::vector<TileView> tiles;      // cpu, temp, mem, net, disk, media
    std::vector<std::string> problems;
    std::vector<NamedLevel> services; // for the media tile
};
struct OverviewHits {
    Rect tiles[6];
    Rect problems;
    Rect action; // the header's health button (opens Glance)
};

struct LineView {
    std::string name;
    std::vector<float> v;
};
struct GraphView {
    std::string label, unit;
    float lo = 0, hi = 1;
    std::vector<LineView> lines;
};
struct RowView {
    std::string label, value;
    Level level = Level::Unknown;
    float bar = -1;
    std::string key; // the desk's finding key: tapping the row opens it
};
struct PageView {
    bool have = false, failed = false;
    const char* waiting = "";
    std::string key, title, range;
    std::vector<GraphView> graphs;
    std::vector<RowView> rows;
};

// Where page() drew each row, so a screen can tell which one was tapped.
struct PageHits {
    static constexpr std::size_t kMax = 16;
    Rect rows[kMax]; // rows[i] is PageView::rows[i]; w == 0 if not drawn
    void set(std::size_t i, Rect r)
    {
        if (i < kMax) rows[i] = r;
    }
};

struct AppView {
    const char* label = "";
    const char* subtitle = "";
    std::string status; // live line, or empty
    std::uint16_t color = 0; // RGB565 accent (Default)
    const char* icon = "";   // "server", "glance", "head", "leds", "settings"
};
// A shortcut besides the apps (Aqua's desktop icons, Luna's start-menu
// places), registered by the firmware tier. `icon` names the art like
// AppView::icon ("problems", "glance", "server", "settings"...).
struct PlaceView {
    const char* id = "";
    const char* label = "";
    const char* icon = "";
};
struct LauncherHits {
    // Where the places were drawn, by PlaceView::id ("face" = back to the face).
    Rect places[4];
    const char* place_ids[4] = {};
    int place_count = 0;
    Rect apps[16];
    int count = 0;    // apps drawn on this page
    int first = 0;    // index of apps[0]
    int per_page = 0; // how many fit on a page in this skin
    int pages = 0;    // pages in all (apps and the places a skin lists with them)
    Rect close;    // back to the face
};

struct HudView {
    std::uint32_t now_ms = 0;
    // Assistant status chip; label nullptr = none.
    const char* status = nullptr;
    Rgb status_rgb;
    bool status_pulse = false;
    // Wall clock ("" before SNTP) and battery (-1 unknown / hidden).
    char clock[8] = "";
    int battery = -1;
    // Admin window (seconds left, 0 = off) and who.
    int admin_left = 0;
    std::string admin_name;
    bool boot_hint = false; // first seconds after boot
    bool balloon = false;   // the speech balloon owns the bottom
    // Server stats for the strip.
    bool stats = false;
    bool desk_ok = false;
    Level level = Level::Unknown;
    int cpu = -1, temp = -1, disk = -1;
    bool listening = false; // the listen window is open
    // The tier's own line for the strip when there are no server stats
    // (Roombot: what's playing, else the weather). Tapping it is a strip tap.
    enum class LineIcon : std::uint8_t { None, Playing, Paused };
    std::string line;
    LineIcon line_icon = LineIcon::None;
};

// Where the HUD drew things a finger can use (w = 0: not shown).
struct HudHits {
    Rect strip; // the tier's line / server stats (Roombot: the player)
    Rect start; // opens the launcher (Luna's start button)
    Rect quick; // the gear: opens quick settings (every theme draws one)
    Rect admin; // the admin countdown: a tap ends admin rights now
};

// The face's hint (after boot, after the first wake of a day): the same
// words in every theme, naming the gestures and the gear the HUD draws.
// Fits Terminal's 39 columns.
inline constexpr const char* kFaceHint = "Swipe: apps  Gear: settings  Pat: talk";

struct HeaderSpec {
    const char* title = "";
    bool back = false;
    bool close = true;
    const char* action = nullptr;
    Level action_level = Level::Unknown; // Unknown = a plain button
    const char* icon = nullptr;          // the app's icon (Luna's title bar), as AppView::icon
};

// ---- app screens: view data for the screens a skin lays out itself ----------
//
// Same features in every theme, each laid out the theme's own way. The screen
// keeps the data and the touch handling; the skin draws and says where its
// targets went (hits), so a tap means the same thing whatever the layout.

// Small symbols, drawn in the skin's style (shapes, or text in Terminal).
enum class Glyph : std::uint8_t {
    None, Play, Pause, Prev, Next, Rewind, Forward, Back15, Stop, Speaker, Mute, Sun, Heart, HeartOff, Moon,
    Info, Plus, Minus, Gear, Camera, Photos, Shuffle, Folder, Note, Film, Close, More
};

// A big touch target: a menu tile, an option, a category.
struct TileSpec {
    const char* label = "";
    const char* sub = nullptr;  // second line, or none
    const char* icon = nullptr; // art name as AppView::icon ("media_music"...), or none
    Glyph glyph = Glyph::None;  // or a symbol beside the label
    Rgb tint;                   // Default's tile colour (the others ignore it unless tinted)
    bool tinted = false;
    bool selected = false;      // on / chosen
    bool enabled = true;
    bool danger = false;        // destructive (Stop, Delete)
    bool swatch = false;        // a colour chip beside the label (a light scene)
    Rgb swatch_rgb;
};

// A row in a list (media browser, alarms).
struct ListRowSpec {
    std::string title, sub, right;
    bool chevron = false; // opens a folder
    bool dim = false;     // seen / played
    int index = 0;        // for striping
    float progress = -1;  // 0..1 resume bar, or none
    int thumb = 0;        // px square kept for a thumbnail on the left (0 = none)
};

constexpr int kPlayerCover = 88; // the player's cover art, px square (fetched at this size)

struct PlayerView {
    std::string header;         // "Track 3 of 12 - Sleep 14m"
    std::string title, artist, info;
    Level info_level = Level::Ok; // Warn = paused, Crit = error, Unknown = loading
    bool video = false;           // chrome over a picture: leave the middle alone
    bool has_back = false;        // a screen below (the browser)
    bool scrubbing = false;
    bool favorite = false;
    std::uint32_t pos_ms = 0, dur_ms = 0;
    Glyph controls[3] = {Glyph::Prev, Glyph::Play, Glyph::Next};
    bool enabled[3] = {true, true, true};
    int volume = 0; // 0..100
    const std::uint8_t* cover = nullptr; // JPEG, kPlayerCover square, or none yet
    std::size_t cover_len = 0;
    // A read-along book: the word being spoken, big, where the cover and
    // title go (the header names the book). Empty word = between words.
    bool word_mode = false;
    std::string word;
};
// ---- the read-along reading page ----------------------------------------------
// A book read aloud, drawn in the reader's own colours and type (the same in
// every theme; "Theme" borrows the theme's inks). The player draws it on the
// whole screen while its controls are hidden, and puts the controls over it
// (as over a film) when they show.
enum class ReadColors : std::uint8_t { Theme, Night, Candle, Paper, Red }; // stored: never renumber
inline constexpr int kReadColors = 5;
inline constexpr int kReadSizes = 4; // S M L XL
struct ReadInk {
    Rgb bg, text, hi, line; // page, words, the word being spoken (Lines), the progress line
};
ReadInk read_ink(ReadColors c);
struct ReadingView {
    ReadColors colors = ReadColors::Theme;
    bool serif = false;
    int size = 1;       // 0..kReadSizes-1
    bool lines = false; // the page writing itself out, else one word at a time
    std::string word;                // Word: the word now (also used in Lines when area is small)
    std::vector<std::string> words;  // Lines: this page so far, the last one being spoken
    std::string info;                // Paused / Loading, small at the foot
    Level info_level = Level::Warn;
    std::uint32_t pos_ms = 0, dur_ms = 0;
    bool progress = true; // the thin line along the bottom
    Rect area{0, 0, 320, 240};
};
// Paints the page background over the whole screen and the text in `area`.
void draw_reading(Canvas& cv, const ReadingView& v);
// Lines: whether v.words still fit in v.area (else the page turns).
bool reading_fits(Canvas& cv, const ReadingView& v);

struct PlayerHits {
    Rect back, more, close, cover;
    Rect word;            // word_mode: the word's area (tap: the normal player)
    Rect details;         // the track's details (w = 0: not shown, e.g. over a film)
    Rect seek;            // the drag band
    int bar_x = 0, bar_w = 1; // the bar inside it: x maps to time
    Rect ctrl[4];         // controls[0..2], then volume
    int panel_y = 0;      // video: the controls start here (above: the picture)
};

struct ClockView {
    std::tm t{};
    bool valid = true;    // the time is set
    bool h24 = false, analog = false;
    bool night = false;   // dim red for the dark
    bool ambient = false; // the night clock: no buttons, whole screen
    std::string line;     // agenda or a missed alarm
    bool line_alert = false;
    std::string alarm;    // next alarm ("Tue 7:00 AM"), "" = none on
    int weather_w = 0;    // the tier's weather chip width (0 = none)
};
struct ClockHits {
    Rect alarms, gear, close;
    Rect title_close;    // a title bar's close box too, if the theme draws one
    Rect weather;        // where to draw the chip (w = 0: nowhere)
    Rgb weather_fg, weather_bg;
};

struct CameraView {
    bool live = false;     // a picture is under the chrome
    const char* message = nullptr; // no picture: why ("Starting camera...")
    int countdown = 0;     // 3, 2, 1; 0 = none; -1 = "Smile!"
    const char* notice = nullptr;
    bool shutter = true;   // ready to shoot
};
struct CameraHits {
    Rect shutter, close, photos;
};

// The photo grid: frames, then the screen pushes each thumbnail into image(i).
struct GalleryView {
    const char* title = "";
    bool back = false;
    int count = 0;         // thumbnails on this page
    int thumb_w = 80, thumb_h = 60;
    int page = 0, pages = 1;
    const char* message = nullptr; // empty / loading / no card
    const std::vector<std::string>* names = nullptr; // this page's file names, for captions
};
struct GalleryHits {
    static constexpr int kMax = 9;
    Rect image[kMax]; // where to push each thumbnail (w = 0: not shown)
};

enum class Font : std::uint8_t { Title, Body, Small, Bold, Number };
enum class Ink : std::uint8_t {
    Bg, Surface, Surface2, Border, Text, Dim, Accent, OnAccent, Ok, Warn, Crit, Unknown, Line0, Line1, Line2, Line3
};

// The face, for a theme with its own character (WinXP's paperclip, Mac's
// orb). Mirrors the avatar's animators.
struct FaceView {
    int expression = 0; // avatar::Expression: Neutral, Happy, Sad, Angry, Doubt, Sleepy
    float gaze_x = 0, gaze_y = 0; // -1..1
    float eye_open = 1;           // 0 = blinking
    float mouth_open = 0;         // 0..1 while speaking
    float breath = 0;
    bool listening = false;
    std::uint32_t now_ms = 0;
};

// ---- the skin ----------------------------------------------------------------

class Skin {
public:
    virtual ~Skin() = default;
    virtual ThemeId id() const = 0;

    // Geometry: the header bar, where content starts, and where the last
    // header() drew Back / Close / the action (each at least 44 px for a
    // finger; w = 0 when it wasn't drawn, so nothing invisible can be hit).
    // Every skin draws Back as a left arrow at the top left and Close as an
    // X at the top right.
    virtual int bar_h() const = 0;
    virtual int content_y() const { return bar_h() + 4; }
    Rect close_hit() const;
    Rect back_hit() const;
    Rect action_hit() const;

    virtual Rgb ink(Ink i) const = 0;
    virtual const lgfx::IFont* font(Font f) const = 0;
    // The fonts carry the degree sign and arrows (else text() draws them).
    virtual bool has_symbols() const { return true; }
    virtual Rgb face_fg() const { return {255, 255, 255}; }
    virtual Rgb face_bg() const { return {0, 0, 0}; }
    // The HUD draws the battery itself (else the render task's gauge does).
    virtual bool draws_battery() const { return false; }

    // ---- widgets ----
    virtual void background(Canvas& cv) const = 0;
    virtual void header(Canvas& cv, const HeaderSpec& h) const = 0;
    virtual void button(Canvas& cv, int x, int y, int w, int h, const char* label, bool primary) const = 0;
    virtual void toggle(Canvas& cv, int x, int y, bool on) const = 0; // fits 56 x 30
    // label nullptr: the theme's default (Terminal prints the %); "": the track alone, full width.
    virtual void slider(Canvas& cv, int x, int y, int w, int h, float frac, const char* label) const = 0;
    virtual void segmented(Canvas& cv, int x, int y, int w, int h, const char* const* labels, int n,
                           int selected) const = 0;
    virtual void row(Canvas& cv, int x, int y, int w, int h, int index) const = 0; // a list/settings row
    virtual void card(Canvas& cv, int x, int y, int w, int h, Level level) const = 0;
    virtual void status_dot(Canvas& cv, int cx, int cy, Level level) const = 0;
    virtual void message(Canvas& cv, const char* text) const; // centred under the header

    // ---- whole screens ----
    virtual void overview(Canvas& cv, const OverviewView& v, const HeaderSpec& h, OverviewHits& hits) const = 0;
    virtual void page(Canvas& cv, const PageView& v, const HeaderSpec& h, PageHits& hits) const = 0;
    // Every skin offers every app and every place (up to 4), however it lays
    // them out, and says where Close went (hits.close: back to the face).
    virtual void launcher(Canvas& cv, const std::vector<AppView>& apps, const std::vector<PlaceView>& places, int page,
                          LauncherHits& hits) const = 0;
    // Drawn over the face each frame; says where its targets are.
    virtual void hud(Canvas& cv, const HudView& v, HudHits& hits) const = 0;

    // ---- app screens (skin_common.cpp has the Default look of each) ----
    // `hole`: the colour behind it, for the cut-outs (a moon's bite, a gear's hub).
    virtual void glyph(Canvas& cv, Glyph g, int cx, int cy, int size, Rgb c, Rgb hole = {}) const;
    virtual void tile(Canvas& cv, Rect r, const TileSpec& t) const;
    virtual void list_row(Canvas& cv, Rect r, const ListRowSpec& row) const;
    // A bar along the bottom (camera, stickers): its background.
    virtual void toolbar(Canvas& cv, Rect r) const;
    // A short notice in a box over whatever is there ("Saving...").
    virtual void notice(Canvas& cv, const char* text) const;
    virtual void player(Canvas& cv, const PlayerView& v, PlayerHits& hits) const;
    // The read-along word centred in r, as big as fits (a long one gets a
    // smaller font, then breaks at a hyphen). The players call it.
    virtual void player_word(Canvas& cv, Rect r, const std::string& word, Rgb ink) const;
    virtual void clock(Canvas& cv, const ClockView& v, ClockHits& hits) const;
    virtual void camera(Canvas& cv, const CameraView& v, CameraHits& hits) const;
    virtual void gallery(Canvas& cv, const GalleryView& v, GalleryHits& hits) const;
    // A panel over part of a screen (the player's volume and details): the
    // theme's frame titled `title`, with a close mark in its title strip.
    // Returns the inside, where the screen draws. A tap outside closes it.
    virtual Rect sheet(Canvas& cv, Rect r, const char* title) const;
    // The volume / brightness overlay while sliding on the player (light =
    // brightness, else volume; pct 0..100). False: the screen draws its own.
    virtual bool level(Canvas& /*cv*/, bool /*light*/, int /*pct*/) const { return false; }
    // After the screen pushed photos / covers into r: Terminal re-inks them in
    // phosphor. The others leave pictures alone.
    virtual void picture(Canvas& /*cv*/, Rect /*r*/) const {}

    // Draw the whole face (background included) and return true, or false
    // for the robot's own face (Default, Terminal).
    virtual bool face(Canvas& /*cv*/, const FaceView& /*v*/) const { return false; }

    // A pass over the finished frame (Terminal's CRT); screens call it last.
    virtual void finish(Canvas& /*cv*/) const {}
};

// The current skin (any task; the switch is atomic).
const Skin& skin();
ThemeId theme();
void set_theme(ThemeId id);
// Aqua's Graphite (night / quiet hours). Other themes ignore it.
// The firmware's name in title bars ("Server Bot", "Stack-chan") and its
// short host name in Terminal's prompt ("serverbot"). Set once at boot.
void set_product(const char* title, const char* host);
const char* product_title();
const char* product_host();

void set_dark(bool dark);
// A different screen is on top: drop the header targets until it draws its own.
void forget_header();
// Tests: hold dark on or off regardless of set_dark (-1 = stop holding).
void force_dark(int dark);
bool dark();
// Bumps on every change, so screens and the face know to repaint.
std::uint32_t version();

// ---- helpers for skins and screens ---------------------------------------------

// Text that may hold "°", "↑", "↓": drawn as shapes when the font lacks them.
// Returns the width drawn. Datum: left, vertically centred on y.
int text(Canvas& cv, const std::string& s, int x, int y, Rgb colour);
int text_w(Canvas& cv, const std::string& s);
std::string fit(Canvas& cv, std::string s, int w);

// Art by name; false if it isn't there (the caller falls back to shapes).
bool blit(Canvas& cv, const char* name, int x, int y);
// A capsule stretched to w: "<name>_l", "_m", "_r".
bool blit3(Canvas& cv, const char* name, int x, int y, int w);

struct Stop {
    float at;
    Rgb c;
};
void vgrad(Canvas& cv, int x, int y, int w, int h, const Stop* stops, int n);
void hgrad(Canvas& cv, int x, int y, int w, int h, const Stop* stops, int n);

// A line through v inside the box (NaN breaks it), optionally filled under.
void plot(Canvas& cv, const std::vector<float>& v, float lo, float hi, int x, int y, int w, int h, Rgb line,
          Rgb fill, bool filled, int width = 2);
float last_value(const std::vector<float>& v);
std::string fmt_value(float v);

} // namespace stackchan::ui
