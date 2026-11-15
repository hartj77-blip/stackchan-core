// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Aqua's app screens, each the Mac OS X 10.x program it stands for:
//   player   iTunes 4: brushed metal, the LCD with the track and a diamond
//            playhead, round metal transport buttons, a volume slider
//   clock    a Dashboard clock on the desktop under the menu bar; the night
//            clock stays dark red
//   camera   Photo Booth: the metal bar with the red shutter
//   photos   iPhoto: framed thumbnails with soft shadows
//   tiles    Finder's icon view (with an icon), else square bevel buttons
//   lists    striped list rows
// `g`: Graphite (night / quiet hours): greys for the blue, status colours kept.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "skins.hpp"

namespace stackchan::ui::detail::aqua {

namespace {

constexpr int kW = 320, kH = 240;

const Rgb kText = hex(0x000000), kDim = hex(0x4A4A4A), kWhite = hex(0xFFFFFF);

const char* capsule(bool accent, bool g)
{
    return accent ? (g ? "aqua_capsule_graphite" : "aqua_capsule_blue") : "aqua_capsule_clear";
}

// A gel capsule (24 px tall) with a label.
void gel(Canvas& cv, int x, int y, int w, const char* label, bool accent, bool g, const lgfx::IFont* f = nullptr)
{
    blit3(cv, capsule(accent, g), x, y, w);
    if (label == nullptr) return;
    f = f != nullptr ? f : kAquaB13;
    const bool white = accent && !g;
    if (white) put(cv, f, label, x + w / 2, y + 13, hex(0x16407F), lgfx::textdatum_t::middle_center);
    put(cv, f, label, x + w / 2, y + 12, white ? kWhite : kText, lgfx::textdatum_t::middle_center);
}

// Close: a clear gel with an X, as in the header.
void close_gel(const Skin& s, Canvas& cv, int x, int y, bool g)
{
    gel(cv, x, y, 44, nullptr, false, g);
    s.glyph(cv, Glyph::Close, x + 22, y + 12, 12, hex(0x202020), hex(0xEDEDED));
}

void metal_bar(Canvas& cv, int y, int h)
{
    static const Stop kStops[] = {{0, hex(0xF0F0F0)}, {0.5f, hex(0xDCDCDC)}, {1, hex(0xC4C4C4)}};
    vgrad(cv, 0, y, kW, h, kStops, 3);
    cv.drawFastHLine(0, y, kW, c565(cv, hex(0x8A8A8A)));
    cv.drawFastHLine(0, y + 1, kW, c565(cv, hex(0xFAFAFA)));
}

// An engraved glyph: a white line under a dark one, as on brushed metal.
void engraved(const Skin& s, Canvas& cv, Glyph gl, int cx, int cy, int size, Rgb ground, bool enabled = true)
{
    s.glyph(cv, gl, cx, cy + 1, size, kWhite, ground);
    s.glyph(cv, gl, cx, cy, size, enabled ? hex(0x2E2E2E) : hex(0x9A9A9A), ground);
}

// The square bevel button (big touch targets): white gloss, or blue gel when chosen.
void bevel(Canvas& cv, Rect r, bool selected, bool danger, bool g)
{
    cv.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 7, c565(cv, selected || danger ? hex(0x4A6FA5) : hex(0x8C8C8C)));
    if (danger) {
        static const Stop k[] = {{0, hex(0xF7B2AA)}, {0.5f, hex(0xE0473B)}, {0.51f, hex(0xCF3428)}, {1, hex(0xF08A80)}};
        vgrad(cv, r.x + 1, r.y + 1, r.w - 2, r.h - 2, k, 4);
    } else if (selected) {
        static const Stop kB[] = {{0, hex(0xC7E2FF)}, {0.5f, hex(0x6FAEF2)}, {0.51f, hex(0x3D8BEB)}, {1, hex(0xA5DAFF)}};
        static const Stop kG[] = {{0, hex(0xE6EAEE)}, {0.5f, hex(0xA9B2BC)}, {0.51f, hex(0x8C96A1)}, {1, hex(0xC9D1D9)}};
        vgrad(cv, r.x + 1, r.y + 1, r.w - 2, r.h - 2, g ? kG : kB, 4);
    } else {
        static const Stop k[] = {{0, hex(0xFFFFFF)}, {0.5f, hex(0xF4F4F4)}, {0.51f, hex(0xE6E6E6)}, {1, hex(0xFBFBFB)}};
        vgrad(cv, r.x + 1, r.y + 1, r.w - 2, r.h - 2, k, 4);
    }
    // Round the gradient's corners back off.
    const std::uint16_t edge = c565(cv, selected || danger ? hex(0x4A6FA5) : hex(0x8C8C8C));
    cv.drawRoundRect(r.x, r.y, r.w, r.h, 7, edge);
}

} // namespace

void tile(const Skin& s, Canvas& cv, Rect r, const TileSpec& t, bool g)
{
    if (t.icon != nullptr) {
        // Finder's icon view: a white window, the icon, its name under it.
        cv.fillRect(r.x - 2, r.y - 2, r.w + 4, r.h + 4, c565(cv, kWhite));
        char name[48];
        std::snprintf(name, sizeof(name), "aqua_icon_%s_m", t.icon);
        const int iw = 42; // 36 + the shadow
        const int ix = r.x + (r.w - iw) / 2, iy = r.y + (r.h - iw - 18) / 2;
        if (!blit(cv, name, ix, iy)) blit(cv, "aqua_icon_media_folder_m", ix, iy);
        cv.setFont(kAquaB13);
        const std::string label = ellipsize(cv, t.label, r.w - 6);
        const int lw = cv.textWidth(label.c_str()) + 12, ly = iy + iw + 7;
        if (t.selected) cv.fillSmoothRoundRect(r.x + r.w / 2 - lw / 2, ly - 9, lw, 18, 9, c565(cv, g ? hex(0x6E7C8A) : hex(0x3875D7)));
        put(cv, kAquaB13, label.c_str(), r.x + r.w / 2, ly, t.selected ? kWhite : t.enabled ? kText : hex(0x9A9A9A),
            lgfx::textdatum_t::middle_center);
        return;
    }
    if (r.h < 34) {
        gel(cv, r.x, r.y + (r.h - 24) / 2, r.w, t.label, t.selected, g);
        return;
    }
    bevel(cv, r, t.selected, t.danger, g);
    const bool light = (t.selected && !g) || t.danger;
    const Rgb fg = !t.enabled ? hex(0x9A9A9A) : light ? kWhite : kText;
    int tx = r.x + r.w / 2;
    auto datum = lgfx::textdatum_t::middle_center;
    if (t.glyph != Glyph::None) {
        const Rgb ground = light ? hex(0x5A9BEE) : hex(0xEEEEEE);
        if (light) s.glyph(cv, t.glyph, r.x + 26, r.y + r.h / 2, 22, kWhite, ground);
        else if (t.glyph == Glyph::Heart && t.enabled) s.glyph(cv, t.glyph, r.x + 26, r.y + r.h / 2, 22, hex(0xE0306A), ground);
        else engraved(s, cv, t.glyph, r.x + 26, r.y + r.h / 2, 22, ground, t.enabled);
        tx = r.x + 48;
        datum = lgfx::textdatum_t::middle_left;
    } else if (t.swatch && r.w < 80) { // a narrow colour button: the chip over its name
        cv.fillSmoothCircle(r.x + r.w / 2, r.y + 19, 11, c565(cv, hex(0x6A6A6A)));
        cv.fillSmoothCircle(r.x + r.w / 2, r.y + 19, 10, c565(cv, t.swatch_rgb));
        cv.fillSmoothCircle(r.x + r.w / 2 - 2, r.y + 14, 4, c565(cv, mix(t.swatch_rgb, kWhite, 0.6f)));
        put(cv, kAquaB13, t.label, r.x + r.w / 2, r.y + r.h - 12, fg, lgfx::textdatum_t::middle_center);
        return;
    } else if (t.swatch) {
        cv.fillSmoothCircle(r.x + 15, r.y + r.h / 2, 8, c565(cv, hex(0x6A6A6A)));
        cv.fillSmoothCircle(r.x + 15, r.y + r.h / 2, 7, c565(cv, t.swatch_rgb));
        cv.fillSmoothCircle(r.x + 14, r.y + r.h / 2 - 3, 3, c565(cv, mix(t.swatch_rgb, kWhite, 0.6f)));
        tx = r.x + 28;
        datum = lgfx::textdatum_t::middle_left;
    }
    const int room = datum == lgfx::textdatum_t::middle_left ? r.x + r.w - tx - 6 : r.w - 10;
    cv.setFont(kAquaB15);
    const lgfx::IFont* lf = t.swatch ? kAqua13 : cv.textWidth(t.label) <= room ? kAquaB15 : kAquaB13;
    if (lf == kAquaB13) { // still too long: regular weight before cutting it
        cv.setFont(lf);
        if (cv.textWidth(t.label) > room) lf = kAqua13;
    }

    cv.setFont(lf);
    const std::string label = ellipsize(cv, t.label, room);
    const int ly = t.sub != nullptr && t.sub[0] != '\0' ? r.y + r.h / 2 - 8 : r.y + r.h / 2;
    if (light) put(cv, lf, label.c_str(), tx, ly + 1, hex(0x16407F), datum);
    put(cv, lf, label.c_str(), tx, ly, fg, datum);
    if (t.sub != nullptr && t.sub[0] != '\0') {
        cv.setFont(kAquaB13);
        const std::string sub = ellipsize(cv, t.sub, room);
        // On the blue gel: bold, with the label's dark shadow, so it reads.
        if (light) put(cv, kAquaB13, sub.c_str(), tx, r.y + r.h / 2 + 11, hex(0x16407F), datum);
        put(cv, kAquaB13, sub.c_str(), tx, r.y + r.h / 2 + 10, light ? kWhite : kDim, datum);
    }
}

void bevel_button(Canvas& cv, Rect r, const char* label, bool primary, bool g)
{
    bevel(cv, r, primary, false, g);
    if (label == nullptr) return;
    // 15 px bold if it fits, else 13 px, else cut.
    cv.setFont(kAquaB15);
    const lgfx::IFont* f = cv.textWidth(label) <= r.w - 10 ? kAquaB15 : kAquaB13;
    cv.setFont(f);
    const std::string l = ellipsize(cv, label, r.w - 8);
    const bool light = primary && !g;
    if (light) put(cv, f, l.c_str(), r.x + r.w / 2, r.y + r.h / 2 + 1, hex(0x16407F), lgfx::textdatum_t::middle_center);
    put(cv, f, l.c_str(), r.x + r.w / 2, r.y + r.h / 2, light ? kWhite : kText, lgfx::textdatum_t::middle_center);
}

void list_row(const Skin&, Canvas& cv, Rect r, const ListRowSpec& row, bool g)
{
    cv.fillRect(r.x, r.y, r.w, r.h, c565(cv, row.index % 2 ? (g ? hex(0xEEF0F2) : hex(0xEDF3FE)) : kWhite));
    int tx = r.x + 10;
    if (row.thumb > 0) {
        cv.drawRect(r.x + 5, r.y + 2, row.thumb + 2, row.thumb + 2, c565(cv, hex(0xA0A0A0)));
        tx = r.x + 6 + row.thumb + 8;
    } else if (row.chevron) {
        blit(cv, "aqua_icon_media_folder_m", r.x + 2, r.y + (r.h - 42) / 2);
        tx = r.x + 44;
    }
    const int right = r.x + r.w - (row.chevron ? 22 : 10);
    const Rgb fg = row.dim ? hex(0x8A8A8A) : kText;
    cv.setFont(kAqua15);
    if (row.sub.empty()) {
        const auto lines = wrap_lines(cv, row.title, right - tx, 2);
        const int y0 = r.y + r.h / 2 - (int(lines.size()) - 1) * 9;
        for (std::size_t i = 0; i < lines.size(); ++i) put(cv, kAqua15, lines[i].c_str(), tx, y0 + int(i) * 18, fg);
    } else {
        put(cv, kAqua15, ellipsize(cv, row.title, right - tx).c_str(), tx, r.y + r.h / 2 - 9, fg);
        cv.setFont(kAqua13);
        put(cv, kAqua13, ellipsize(cv, row.sub, right - tx).c_str(), tx, r.y + r.h / 2 + 10, kDim);
    }
    if (row.progress >= 0) {
        const int w = right - tx, y = r.y + r.h - 6;
        cv.fillSmoothRoundRect(tx, y, w, 4, 2, c565(cv, hex(0xC8C8C8)));
        cv.fillSmoothRoundRect(tx, y, std::max(4, int(w * std::clamp(row.progress, 0.0f, 1.0f))), 4, 2,
                               c565(cv, g ? hex(0x7E8893) : hex(0x3A7DE0)));
    }
    if (row.chevron) {
        const int cx = r.x + r.w - 13, cy = r.y + r.h / 2;
        cv.fillTriangle(cx - 3, cy - 5, cx - 3, cy + 5, cx + 4, cy, c565(cv, hex(0x7A7A7A)));
    }
    if (!row.right.empty()) put(cv, kAqua13, row.right.c_str(), right, r.y + r.h / 2, kDim, lgfx::textdatum_t::middle_right);
}

void toolbar(const Skin&, Canvas& cv, Rect r, bool)
{
    static const Stop kStops[] = {{0, hex(0xEDEDED)}, {0.5f, hex(0xD6D6D6)}, {1, hex(0xBDBDBD)}};
    vgrad(cv, r.x, r.y, r.w, r.h, kStops, 3);
    cv.drawFastHLine(r.x, r.y, r.w, c565(cv, hex(0x7A7A7A)));
    cv.drawFastHLine(r.x, r.y + 1, r.w, c565(cv, hex(0xF8F8F8)));
}

// A sheet sliding out of the window: light grey, a drop shadow, the title
// centred in bold, a round grey close button at the right.
Rect sheet(const Skin& s, Canvas& cv, Rect r, const char* title, bool)
{
    constexpr int kTitleH = 30;
    cv.fillSmoothRoundRect(r.x + 2, r.y + 4, r.w, r.h, 10, c565(cv, hex(0x555555)));
    cv.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 10, c565(cv, hex(0x8A8A8A)));
    cv.fillSmoothRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 9, c565(cv, hex(0xECECEC)));
    cv.drawFastHLine(r.x + 8, r.y + kTitleH, r.w - 16, c565(cv, hex(0xC4C4C4)));
    put(cv, kAquaB15, title, r.x + r.w / 2, r.y + kTitleH / 2 + 1, kText, lgfx::textdatum_t::middle_center);
    const int cx = r.x + r.w - 20, cy = r.y + kTitleH / 2;
    cv.fillSmoothCircle(cx, cy, 9, c565(cv, hex(0x9A9A9A)));
    s.glyph(cv, Glyph::Close, cx, cy, 9, kWhite, hex(0x9A9A9A));
    return {r.x + 8, r.y + kTitleH + 2, r.w - 16, r.h - kTitleH - 8};
}

// A sheet-like panel in the middle.
void notice(const Skin&, Canvas& cv, const char* text, bool)
{
    cv.setFont(kAquaB15);
    const int w = std::max(180, int(cv.textWidth(text)) + 40), h = 46, x = (kW - w) / 2, y = kH / 2 - h / 2;
    cv.fillSmoothRoundRect(x + 2, y + 4, w, h, 9, c565(cv, hex(0x555555)));
    cv.fillSmoothRoundRect(x, y, w, h, 9, c565(cv, hex(0x8A8A8A)));
    cv.fillSmoothRoundRect(x + 1, y + 1, w - 2, h - 2, 8, c565(cv, hex(0xF6F6F6)));
    put(cv, kAquaB15, text, kW / 2, kH / 2, kText, lgfx::textdatum_t::middle_center);
}

// ---- iTunes --------------------------------------------------------------------------

namespace {

// The LCD lozenge.
void lcd(Canvas& cv, Rect r)
{
    cv.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 10, c565(cv, hex(0x5E5E5E)));
    static const Stop kLcd[] = {{0, hex(0xD9DECA)}, {0.06f, hex(0xF3F5E7)}, {1, hex(0xD4DAC1)}};
    vgrad(cv, r.x + 2, r.y + 2, r.w - 4, r.h - 4, kLcd, 3);
    cv.drawRoundRect(r.x, r.y, r.w, r.h, 10, c565(cv, hex(0x5E5E5E)));
    cv.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 9, c565(cv, hex(0x9EA390)));
}

// The LCD's progress bar: a hollow track, the elapsed part dark, a black diamond.
void lcd_bar(Canvas& cv, int x, int y, int w, std::uint32_t pos, std::uint32_t dur, bool big)
{
    cv.fillSmoothRoundRect(x, y - 4, w, 9, 4, c565(cv, hex(0x6F7466)));
    cv.fillSmoothRoundRect(x + 1, y - 3, w - 2, 7, 3, c565(cv, hex(0xF6F8EC)));
    if (dur == 0) return;
    const int f = int(std::uint64_t(std::min(pos, dur)) * (w - 2) / dur);
    if (f > 2) cv.fillSmoothRoundRect(x + 1, y - 3, f, 7, 3, c565(cv, hex(0x7D8273)));
    const int kx = x + 1 + f, d = big ? 8 : 6;
    cv.fillTriangle(kx - d, y, kx, y - d, kx + d, y, c565(cv, hex(0x1A1A1A)));
    cv.fillTriangle(kx - d, y, kx, y + d, kx + d, y, c565(cv, hex(0x1A1A1A)));
}

} // namespace

void player(const Skin& s, Canvas& cv, const PlayerView& v, PlayerHits& hits, bool g)
{
    hits = {};
    const Rgb lcd_ink = hex(0x23261E), lcd_dim = hex(0x5B6052);
    const int ctrl_cy = v.video ? 202 : 188;
    if (v.video) {
        // Chrome only: a metal strip on top, a metal panel below.
        cv.setClipRect(0, 0, kW, 30);
        if (!blit(cv, g ? "graphite_metal" : "aqua_metal", 0, 0)) metal_bar(cv, 0, 30);
        cv.clearClipRect();
        cv.drawFastHLine(0, 30, kW, c565(cv, hex(0x6A6A6A)));
    } else if (!blit(cv, g ? "graphite_metal" : "aqua_metal", 0, 0)) {
        cv.fillScreen(c565(cv, hex(0xC0C0C0)));
    }
    // Top row: [Back] ... [i] [•••] [x]
    if (v.has_back) {
        gel(cv, 6, 4, 66, nullptr, false, g);
        cv.fillTriangle(16, 16, 23, 11, 23, 21, c565(cv, hex(0x202020)));
        put(cv, kAquaB13, "Back", 27, 16, kText);
        hits.back = {0, 0, 80, 40};
    }
    gel(cv, kW - 50 - 58, 4, 52, nullptr, false, g);
    s.glyph(cv, Glyph::More, kW - 50 - 32, 16, 14, hex(0x202020));
    hits.more = {kW - 50 - 62, 0, 58, 44};
    if (!v.video && !v.word_mode) { // the track's details, beside "..."
        gel(cv, kW - 50 - 58 - 58, 4, 52, nullptr, false, g);
        s.glyph(cv, Glyph::Info, kW - 50 - 58 - 32, 16, 13, hex(0x202020), hex(0xE8E8E8));
        hits.details = {kW - 50 - 62 - 58, 0, 58, 44};
    }
    close_gel(s, cv, kW - 50, 4, g);
    hits.close = {kW - 54, 0, 54, 44};
    if (v.video) {
        cv.setFont(kAquaB13);
        const int left = v.has_back ? 80 : 8;
        put(cv, kAquaB13, ellipsize(cv, v.title, kW - 128 - left).c_str(), left, 16, kText);
    }

    if (v.word_mode) {
        // A read-along book: the LCD across the window, the word big on it.
        const Rect l{8, 34, kW - 16, 92};
        lcd(cv, l);
        const int cx = l.x + l.w / 2, tw = l.w - 16;
        const bool note = !v.info.empty(); // Paused / Loading in place of the book
        const Rgb ic = v.info_level == Level::Crit ? hex(0xB3261E) : note ? hex(0x9A5A00) : lcd_dim;
        cv.setFont(kAqua13);
        put(cv, kAqua13, ellipsize(cv, note ? v.info : v.header, tw).c_str(), cx, l.y + 11, ic,
            lgfx::textdatum_t::middle_center);
        s.player_word(cv, Rect{l.x + 6, l.y + 20, l.w - 12, 48}, v.word, lcd_ink);
        // Books run for hours: the bar makes room for "1:23:45" / "-34:36:15".
        const std::string at = fmt_time(v.pos_ms);
        const std::string left = v.dur_ms ? "-" + fmt_time(v.dur_ms - std::min(v.pos_ms, v.dur_ms)) : "--:--";
        cv.setFont(kAqua13);
        const int lw = std::max(cv.textWidth(at.c_str()), cv.textWidth(left.c_str()));
        const int by = l.y + 80, bx = l.x + 14 + lw, bw = l.w - 2 * (14 + lw);
        put(cv, kAqua13, at.c_str(), bx - 6, by, lcd_ink, lgfx::textdatum_t::middle_right);
        put(cv, kAqua13, left.c_str(), bx + bw + 6, by, lcd_ink);
        lcd_bar(cv, bx, by, bw, v.pos_ms, v.dur_ms, v.scrubbing);
        hits.word = {0, 30, kW, by - 22 - 30};
        hits.seek = {l.x, by - 22, l.w, 40};
        hits.bar_x = bx;
        hits.bar_w = bw;
        hits.panel_y = 0;
        if (v.scrubbing) {
            const std::string t = fmt_time(v.pos_ms);
            cv.setFont(kAquaB15);
            const int knob = bx + int(std::uint64_t(std::min(v.pos_ms, v.dur_ms)) * bw / std::max<std::uint32_t>(1, v.dur_ms));
            const int w = cv.textWidth(t.c_str()) + 22, x = std::clamp(knob - w / 2, 4, kW - 4 - w);
            lcd(cv, Rect{x, by + 12, w, 26});
            put(cv, kAquaB15, t.c_str(), x + w / 2, by + 25, lcd_ink, lgfx::textdatum_t::middle_center);
        }
    } else if (!v.video) {
        // The cover in a well, the LCD beside it.
        constexpr int kCx = 9, kCy = 35, kC = kPlayerCover;
        cv.drawRect(kCx - 1, kCy - 1, kC + 2, kC + 2, c565(cv, hex(0x6A6A6A)));
        cv.drawFastHLine(kCx - 1, kCy + kC + 1, kC + 3, c565(cv, hex(0xF2F2F2)));
        cv.drawFastVLine(kCx + kC + 1, kCy - 1, kC + 3, c565(cv, hex(0xF2F2F2)));
        if (v.cover != nullptr) {
            cv.setClipRect(kCx, kCy, kC, kC);
            cv.drawJpg(v.cover, v.cover_len, kCx, kCy);
            cv.clearClipRect();
        } else {
            static const Stop kNo[] = {{0, hex(0xF4F4F4)}, {1, hex(0xC8C8C8)}};
            vgrad(cv, kCx, kCy, kC, kC, kNo, 2);
            engraved(s, cv, Glyph::Note, kCx + kC / 2, kCy + kC / 2, 46, hex(0xDDDDDD));
        }
        if (v.favorite) {
            cv.fillSmoothCircle(kCx + kC - 11, kCy + kC - 11, 10, c565(cv, kWhite));
            heart(cv, kCx + kC - 11, kCy + kC - 10, 7, c565(cv, hex(0xE0306A)));
        }
        hits.cover = {kCx - 4, kCy - 4, kC + 8, kC + 8};
        const Rect l{104, 34, 210, 92};
        lcd(cv, l);
        const int cx = l.x + l.w / 2, tw = l.w - 16;
        cv.setFont(kAqua13);
        put(cv, kAqua13, ellipsize(cv, v.header, tw).c_str(), cx, l.y + 12, lcd_dim, lgfx::textdatum_t::middle_center);
        cv.setFont(kAquaB15);
        put(cv, kAquaB15, ellipsize(cv, v.title, tw).c_str(), cx, l.y + 30, lcd_ink, lgfx::textdatum_t::middle_center);
        cv.setFont(kAqua15);
        put(cv, kAqua15, ellipsize(cv, v.artist, tw).c_str(), cx, l.y + 48, lcd_ink, lgfx::textdatum_t::middle_center);
        const Rgb ic = v.info_level == Level::Crit ? hex(0xB3261E) : v.info_level == Level::Warn ? hex(0x9A5A00) : lcd_dim;
        cv.setFont(kAqua13);
        put(cv, kAqua13, ellipsize(cv, v.info, tw).c_str(), cx, l.y + 64, ic, lgfx::textdatum_t::middle_center);
        // Elapsed, the bar, remaining (as iTunes counts down).
        const int by = l.y + 80, bx = l.x + 44, bw = l.w - 88;
        put(cv, kAqua13, fmt_time(v.pos_ms).c_str(), l.x + 38, by, lcd_ink, lgfx::textdatum_t::middle_right);
        const std::string left = v.dur_ms ? "-" + fmt_time(v.dur_ms - std::min(v.pos_ms, v.dur_ms)) : "--:--";
        put(cv, kAqua13, left.c_str(), l.x + l.w - 38, by, lcd_ink);
        lcd_bar(cv, bx, by, bw, v.pos_ms, v.dur_ms, v.scrubbing);
        hits.seek = {l.x, by - 22, l.w, 40};
        hits.bar_x = bx;
        hits.bar_w = bw;
        hits.panel_y = 0;
        if (v.scrubbing) {
            const std::string t = fmt_time(v.pos_ms);
            cv.setFont(kAquaB15);
            const int knob = bx + int(std::uint64_t(std::min(v.pos_ms, v.dur_ms)) * bw / std::max<std::uint32_t>(1, v.dur_ms));
            const int w = cv.textWidth(t.c_str()) + 22, x = std::clamp(knob - w / 2, 4, kW - 4 - w);
            lcd(cv, Rect{x, by + 12, w, 26});
            put(cv, kAquaB15, t.c_str(), x + w / 2, by + 25, lcd_ink, lgfx::textdatum_t::middle_center);
        }
    } else {
        // Video: the panel under the picture, a full-width bar.
        constexpr int kP = 140;
        cv.setClipRect(0, kP, kW, kH - kP);
        blit(cv, g ? "graphite_metal" : "aqua_metal", 0, 0);
        cv.clearClipRect();
        cv.drawFastHLine(0, kP, kW, c565(cv, hex(0x6A6A6A)));
        const Rect l{8, kP + 6, kW - 16, 26};
        lcd(cv, l);
        const int by = l.y + 13, bx = l.x + 44, bw = l.w - 88;
        put(cv, kAqua13, fmt_time(v.pos_ms).c_str(), l.x + 38, by, lcd_ink, lgfx::textdatum_t::middle_right);
        const std::string left = v.dur_ms ? "-" + fmt_time(v.dur_ms - std::min(v.pos_ms, v.dur_ms)) : "--:--";
        put(cv, kAqua13, left.c_str(), l.x + l.w - 38, by, lcd_ink);
        lcd_bar(cv, bx, by, bw, v.pos_ms, v.dur_ms, v.scrubbing);
        hits.seek = {0, kP, kW, 34};
        hits.bar_x = bx;
        hits.bar_w = bw;
        hits.panel_y = kP;
    }

    // Round metal buttons: [prev] (PLAY) [next], then the volume slider.
    const int cxs[3] = {42, 112, 182};
    const int top = v.video ? 174 : 132;
    const Rect cols[4] = {{0, top, 77, kH - top}, {77, top, 70, kH - top}, {147, top, 70, kH - top}, {217, top, 103, kH - top}};
    for (int i = 0; i < 4; ++i) hits.ctrl[i] = cols[i];
    for (int i = 0; i < 3; ++i) {
        const bool primary = v.controls[i] == Glyph::Play || v.controls[i] == Glyph::Pause;
        const bool big = primary && !v.video;
        if (big) blit(cv, "aqua_round_l", cxs[i] - 33, ctrl_cy - 33);
        else blit(cv, "aqua_round_s", cxs[i] - 26, ctrl_cy - 26);
        engraved(s, cv, v.controls[i], cxs[i] + (v.controls[i] == Glyph::Play ? 2 : 0), ctrl_cy, big ? 24 : 18,
                 hex(0xE6E6E6), v.enabled[i]);
    }
    // Volume: quiet speaker, slider, loud speaker; the level under it.
    const int sy = ctrl_cy, sx = 238, sw = 62;
    engraved(s, cv, v.volume == 0 ? Glyph::Mute : Glyph::Speaker, 226, sy, 13, hex(0xC4C4C4));
    cv.fillSmoothRoundRect(sx, sy - 3, sw, 6, 3, c565(cv, hex(0x7A7A7A)));
    cv.fillSmoothRoundRect(sx + 1, sy - 2, sw - 2, 4, 2, c565(cv, hex(0xE4E4E4)));
    const int fx = int((sw - 16) * std::clamp(v.volume, 0, 100) / 100.0f);
    cv.fillSmoothRoundRect(sx + 1, sy - 2, std::max(fx + 8, 4), 4, 2, c565(cv, g ? hex(0xA3AEB9) : hex(0x6FA6EE)));
    blit(cv, g ? "aqua_thumb_graphite" : "aqua_thumb_blue", sx + fx, sy - 12);
    char vol[24];
    std::snprintf(vol, sizeof(vol), "%d", v.volume);
    put(cv, kAquaB13, vol, sx + sw / 2, sy + 22, hex(0x2E2E2E), lgfx::textdatum_t::middle_center);
}

// ---- a Dashboard clock on the desktop --------------------------------------------------

namespace {

void menubar(Canvas& cv, const char* app)
{
    static const Stop kStops[] = {{0, hex(0xFFFFFF)}, {1, hex(0xE4E4E4)}};
    vgrad(cv, 0, 0, kW, 22, kStops, 2);
    cv.drawFastHLine(0, 22, kW, c565(cv, hex(0x8A8A8A)));
    const std::uint16_t ink = c565(cv, hex(0x1C1C1C));
    cv.fillSmoothRoundRect(8, 5, 13, 12, 3, ink);
    cv.fillRect(11, 9, 2, 2, c565(cv, kWhite));
    cv.fillRect(16, 9, 2, 2, c565(cv, kWhite));
    cv.fillRect(12, 13, 5, 1, c565(cv, kWhite));
    put(cv, kAquaB13, app, 28, 11, kText);
}

void dash_clock(Canvas& cv, const std::tm& t, int cx, int cy, int r)
{
    constexpr float kPi = 3.14159265f;
    cv.fillSmoothCircle(cx + 2, cy + 4, r + 4, c565(cv, hex(0x0B2350)));      // shadow on the desktop
    cv.fillSmoothCircle(cx, cy, r + 4, c565(cv, hex(0x3A3A3A)));             // rim
    cv.fillSmoothCircle(cx, cy, r + 3, c565(cv, hex(0xD8D8D8)));
    cv.fillSmoothCircle(cx, cy + 1, r + 1, c565(cv, hex(0x9C9C9C)));
    cv.fillSmoothCircle(cx, cy, r, c565(cv, hex(0xFFFFFF)));                 // face
    for (int i = 0; i < 60; ++i) {
        const float a = i * kPi / 30;
        const bool hour = i % 5 == 0;
        spoke(cv, cx, cy, a, r - (hour ? 9 : 5), r - 3, hour ? 1.4f : 0.5f, c565(cv, hour ? hex(0x1A1A1A) : hex(0x8A8A8A)));
    }
    static const char* const kNum[] = {"12", "3", "6", "9"};
    for (int i = 0; i < 4; ++i) {
        const float a = i * kPi / 2;
        put(cv, kAquaB15, kNum[i], cx + int(std::sin(a) * (r - 20)), cy - int(std::cos(a) * (r - 20)), hex(0x1A1A1A),
            lgfx::textdatum_t::middle_center);
    }
    spoke(cv, cx, cy, ((t.tm_hour % 12) + t.tm_min / 60.0f) * kPi / 6, -6, r * 0.5f, 3.2f, c565(cv, hex(0x1A1A1A)));
    spoke(cv, cx, cy, t.tm_min * kPi / 30, -8, r * 0.8f, 2.2f, c565(cv, hex(0x1A1A1A)));
    cv.fillSmoothCircle(cx, cy, 4, c565(cv, hex(0xD42A20)));
}

// White text with a soft dark shadow, for the desktop.
void lit(Canvas& cv, const lgfx::IFont* f, const char* s, int x, int y, lgfx::textdatum_t d = lgfx::textdatum_t::middle_left)
{
    put(cv, f, s, x + 1, y + 2, hex(0x0B2350), d);
    put(cv, f, s, x, y, kWhite, d);
}

} // namespace

void clock(const Skin& s, Canvas& cv, const ClockView& v, ClockHits& hits, bool g)
{
    if (v.night || !v.valid) {
        s.Skin::clock(cv, v, hits);
        return;
    }
    hits = {};
    if (!blit(cv, g ? "graphite_desktop" : "aqua_desktop", 0, 0)) cv.fillScreen(c565(cv, hex(0x2C6FD8)));
    menubar(cv, "Clock");
    if (v.weather_w > 0) {
        hits.weather = {kW - v.weather_w - 8, 2, v.weather_w, 18};
        hits.weather_fg = hex(0x1C1C1C);
        hits.weather_bg = hex(0xF0F0F0);
    }
    const bool bar = !v.ambient;
    char date[64];
    std::snprintf(date, sizeof(date), "%s %d", month_name(v.t.tm_mon), v.t.tm_mday);
    if (v.analog) {
        dash_clock(cv, v.t, 92, bar ? 108 : 124, bar ? 70 : 80);
        const int x = 178;
        lit(cv, kAquaB15, day_name(v.t.tm_wday), x, 50);
        cv.setFont(kAquaB26);
        lit(cv, cv.textWidth(date) <= kW - x - 4 ? kAquaB26 : kAquaB15, date, x, 76);
        if (!v.line.empty()) {
            cv.setFont(kAqua13);
            const auto lines = wrap_lines(cv, v.line, kW - x - 8, 3);
            for (std::size_t i = 0; i < lines.size(); ++i) lit(cv, kAqua13, lines[i].c_str(), x, 108 + int(i) * 17);
        }
    } else {
        const std::string t = hm(v.t, v.h24);
        cv.setFont(kAquaClock);
        const int tw = cv.textWidth(t.c_str());
        const int tx = kW / 2 - (v.h24 ? 0 : 14);
        lit(cv, kAquaClock, t.c_str(), tx, bar ? 82 : 96, lgfx::textdatum_t::middle_center);
        if (!v.h24) lit(cv, kAquaB15, v.t.tm_hour < 12 ? "AM" : "PM", tx + tw / 2 + 6, bar ? 62 : 76);
        char full[96];
        std::snprintf(full, sizeof(full), "%s, %s", day_name(v.t.tm_wday), date);
        lit(cv, kAquaB15, full, kW / 2, bar ? 132 : 148, lgfx::textdatum_t::middle_center);
        if (!v.line.empty()) {
            cv.setFont(kAqua13);
            lit(cv, kAqua13, ellipsize(cv, v.line, kW - 20).c_str(), kW / 2, bar ? 156 : 174, lgfx::textdatum_t::middle_center);
        }
    }
    if (!bar) {
        if (!v.alarm.empty()) lit(cv, kAquaB13, ("Alarm " + v.alarm).c_str(), kW / 2, 216, lgfx::textdatum_t::middle_center);
        return;
    }
    // A metal bar: [Alarms  Mon 5:30 AM] [gear] [x]. Alarms is what people
    // come here for, so it's the blue one; Close is plain.
    constexpr int kY = 194;
    toolbar(s, cv, Rect{0, kY, kW, kH - kY}, g);
    gel(cv, 8, kY + 11, 202, nullptr, true, g);
    const bool white = !g;
    // White on the blue gel, with the gel's dark shadow under it (bold so it reads).
    if (white) put(cv, kAquaB13, "Alarms", 22, kY + 24, hex(0x16407F));
    put(cv, kAquaB13, "Alarms", 22, kY + 23, white ? hex(0xFFFFFF) : kText);
    cv.setFont(kAquaB13);
    const std::string when = ellipsize(cv, v.alarm.empty() ? "none on" : v.alarm, 120);
    if (white) put(cv, kAquaB13, when.c_str(), 198, kY + 24, hex(0x16407F), lgfx::textdatum_t::middle_right);
    put(cv, kAquaB13, when.c_str(), 198, kY + 23, white ? hex(0xFFFFFF) : hex(0x2E3540), lgfx::textdatum_t::middle_right);
    gel(cv, 218, kY + 11, 44, nullptr, false, g);
    s.glyph(cv, Glyph::Gear, 240, kY + 23, 16, hex(0x2E2E2E), hex(0xEDEDED));
    close_gel(s, cv, 268, kY + 11, g);
    hits.alarms = {0, kY - 4, 214, kH - kY + 4};
    hits.gear = {214, kY - 4, 52, kH - kY + 4};
    hits.close = {266, kY - 4, kW - 266, kH - kY + 4};
}

// ---- Photo Booth ------------------------------------------------------------------------

void camera(const Skin& s, Canvas& cv, const CameraView& v, CameraHits& hits, bool g)
{
    hits = {};
    constexpr int kBar = 190;
    if (!v.live) {
        if (!blit(cv, g ? "graphite_metal" : "aqua_metal", 0, 0)) cv.fillScreen(c565(cv, hex(0xC0C0C0)));
        put(cv, kAquaB15, v.message != nullptr ? v.message : "Camera off", kW / 2, kBar / 2, hex(0x2E2E2E),
            lgfx::textdatum_t::middle_center);
    }
    cv.setClipRect(0, kBar, kW, kH - kBar);
    blit(cv, g ? "graphite_metal" : "aqua_metal", 0, 0);
    cv.clearClipRect();
    cv.drawFastHLine(0, kBar, kW, c565(cv, hex(0x5A5A5A)));
    cv.drawFastHLine(0, kBar + 1, kW, c565(cv, hex(0xE8E8E8)));
    gel(cv, 10, kBar + 14, 84, "Photos", false, g, kAquaB15);
    hits.photos = {0, kBar - 6, 104, kH - kBar + 6};
    close_gel(s, cv, kW - 56, kBar + 14, g);
    hits.close = {kW - 66, kBar - 6, 66, kH - kBar + 6};
    // The shutter, up in the bar: red, with the camera on it.
    blit(cv, "aqua_shutter", kW / 2 - 32, kBar - 10);
    s.glyph(cv, Glyph::Camera, kW / 2, kBar + 22, 20, kWhite, hex(0xD02A20));
    if (v.shutter && v.countdown == 0) hits.shutter = {kW / 2 - 50, kBar - 30, 100, kH - kBar + 30};
    if (v.countdown > 0) {
        char d[2] = {char('0' + v.countdown), 0};
        lit(cv, kAquaClock, d, kW / 2, kBar / 2, lgfx::textdatum_t::middle_center);
    } else if (v.countdown < 0) {
        lit(cv, kAquaB26, "Smile!", kW / 2, 28, lgfx::textdatum_t::middle_center);
    } else if (v.notice != nullptr) {
        notice(s, cv, v.notice, g);
    } else if (v.shutter) {
        lit(cv, kAqua13, "Tap the red button, or pat my head", kW / 2, 14, lgfx::textdatum_t::middle_center);
    }
}

// ---- iPhoto ------------------------------------------------------------------------------

void gallery(const Skin& s, Canvas& cv, const GalleryView& v, GalleryHits& hits, bool g)
{
    hits = {};
    static const Stop kBg[] = {{0, hex(0xF6F6F6)}, {1, hex(0xDEDEDE)}};
    vgrad(cv, 0, 0, kW, kH, kBg, 2);
    s.header(cv, HeaderSpec{v.title, v.back, true, nullptr, Level::Unknown, "photobooth"});
    if (v.message != nullptr) {
        put(cv, kAqua15, v.message, kW / 2, 130, kDim, lgfx::textdatum_t::middle_center);
        return;
    }
    constexpr int kCellW = 104, kCellH = 88, kX0 = 4, kY0 = 36;
    for (int i = 0; i < v.count && i < 6; ++i) {
        const int x = kX0 + (i % 3) * kCellW, y = kY0 + (i / 3) * kCellH;
        const int fx = x + (kCellW - v.thumb_w) / 2 - 3, fy = y + 3;
        cv.fillRect(fx + 2, fy + 3, v.thumb_w + 6, v.thumb_h + 6, c565(cv, hex(0xA9A9A9))); // shadow
        cv.fillRect(fx, fy, v.thumb_w + 6, v.thumb_h + 6, c565(cv, kWhite));
        cv.drawRect(fx, fy, v.thumb_w + 6, v.thumb_h + 6, c565(cv, hex(0xC4C4C4)));
        hits.image[i] = {fx + 3, fy + 3, v.thumb_w, v.thumb_h};
        if (v.names != nullptr && std::size_t(i) < v.names->size()) {
            cv.setFont(kAqua13);
            put(cv, kAqua13, ellipsize(cv, photo_caption((*v.names)[std::size_t(i)]), kCellW - 4).c_str(), x + kCellW / 2,
                fy + v.thumb_h + 16, kDim, lgfx::textdatum_t::middle_center);
        }
    }
    if (v.pages > 1) {
        constexpr int kY = kH - 20;
        toolbar(s, cv, Rect{0, kY, kW, 20}, g);
        char p[64];
        std::snprintf(p, sizeof(p), "%d of %d  -  swipe for more", v.page + 1, v.pages);
        put(cv, kAqua13, p, kW / 2, kY + 10, kDim, lgfx::textdatum_t::middle_center);
    }
}

} // namespace stackchan::ui::detail::aqua

namespace stackchan::ui::detail::aqua {

// The Mac's volume overlay: a dark rounded square mid-screen, the symbol,
// sixteen segments.
bool level(const Skin& s, Canvas& cv, bool light, int pct)
{
    constexpr int kS = 150, x = (kW - kS) / 2, y = 44;
    cv.fillSmoothRoundRect(x, y, kS, kS, 22, c565(cv, hex(0x2A2A2C)));
    cv.fillSmoothRoundRect(x + 1, y + 1, kS - 2, kS - 2, 21, c565(cv, hex(0x3A3A3D)));
    s.glyph(cv, light ? Glyph::Sun : pct == 0 ? Glyph::Mute : Glyph::Speaker, kW / 2, y + 62, 64, kWhite, hex(0x3A3A3D));
    const int n = (std::clamp(pct, 0, 100) * 16 + 50) / 100;
    for (int i = 0; i < 16; ++i) {
        cv.fillRect(x + 15 + i * 7, y + kS - 26, 5, 8, c565(cv, i < n ? kWhite : hex(0x1E1E20)));
    }
    return true;
}

} // namespace stackchan::ui::detail::aqua
