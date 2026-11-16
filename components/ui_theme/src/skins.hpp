// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <initializer_list>
#include <vector>

#include "ui_theme/theme.hpp"

// The four skins (one file each) and what they share.
namespace stackchan::ui::detail {

const Skin& default_skin();
const Skin& aqua_skin(bool graphite);
const Skin& luna_skin();
const Skin& terminal_skin();

// One list of apps, then places (up to 4), for a skin that shows them
// together (Default's grid, Terminal's list).
struct LauncherItem {
    const AppView* app = nullptr;     // either this
    const PlaceView* place = nullptr; // or this
    const char* label() const { return app != nullptr ? app->label : place->label; }
    const char* icon() const { return app != nullptr ? app->icon : place->icon; }
};
std::vector<LauncherItem> launcher_items(const std::vector<AppView>& apps, const std::vector<PlaceView>& places);
// Starts a page of `items` (first index `from`): hits.first / count / pages.
void launcher_page(LauncherHits& hits, const std::vector<LauncherItem>& items, std::size_t from, int per_page);
// Where item `it` went on the page.
void launcher_hit(LauncherHits& hits, const LauncherItem& it, Rect r);

// Generated LVGL fonts (fonts/*.c), used through lgfx::LVGLfont.
extern const lgfx::IFont* const kAqua15;
extern const lgfx::IFont* const kAqua13;
extern const lgfx::IFont* const kAquaB15;
extern const lgfx::IFont* const kAquaB13;
extern const lgfx::IFont* const kAquaB26;
extern const lgfx::IFont* const kLuna13;
extern const lgfx::IFont* const kLuna15;
extern const lgfx::IFont* const kLunaB13;
extern const lgfx::IFont* const kLunaB24;
extern const lgfx::IFont* const kLunaTitle;
extern const lgfx::IFont* const kTerm16;
extern const lgfx::IFont* const kTerm32;
extern const lgfx::IFont* const kAquaClock; // digits, ":", AM / PM
extern const lgfx::IFont* const kLunaClock;
extern const lgfx::IFont* const kWord44; // the read-along word (ASCII), DejaVu Sans Condensed Bold
extern const lgfx::IFont* const kTerm48;
// The reading page's fonts: step 0..4 = 22 / 30 / 44 / 60 / 80 px (Serif to 60).
const lgfx::IFont* read_font(bool serif, int step);

// What the last header() drew, as finger targets (Skin::close_hit() etc.
// return these): a button that isn't drawn can't be hit.
struct HeaderHits {
    Rect back, close, action;
};
HeaderHits& header_hits();
// A drawn button's touch area: at least 44 x 44 around it, on the screen.
Rect finger(Rect drawn);

inline Rgb hex(std::uint32_t v)
{
    return {static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v)};
}

// Text with an explicit font and datum (lgfx state is per canvas: set it all).
void put(Canvas& cv, const lgfx::IFont* f, const char* s, int x, int y, Rgb c,
         lgfx::textdatum_t datum = lgfx::textdatum_t::middle_left);

// The strip line's glyph, about 12 x 16 around (cx, cy): a quaver while
// playing, two bars when paused, nothing for None.
void line_glyph(Canvas& cv, HudView::LineIcon icon, int cx, int cy, Rgb c);

// Luna's message icons (error / warning / info / ok), 16 px around (cx, cy).
void luna_xp_icon(Canvas& cv, int cx, int cy, Level l);
// "IMG_20260928_185403.jpg" -> "Sep 28 6:54 PM" (else the name without ".jpg").
std::string photo_caption(const std::string& name);

// The themes' own characters (faces.cpp).
bool paperclip_face(Canvas& cv, const FaceView& v); // WinXP
bool orb_face(Canvas& cv, const FaceView& v);       // Mac

// Shared by the skins' app screens (skin_common.cpp).
void thick(Canvas& cv, int x0, int y0, int x1, int y1, int t, std::uint16_t col);
std::string fmt_time(std::uint32_t ms);
std::string ellipsize(Canvas& cv, std::string s, int w); // in the canvas's current font
std::vector<std::string> wrap_lines(Canvas& cv, const std::string& text, int w, int max_lines);
void heart(Canvas& cv, int cx, int cy, int r, std::uint16_t col);
// The read-along word centred in r in the first of `sizes` it fits (Skin::player_word).
void draw_word(Canvas& cv, Rect r, const std::string& word, Rgb ink, std::initializer_list<const lgfx::IFont*> sizes);
void draw_word(Canvas& cv, Rect r, const std::string& word, Rgb ink, const lgfx::IFont* const* sizes, std::size_t n_sizes);
int line_height(const lgfx::IFont* f);
void shape(Canvas& cv, Glyph g, int cx, int cy, int size, Rgb c, Rgb hole);
const char* day_name(int wday);
const char* month_name(int mon);
std::string hm(const std::tm& t, bool h24);
void spoke(Canvas& cv, int cx, int cy, float a, float r0, float r1, float half_w, std::uint16_t col);

// Each theme's app screens (<theme>_apps.cpp); the skin classes forward to them.
#define STACKCHAN_APP_SCREENS                                                                   \
    void tile(const Skin& s, Canvas& cv, Rect r, const TileSpec& t);                             \
    void list_row(const Skin& s, Canvas& cv, Rect r, const ListRowSpec& row);                    \
    void toolbar(const Skin& s, Canvas& cv, Rect r);                                             \
    void notice(const Skin& s, Canvas& cv, const char* text);                                    \
    void player(const Skin& s, Canvas& cv, const PlayerView& v, PlayerHits& hits);               \
    void clock(const Skin& s, Canvas& cv, const ClockView& v, ClockHits& hits);                  \
    void camera(const Skin& s, Canvas& cv, const CameraView& v, CameraHits& hits);               \
    void gallery(const Skin& s, Canvas& cv, const GalleryView& v, GalleryHits& hits);            \
    Rect sheet(const Skin& s, Canvas& cv, Rect r, const char* title);
namespace luna {
STACKCHAN_APP_SCREENS
bool level(const Skin& s, Canvas& cv, bool light, int pct);
}
namespace aqua { // g: Graphite
void tile(const Skin& s, Canvas& cv, Rect r, const TileSpec& t, bool g);
void bevel_button(Canvas& cv, Rect r, const char* label, bool primary, bool g);
bool level(const Skin& s, Canvas& cv, bool light, int pct);
void list_row(const Skin& s, Canvas& cv, Rect r, const ListRowSpec& row, bool g);
void toolbar(const Skin& s, Canvas& cv, Rect r, bool g);
void notice(const Skin& s, Canvas& cv, const char* text, bool g);
void player(const Skin& s, Canvas& cv, const PlayerView& v, PlayerHits& hits, bool g);
void clock(const Skin& s, Canvas& cv, const ClockView& v, ClockHits& hits, bool g);
void camera(const Skin& s, Canvas& cv, const CameraView& v, CameraHits& hits, bool g);
void gallery(const Skin& s, Canvas& cv, const GalleryView& v, GalleryHits& hits, bool g);
Rect sheet(const Skin& s, Canvas& cv, Rect r, const char* title, bool g);
}
namespace term {
STACKCHAN_APP_SCREENS
void glyph(Canvas& cv, Glyph g, int cx, int cy, int size, Rgb c);
void picture(Canvas& cv, Rect r);
bool level(const Skin& s, Canvas& cv, bool light, int pct);
}
#undef STACKCHAN_APP_SCREENS

// The overrides a skin class adds to use its theme's app screens.
#define STACKCHAN_APP_OVERRIDES(ns)                                                                                  \
    void tile(Canvas& cv, Rect r, const TileSpec& t) const override { ns::tile(*this, cv, r, t); }                 \
    void list_row(Canvas& cv, Rect r, const ListRowSpec& row) const override { ns::list_row(*this, cv, r, row); }  \
    void toolbar(Canvas& cv, Rect r) const override { ns::toolbar(*this, cv, r); }                                 \
    void notice(Canvas& cv, const char* text) const override { ns::notice(*this, cv, text); }                      \
    void player(Canvas& cv, const PlayerView& v, PlayerHits& h) const override { ns::player(*this, cv, v, h); }    \
    void clock(Canvas& cv, const ClockView& v, ClockHits& h) const override { ns::clock(*this, cv, v, h); }        \
    void camera(Canvas& cv, const CameraView& v, CameraHits& h) const override { ns::camera(*this, cv, v, h); }    \
    void gallery(Canvas& cv, const GalleryView& v, GalleryHits& h) const override { ns::gallery(*this, cv, v, h); } \
    bool level(Canvas& cv, bool light, int pct) const override { return ns::level(*this, cv, light, pct); }        \
    Rect sheet(Canvas& cv, Rect r, const char* title) const override { return ns::sheet(*this, cv, r, title); }

} // namespace stackchan::ui::detail
