// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Luna's app screens, each the XP program it stands for:
//   player   Windows Media Player's Now Playing: the dark visualisation pane
//            with the cover and the track, the blue transport bar with a
//            big glossy Play orb, round skips, a volume slider
//   clock    the Date and Time dialog: a month calendar, an analog clock
//            with the time in a spin box, OK; the night clock stays dark red
//   camera   a camera window: title bar, a toolbar of XP buttons
//   photos   My Pictures in Thumbnails view, with a status bar
//   tiles    Explorer's icon view (with an icon), else XP push buttons
//   lists    Explorer's details view

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "skins.hpp"

namespace stackchan::ui::detail::luna {

namespace {

constexpr int kW = 320, kH = 240, kBarH = 36; // as skin_luna.cpp

const Rgb kBeige = hex(0xECE9D8), kText = hex(0x000000), kDim = hex(0x6D6D6D), kSel = hex(0x316AC5);
const Rgb kWhite = hex(0xFFFFFF), kFrame = hex(0xD0D0BF), kBlueText = hex(0x0A246A);

void groupbox(Canvas& cv, int x, int y, int w, int h, const char* label)
{
    cv.drawRoundRect(x, y + 7, w, h - 7, 3, c565(cv, kFrame));
    cv.setFont(kLunaB13);
    cv.fillRect(x + 6, y, int(cv.textWidth(label)) + 6, 14, c565(cv, kBeige));
    put(cv, kLunaB13, label, x + 9, y + 7, hex(0x0046D5));
}

// XP's sunken edit box.
void edit_box(Canvas& cv, int x, int y, int w, int h)
{
    cv.fillRect(x, y, w, h, c565(cv, kWhite));
    cv.drawRect(x, y, w, h, c565(cv, hex(0x7F9DB9)));
}

// A balloon tip: yellow, black edge, an icon, bold title, a line.
void balloon(Canvas& cv, int x, int y, int w, int h, const char* title, const char* body, Level icon)
{
    cv.fillSmoothRoundRect(x, y, w, h, 7, c565(cv, hex(0x000000)));
    cv.fillSmoothRoundRect(x + 1, y + 1, w - 2, h - 2, 6, c565(cv, hex(0xFFFFE1)));
    luna_xp_icon(cv, x + 14, y + 14, icon);
    put(cv, kLunaB13, title, x + 27, y + 14, kText);
    if (body != nullptr && body[0] != '\0') put(cv, kLuna13, body, x + 10, y + h - 13, kText);
}

const char* icon_name(const char* prefix, const char* icon, const char* size, char (&buf)[48])
{
    std::snprintf(buf, sizeof(buf), "%s%s%s", prefix, icon, size);
    return buf;
}

} // namespace

// ---- small pieces ------------------------------------------------------------

void tile(const Skin& s, Canvas& cv, Rect r, const TileSpec& t)
{
    if (t.icon != nullptr) {
        // Explorer's icon view: white, an icon, the name under it; the gaps
        // between tiles are white too, so it reads as one folder window.
        cv.fillRect(r.x - 2, r.y - 2, r.w + 4, r.h + 4, c565(cv, kWhite));
        char name[48];
        const bool wide = r.w >= 150;
        const int iw = 38; // 32 + the shadow
        const int ix = wide ? r.x + 4 : r.x + (r.w - iw) / 2, iy = wide ? r.y + (r.h - iw) / 2 : r.y + (r.h - iw - 18) / 2;
        if (!blit(cv, icon_name("luna_icon_", t.icon, "_m", name), ix, iy)) blit(cv, "luna_icon_media_folder_m", ix, iy);
        cv.setFont(kLunaB13);
        const int tx = wide ? r.x + 44 : r.x + r.w / 2, room = wide ? r.w - 48 : r.w - 6;
        const std::string label = ellipsize(cv, t.label, room);
        const int lw = cv.textWidth(label.c_str()) + 6, ly = wide ? r.y + r.h / 2 - (t.sub ? 8 : 0) : iy + iw + 7;
        if (t.selected) {
            cv.fillRect(wide ? tx - 3 : tx - lw / 2, ly - 8, lw, 16, c565(cv, kSel));
        }
        put(cv, kLunaB13, label.c_str(), tx, ly, t.selected ? kWhite : t.enabled ? kText : hex(0xA0A0A0),
            wide ? lgfx::textdatum_t::middle_left : lgfx::textdatum_t::middle_center);
        if (wide && t.sub != nullptr) put(cv, kLuna13, t.sub, tx, ly + 16, kDim);
        return;
    }
    // An XP push button; chosen = held down (darker, inset), danger = a red word.
    static const Stop kUp[] = {{0, hex(0xFFFFFF)}, {0.85f, hex(0xECEBE6)}, {1, hex(0xD6D0C5)}};
    static const Stop kDown[] = {{0, hex(0xD1CCC1)}, {0.2f, hex(0xE3E2DA)}, {1, hex(0xEFEEE8)}};
    cv.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 3, c565(cv, hex(0x003C74)));
    vgrad(cv, r.x + 1, r.y + 1, r.w - 2, r.h - 2, t.selected ? kDown : kUp, 3);
    if (t.selected) {
        cv.drawRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, c565(cv, hex(0xF8B636)));
        cv.drawRect(r.x + 2, r.y + 2, r.w - 4, r.h - 4, c565(cv, hex(0xFDD889)));
    }
    const Rgb fg = !t.enabled ? hex(0xA0A0A0) : t.danger ? hex(0xC81E1E) : kText;
    int tx = r.x + r.w / 2;
    auto datum = lgfx::textdatum_t::middle_center;
    if (t.glyph != Glyph::None) {
        const Rgb gc = !t.enabled ? hex(0xA0A0A0) : t.danger ? hex(0xC81E1E) : t.glyph == Glyph::Heart ? hex(0xE0306A) : hex(0x1F4FBF);
        s.glyph(cv, t.glyph, r.x + 26, r.y + r.h / 2, 22, gc, t.selected ? hex(0xE3E2DA) : hex(0xF2F1EC));
        tx = r.x + 48;
        datum = lgfx::textdatum_t::middle_left;
    } else if (t.swatch && r.w < 80) { // a narrow colour button: the chip over its name
        cv.fillRect(r.x + r.w / 2 - 10, r.y + 8, 20, 20, c565(cv, hex(0x7F9DB9)));
        cv.fillRect(r.x + r.w / 2 - 9, r.y + 9, 18, 18, c565(cv, t.swatch_rgb));
        put(cv, kLunaB13, t.label, r.x + r.w / 2, r.y + r.h - 13, kText, lgfx::textdatum_t::middle_center);
        return;
    } else if (t.swatch) {
        cv.fillRect(r.x + 7, r.y + r.h / 2 - 7, 14, 14, c565(cv, hex(0x7F9DB9)));
        cv.fillRect(r.x + 8, r.y + r.h / 2 - 6, 12, 12, c565(cv, t.swatch_rgb));
        tx = r.x + 27;
        datum = lgfx::textdatum_t::middle_left;
    }
    const int room = datum == lgfx::textdatum_t::middle_left ? r.x + r.w - tx - 4 : r.w - 8;
    if (t.swatch) { // scene names are long: regular weight
        const lgfx::IFont* f = kLuna13;
        cv.setFont(f);
        put(cv, f, ellipsize(cv, t.label, room).c_str(), tx, r.y + r.h / 2, fg, datum);
        return;
    }
    cv.setFont(kLunaB13);
    if (t.sub != nullptr && t.sub[0] != '\0') {
        put(cv, kLunaB13, ellipsize(cv, t.label, room).c_str(), tx, r.y + r.h / 2 - 8, fg, datum);
        cv.setFont(kLuna13);
        put(cv, kLuna13, ellipsize(cv, t.sub, room).c_str(), tx, r.y + r.h / 2 + 9, kDim, datum);
    } else {
        // A long name on a narrow button: regular weight before cutting it.
        const lgfx::IFont* f = cv.textWidth(t.label) <= room ? kLunaB13 : kLuna13;
        cv.setFont(f);
        put(cv, f, ellipsize(cv, t.label, room).c_str(), tx, r.y + r.h / 2, fg, datum);
    }
}

void list_row(const Skin&, Canvas& cv, Rect r, const ListRowSpec& row)
{
    cv.fillRect(r.x, r.y, r.w, r.h, c565(cv, kWhite));
    cv.drawFastHLine(r.x, r.y + r.h - 1, r.w, c565(cv, hex(0xEFEDE4)));
    int tx = r.x + 8;
    if (row.thumb > 0) {
        cv.drawRect(r.x + 5, r.y + 2, row.thumb + 2, row.thumb + 2, c565(cv, kFrame));
        tx = r.x + 6 + row.thumb + 8;
    } else if (row.chevron) {
        blit(cv, "luna_icon_media_folder_s", r.x + 3, r.y + (r.h - 26) / 2);
        tx = r.x + 30;
    }
    const int right = r.x + r.w - 8;
    const Rgb fg = row.dim ? hex(0x808080) : kText;
    cv.setFont(kLuna15);
    if (row.sub.empty()) {
        const auto lines = wrap_lines(cv, row.title, right - tx, 2);
        const int y0 = r.y + r.h / 2 - (int(lines.size()) - 1) * 9;
        for (std::size_t i = 0; i < lines.size(); ++i) put(cv, kLuna15, lines[i].c_str(), tx, y0 + int(i) * 18, fg);
    } else {
        put(cv, kLuna15, ellipsize(cv, row.title, right - tx).c_str(), tx, r.y + r.h / 2 - 9, fg);
        cv.setFont(kLuna13);
        put(cv, kLuna13, ellipsize(cv, row.sub, right - tx).c_str(), tx, r.y + r.h / 2 + 10, kDim);
    }
    if (row.progress >= 0) {
        const int w = std::min(120, right - tx), y = r.y + r.h - 8;
        cv.drawRect(tx, y, w, 6, c565(cv, hex(0x686868)));
        static const Stop kBlock[] = {{0, hex(0xB9F0B9)}, {0.45f, hex(0x3CC43C)}, {1, hex(0x1E9E1E)}};
        const int blocks = int((w - 4) * std::clamp(row.progress, 0.0f, 1.0f)) / 6;
        for (int k = 0; k < blocks; ++k) vgrad(cv, tx + 2 + k * 6, y + 1, 4, 4, kBlock, 3);
    }
    if (!row.right.empty()) put(cv, kLuna13, row.right.c_str(), right, r.y + r.h / 2, kDim, lgfx::textdatum_t::middle_right);
}

void toolbar(const Skin&, Canvas& cv, Rect r)
{
    static const Stop kBar[] = {{0, hex(0xFBFAF6)}, {0.5f, hex(0xEFEDE2)}, {1, hex(0xDCD8C6)}};
    vgrad(cv, r.x, r.y, r.w, r.h, kBar, 3);
    cv.drawFastHLine(r.x, r.y, r.w, c565(cv, hex(0xACA899)));
    cv.drawFastHLine(r.x, r.y + 1, r.w, c565(cv, kWhite));
}

// A small XP window: the blue title bar with its red close box, a beige body.
Rect sheet(const Skin& s, Canvas& cv, Rect r, const char* title)
{
    constexpr int kTitleH = 28;
    cv.fillRect(r.x, r.y, r.w, r.h, c565(cv, hex(0x0831D9)));
    static const Stop kTitle[] = {{0, hex(0x0997FF)}, {0.1f, hex(0x0053EE)}, {0.9f, hex(0x0066FF)}, {1, hex(0x003DD7)}};
    vgrad(cv, r.x, r.y, r.w, kTitleH, kTitle, 4);
    put(cv, kLunaB13, title, r.x + 10, r.y + kTitleH / 2, kWhite);
    const int bx = r.x + r.w - 26, by = r.y + 4;
    cv.fillSmoothRoundRect(bx, by, 21, 21, 3, c565(cv, kWhite));
    cv.fillSmoothRoundRect(bx + 1, by + 1, 19, 19, 3, c565(cv, hex(0xE0512B)));
    s.glyph(cv, Glyph::Close, bx + 10, by + 10, 11, kWhite, hex(0xE0512B));
    cv.fillRect(r.x + 3, r.y + kTitleH, r.w - 6, r.h - kTitleH - 3, c565(cv, kBeige));
    return {r.x + 9, r.y + kTitleH + 5, r.w - 18, r.h - kTitleH - 12};
}

void notice(const Skin&, Canvas& cv, const char* text)
{
    cv.setFont(kLunaB13);
    const int w = std::max(170, int(cv.textWidth(text)) + 40), h = 34;
    balloon(cv, (kW - w) / 2, kH / 2 - h / 2, w, h, text, nullptr, Level::Unknown);
}

// ---- Windows Media Player -------------------------------------------------------

void player(const Skin& s, Canvas& cv, const PlayerView& v, PlayerHits& hits)
{
    constexpr int kCover = kPlayerCover, kCoverX = 9, kCoverY = kBarH + 9, kTextX = kCoverX + kCover + 11;
    constexpr int kBar = 140; // the transport bar starts here
    hits = {};
    if (v.word_mode) {
        // A read-along book: the word big on the visualisation, the book above.
        static const Stop kVis[] = {{0, hex(0x000000)}, {0.7f, hex(0x071433)}, {1, hex(0x0D2152)}};
        vgrad(cv, 0, kBarH, kW, kBar - kBarH, kVis, 3);
        const bool note = !v.info.empty(); // Paused / Loading in place of the book
        const Rgb ic = v.info_level == Level::Crit ? hex(0xFF7A66) : note ? hex(0xFFC24A) : hex(0x7A8BB0);
        cv.setFont(kLuna13);
        put(cv, kLuna13, ellipsize(cv, note ? v.info : v.header, kW - 20).c_str(), kW / 2, kBarH + 12, ic,
            lgfx::textdatum_t::middle_center);
        s.player_word(cv, Rect{8, kBarH + 22, kW - 16, kBar - kBarH - 28}, v.word, kWhite);
        hits.word = {0, kBarH, kW, kBar - kBarH};
    } else if (!v.video) {
        static const Stop kVis[] = {{0, hex(0x000000)}, {0.7f, hex(0x071433)}, {1, hex(0x0D2152)}};
        vgrad(cv, 0, kBarH, kW, kBar - kBarH, kVis, 3);
        cv.drawRect(kCoverX - 1, kCoverY - 1, kCover + 2, kCover + 2, c565(cv, hex(0x5A6E94)));
        if (v.cover != nullptr) {
            cv.setClipRect(kCoverX, kCoverY, kCover, kCover);
            cv.drawJpg(v.cover, v.cover_len, kCoverX, kCoverY);
            cv.clearClipRect();
        } else {
            static const Stop kNo[] = {{0, hex(0x24345A)}, {1, hex(0x121C36)}};
            vgrad(cv, kCoverX, kCoverY, kCover, kCover, kNo, 2);
            shape(cv, Glyph::Note, kCoverX + kCover / 2, kCoverY + kCover / 2, 46, hex(0x5A6E94), hex(0x1B2848));
        }
        if (v.favorite) {
            cv.fillSmoothCircle(kCoverX + kCover - 11, kCoverY + kCover - 11, 10, c565(cv, hex(0x000000)));
            heart(cv, kCoverX + kCover - 11, kCoverY + kCover - 10, 7, c565(cv, hex(0xFF4F86)));
        }
        const int tw = kW - kTextX - 8;
        cv.setFont(kLuna13);
        put(cv, kLuna13, ellipsize(cv, v.header, tw).c_str(), kTextX, kCoverY + 6, hex(0x7A8BB0));
        cv.setFont(kLunaTitle);
        const auto lines = wrap_lines(cv, v.title, tw, 2);
        for (std::size_t i = 0; i < lines.size(); ++i) {
            put(cv, kLunaTitle, lines[i].c_str(), kTextX, kCoverY + 26 + int(i) * 19, kWhite);
        }
        const int ay = kCoverY + 26 + int(std::max<std::size_t>(lines.size(), 1)) * 19 + 2;
        // Artist and album make room for the details button at their right.
        constexpr int kInfoX = kW - 46, kInfoY = 96, kInfoW = 40, kInfoH = 36;
        const int lw = kInfoX - 6 - kTextX;
        cv.setFont(kLuna15);
        if (!v.artist.empty()) put(cv, kLuna15, ellipsize(cv, v.artist, lw).c_str(), kTextX, ay, hex(0x9BC0FF));
        const Rgb ic = v.info_level == Level::Crit   ? hex(0xFF7A66)
                       : v.info_level == Level::Warn ? hex(0xFFC24A)
                                                     : hex(0xB0B8C8);
        cv.setFont(kLuna13);
        if (!v.info.empty()) put(cv, kLuna13, ellipsize(cv, v.info, lw).c_str(), kTextX, ay + 19, ic);
        static const Stop kBtn[] = {{0, hex(0x5A7FC8)}, {0.5f, hex(0x26478E)}, {1, hex(0x18306A)}};
        cv.fillSmoothRoundRect(kInfoX, kInfoY, kInfoW, kInfoH, 6, c565(cv, hex(0x8FB0EC)));
        vgrad(cv, kInfoX + 1, kInfoY + 1, kInfoW - 2, kInfoH - 2, kBtn, 3);
        s.glyph(cv, Glyph::Info, kInfoX + kInfoW / 2, kInfoY + kInfoH / 2, 22, kWhite, hex(0x26478E));
        hits.details = {kInfoX - 10, kInfoY - 8, kW - kInfoX + 10, kBar - kInfoY + 8};
    }
    s.header(cv, HeaderSpec{v.video ? v.title.c_str() : "Now Playing", v.has_back, true, "More", Level::Unknown, "media"});
    hits.back = v.has_back ? s.back_hit() : Rect{};
    hits.more = s.action_hit();
    hits.close = s.close_hit();
    hits.cover = v.video || v.word_mode ? Rect{} : Rect{kCoverX - 4, kCoverY - 4, kCover + 8, kCover + 8};
    hits.panel_y = kBar;

    // The transport bar: seek slider along its top, then the orbs.
    static const Stop kTrans[] = {{0, hex(0x33507F)}, {0.08f, hex(0x26385F)}, {1, hex(0x0B1530)}};
    vgrad(cv, 0, kBar, kW, kH - kBar, kTrans, 3);
    cv.drawFastHLine(0, kBar, kW, c565(cv, hex(0x6F8CC4)));
    constexpr int kSeekX = 14, kSeekW = kW - 28, kSeekY = kBar + 14;
    hits.seek = {0, kBar, kW, 34};
    hits.bar_x = kSeekX;
    hits.bar_w = kSeekW;
    cv.fillSmoothRoundRect(kSeekX, kSeekY - 2, kSeekW, 5, 2, c565(cv, hex(0x0A1124)));
    int knob = kSeekX;
    if (v.dur_ms > 0) {
        const int f = int(std::uint64_t(std::min(v.pos_ms, v.dur_ms)) * kSeekW / v.dur_ms);
        knob = kSeekX + f;
        static const Stop kFill[] = {{0, hex(0x9FE4FF)}, {1, hex(0x2AA0E8)}};
        if (f > 1) vgrad(cv, kSeekX + 1, kSeekY - 1, f, 3, kFill, 2);
        const int kr = v.scrubbing ? 9 : 7;
        cv.fillSmoothCircle(knob, kSeekY, kr, c565(cv, hex(0x0A1B3D)));
        cv.fillSmoothCircle(knob, kSeekY, kr - 1, c565(cv, hex(0xDDE8FF)));
        cv.fillSmoothCircle(knob, kSeekY + 1, kr - 3, c565(cv, hex(0x6FB7FF)));
    }
    cv.setFont(kLuna13);
    put(cv, kLuna13, fmt_time(v.pos_ms).c_str(), kSeekX, kSeekY + 15, hex(0xC8D4EC));
    put(cv, kLuna13, v.dur_ms ? fmt_time(v.dur_ms).c_str() : "--:--", kSeekX + kSeekW, kSeekY + 15, hex(0xC8D4EC),
        lgfx::textdatum_t::middle_right);
    if (v.scrubbing) {
        const std::string t = fmt_time(v.pos_ms);
        cv.setFont(kLunaB13);
        const int bw = cv.textWidth(t.c_str()) + 16, bx = std::clamp(knob - bw / 2, 4, kW - 4 - bw), by = kSeekY - 34;
        cv.fillRect(bx, by, bw, 22, c565(cv, hex(0x000000)));
        cv.fillRect(bx + 1, by + 1, bw - 2, 20, c565(cv, hex(0xFFFFE1)));
        put(cv, kLunaB13, t.c_str(), bx + bw / 2, by + 11, kText, lgfx::textdatum_t::middle_center);
    }

    // [ skip ] [ PLAY ] [ skip ]   speaker ---o--- 70
    constexpr int kCy = 205;
    const int cxs[3] = {50, 120, 190};
    const Rect cols[4] = {{0, kBar + 34, 85, kH - kBar - 34},
                          {85, kBar + 34, 70, kH - kBar - 34},
                          {155, kBar + 34, 70, kH - kBar - 34},
                          {225, kBar + 34, 95, kH - kBar - 34}};
    for (int i = 0; i < 4; ++i) hits.ctrl[i] = cols[i];
    for (int i = 0; i < 3; ++i) {
        const bool primary = v.controls[i] == Glyph::Play || v.controls[i] == Glyph::Pause;
        const Rgb gc = v.enabled[i] ? kWhite : hex(0x5A6A8A);
        if (primary) {
            blit(cv, "luna_orb_play", cxs[i] - 32, kCy - 32);
            shape(cv, v.controls[i], cxs[i] + (v.controls[i] == Glyph::Play ? 2 : 0), kCy - 1, 26, gc, hex(0x1F8FE0));
        } else {
            blit(cv, "luna_orb_skip", cxs[i] - 23, kCy - 23);
            shape(cv, v.controls[i], cxs[i], kCy - 1, 17, gc, hex(0x24345A));
        }
    }
    shape(cv, v.volume == 0 ? Glyph::Mute : Glyph::Speaker, 243, kCy, 18, v.volume == 0 ? hex(0xFF8A70) : hex(0xC8D4EC),
          hex(0x15203F));
    const int tx = 260, tw = 50;
    cv.fillRect(tx, kCy - 1, tw, 3, c565(cv, hex(0x0A1124)));
    const int fx = tx + tw * std::clamp(v.volume, 0, 100) / 100;
    cv.fillRect(tx, kCy - 1, fx - tx, 3, c565(cv, hex(0x56C2FF)));
    cv.fillSmoothCircle(fx, kCy, 5, c565(cv, hex(0xDDE8FF)));
    char vol[24];
    std::snprintf(vol, sizeof(vol), "%d", v.volume);
    put(cv, kLunaB13, vol, tx + tw / 2, kCy + 18, hex(0xC8D4EC), lgfx::textdatum_t::middle_center);
}

// ---- Date and Time ---------------------------------------------------------------

namespace {

int days_in(int mon, int year)
{
    static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return mon == 1 && leap ? 29 : kDays[std::clamp(mon, 0, 11)];
}

void month_grid(Canvas& cv, const std::tm& t, int x, int y, int cw, int ch)
{
    static const char* const kInit[] = {"S", "M", "T", "W", "T", "F", "S"};
    static const Stop kHead[] = {{0, hex(0x5C8BE5)}, {1, hex(0x2C5FD0)}};
    vgrad(cv, x, y, cw * 7, ch, kHead, 2);
    for (int i = 0; i < 7; ++i) put(cv, kLunaB13, kInit[i], x + i * cw + cw / 2, y + ch / 2, kWhite, lgfx::textdatum_t::middle_center);
    cv.fillRect(x, y + ch, cw * 7, ch * 6, c565(cv, kWhite));
    const int first = ((t.tm_wday - (t.tm_mday - 1)) % 7 + 7) % 7;
    const int n = days_in(t.tm_mon, t.tm_year + 1900);
    for (int d = 1; d <= n; ++d) {
        const int cell = first + d - 1, cx = x + (cell % 7) * cw, cy = y + ch + (cell / 7) * ch;
        char b[24];
        std::snprintf(b, sizeof(b), "%d", d);
        const bool today = d == t.tm_mday;
        if (today) cv.fillRect(cx + 1, cy, cw - 2, ch, c565(cv, kSel));
        put(cv, today ? kLunaB13 : kLuna13, b, cx + cw / 2, cy + ch / 2, today ? kWhite : kText, lgfx::textdatum_t::middle_center);
    }
    cv.drawRect(x - 1, y - 1, cw * 7 + 2, ch * 7 + 2, c565(cv, hex(0x7F9DB9)));
}

void xp_dial(Canvas& cv, const std::tm& t, int cx, int cy, int r)
{
    constexpr float kPi = 3.14159265f;
    cv.fillSmoothCircle(cx, cy, r + 3, c565(cv, hex(0x7F9DB9)));
    cv.fillSmoothCircle(cx, cy, r + 1, c565(cv, hex(0xFFFFFF)));
    cv.fillSmoothCircle(cx, cy, r - 1, c565(cv, hex(0xF4F7FD)));
    for (int i = 0; i < 12; ++i) {
        const float a = i * kPi / 6;
        const int px = cx + int(std::lround(std::sin(a) * (r - 7))), py = cy - int(std::lround(std::cos(a) * (r - 7)));
        if (i % 3 == 0) cv.fillRect(px - 2, py - 2, 5, 5, c565(cv, hex(0x2A5BC8)));
        else cv.fillRect(px - 1, py - 1, 3, 3, c565(cv, hex(0x6A8FD8)));
    }
    spoke(cv, cx, cy, ((t.tm_hour % 12) + t.tm_min / 60.0f) * kPi / 6, -4, r * 0.5f, 3.0f, c565(cv, hex(0x0A246A)));
    spoke(cv, cx, cy, t.tm_min * kPi / 30, -5, r * 0.78f, 2.0f, c565(cv, hex(0x0A246A)));
    cv.fillSmoothCircle(cx, cy, 3, c565(cv, hex(0xC81E1E)));
}

} // namespace

void clock(const Skin& s, Canvas& cv, const ClockView& v, ClockHits& hits)
{
    if (v.night || !v.valid) {
        s.Skin::clock(cv, v, hits); // the bedside clock: dark red, the same in every theme
        return;
    }
    hits = {};
    cv.fillScreen(c565(cv, kBeige));
    s.header(cv, HeaderSpec{"Date and Time", false, !v.ambient, nullptr, Level::Unknown, "clock"});
    if (v.weather_w > 0) {
        hits.weather = {kW - (v.ambient ? 6 : 34) - v.weather_w, 6, v.weather_w, 18};
        hits.weather_fg = kWhite;
        hits.weather_bg = hex(0x0058F2);
    }
    const int box_h = v.ambient ? 160 : 134;
    // Date: the month, today picked.
    groupbox(cv, 6, 36, 152, box_h, "Date");
    char my[64];
    std::snprintf(my, sizeof(my), "%s %d", month_name(v.t.tm_mon), v.t.tm_year + 1900);
    put(cv, kLunaB13, my, 82, 60, kText, lgfx::textdatum_t::middle_center);
    const int ch = v.ambient ? 15 : 13;
    month_grid(cv, v.t, 12, 70, 20, ch);
    // Time: the dial and the spin box, or the time big.
    groupbox(cv, 164, 36, 150, box_h, "Time");
    const std::string t = hm(v.t, v.h24);
    const char* ampm = v.h24 ? "" : v.t.tm_hour < 12 ? " AM" : " PM";
    if (v.analog) {
        xp_dial(cv, v.t, 239, 98, 42);
        edit_box(cv, 176, 148, 126, 24);
        put(cv, kLunaB13, (t + ampm).c_str(), 184, 160, kText);
        // The spin buttons.
        for (int k = 0; k < 2; ++k) {
            const int by = 149 + k * 11;
            cv.fillRect(287, by, 14, 11, c565(cv, hex(0xC1D3FB)));
            cv.drawRect(287, by, 14, 11, c565(cv, hex(0x7F9DB9)));
            if (k == 0) cv.fillTriangle(290, by + 7, 297, by + 7, 294, by + 3, c565(cv, hex(0x4D6185)));
            else cv.fillTriangle(290, by + 3, 297, by + 3, 294, by + 7, c565(cv, hex(0x4D6185)));
        }
    } else {
        put(cv, kLunaClock, t.c_str(), 239, 92, kBlueText, lgfx::textdatum_t::middle_center);
        if (!v.h24) put(cv, kLunaB13, ampm + 1, 239, 126, kDim, lgfx::textdatum_t::middle_center);
        put(cv, kLuna15, day_name(v.t.tm_wday), 239, 150, kText, lgfx::textdatum_t::middle_center);
    }
    // The agenda / a missed alarm, as a status line.
    if (!v.line.empty() && !v.ambient) {
        luna_xp_icon(cv, 15, 181, v.line_alert ? Level::Warn : Level::Unknown);
        cv.setFont(kLuna13);
        put(cv, kLuna13, ellipsize(cv, v.line, kW - 36).c_str(), 28, 181, kText);
    }
    if (v.ambient) {
        if (!v.alarm.empty()) {
            luna_xp_icon(cv, 15, 214, Level::Unknown);
            put(cv, kLuna13, ("Alarm " + v.alarm).c_str(), 28, 214, kText);
        }
        return;
    }
    // [ Alarms: Mon 5:30 AM ] [ gear ] [ OK ]: Alarms is the default button.
    constexpr int kY = 196, kH2 = 38;
    s.button(cv, 6, kY, 182, kH2, nullptr, true);
    put(cv, kLunaB13, "Alarms", 16, kY + kH2 / 2, kText);
    cv.setFont(kLuna13);
    put(cv, kLuna13, ellipsize(cv, v.alarm.empty() ? "none on" : v.alarm, 110).c_str(), 180, kY + kH2 / 2, hex(0x0046D5),
        lgfx::textdatum_t::middle_right);
    s.button(cv, 194, kY, 52, kH2, nullptr, false);
    s.glyph(cv, Glyph::Gear, 220, kY + kH2 / 2, 22, hex(0x4D6185), hex(0xF2F1EC));
    s.button(cv, 252, kY, 62, kH2, "OK", false);
    hits.alarms = {0, kY - 6, 191, kH - kY + 6};
    hits.gear = {191, kY - 6, 58, kH - kY + 6};
    hits.close = {249, kY - 6, kW - 249, kH - kY + 6};
    hits.title_close = s.close_hit();
}

// ---- the camera window -------------------------------------------------------------

void camera(const Skin& s, Canvas& cv, const CameraView& v, CameraHits& hits)
{
    hits = {};
    constexpr int kTool = kH - 46;
    if (!v.live) {
        cv.fillScreen(c565(cv, kBeige));
        luna_xp_icon(cv, kW / 2, 100, Level::Unknown);
        put(cv, kLuna15, v.message != nullptr ? v.message : "Camera off", kW / 2, 126, kText, lgfx::textdatum_t::middle_center);
    }
    s.header(cv, HeaderSpec{"Camera", false, true, nullptr, Level::Unknown, "photobooth"});
    hits.close = s.close_hit();
    toolbar(s, cv, Rect{0, kTool, kW, kH - kTool});
    s.button(cv, 6, kTool + 6, 84, 34, "Photos", false);
    hits.photos = {0, kTool - 4, 96, kH - kTool + 4};
    if (v.countdown > 0) {
        char d[2] = {char('0' + v.countdown), 0};
        for (int dx = -2; dx <= 2; dx += 2)
            for (int dy = -2; dy <= 2; dy += 2) put(cv, kLunaClock, d, kW / 2 + dx, 100 + dy, hex(0x0A246A), lgfx::textdatum_t::middle_center);
        put(cv, kLunaClock, d, kW / 2, 100, kWhite, lgfx::textdatum_t::middle_center);
    } else if (v.countdown < 0) {
        balloon(cv, kW / 2 - 70, 44, 140, 30, "Smile!", nullptr, Level::Ok);
    }
    if (v.shutter && v.countdown == 0) {
        // The default button: XP's blue-ringed one, with the camera.
        s.button(cv, 98, kTool + 6, 150, 34, nullptr, true);
        s.glyph(cv, Glyph::Camera, 118, kTool + 23, 20, hex(0x1F4FBF), hex(0xF2F1EC));
        put(cv, kLunaB13, "Take Picture", 134, kTool + 23, kText);
        hits.shutter = {96, kTool - 4, 156, kH - kTool + 4};
        put(cv, kLuna13, "or pat", 284, kTool + 15, kDim, lgfx::textdatum_t::middle_center);
        put(cv, kLuna13, "my head", 284, kTool + 31, kDim, lgfx::textdatum_t::middle_center);
        if (v.notice != nullptr) notice(s, cv, v.notice);
    }
}

// ---- My Pictures -------------------------------------------------------------------

void gallery(const Skin& s, Canvas& cv, const GalleryView& v, GalleryHits& hits)
{
    hits = {};
    cv.fillScreen(c565(cv, kWhite));
    s.header(cv, HeaderSpec{"My Pictures", v.back, true, nullptr, Level::Unknown, "photobooth"});
    // Status bar: how many, which page.
    constexpr int kStatus = kH - 22;
    cv.fillRect(0, kStatus, kW, 22, c565(cv, kBeige));
    cv.drawFastHLine(0, kStatus, kW, c565(cv, hex(0xACA899)));
    if (v.message != nullptr) {
        luna_xp_icon(cv, kW / 2, 104, Level::Unknown);
        put(cv, kLuna15, v.message, kW / 2, 130, kText, lgfx::textdatum_t::middle_center);
        return;
    }
    char left[32], right[32];
    std::snprintf(left, sizeof(left), "%s", v.title);
    std::snprintf(right, sizeof(right), v.pages > 1 ? "Page %d of %d - swipe" : "", v.page + 1, v.pages);
    put(cv, kLuna13, left, 8, kStatus + 11, kText);
    put(cv, kLuna13, right, kW - 8, kStatus + 11, kText, lgfx::textdatum_t::middle_right);
    constexpr int kCellW = 104, kCellH = 92, kX0 = 4, kY0 = kBarH + 4;
    for (int i = 0; i < v.count && i < 6; ++i) {
        const int x = kX0 + (i % 3) * kCellW, y = kY0 + (i / 3) * kCellH;
        const int fx = x + (kCellW - v.thumb_w) / 2 - 4, fy = y + 4;
        cv.drawRect(fx, fy, v.thumb_w + 8, v.thumb_h + 8, c565(cv, kFrame));
        hits.image[i] = {fx + 4, fy + 4, v.thumb_w, v.thumb_h};
        if (v.names != nullptr && std::size_t(i) < v.names->size()) {
            cv.setFont(kLuna13);
            put(cv, kLuna13, ellipsize(cv, photo_caption((*v.names)[std::size_t(i)]), kCellW - 4).c_str(), x + kCellW / 2,
                fy + v.thumb_h + 18, kText, lgfx::textdatum_t::middle_center);
        }
    }
}

} // namespace stackchan::ui::detail::luna

namespace stackchan::ui::detail::luna {

// A little Volume Control window: title bar, a vertical slider, the level.
bool level(const Skin& s, Canvas& cv, bool light, int pct)
{
    constexpr int kWw = 92, kWh = 168, y = 34;
    const int x = light ? 12 : kW - 12 - kWw;
    cv.fillRect(x, y, kWw, kWh, c565(cv, hex(0x0831D9)));
    static const Stop kTitle[] = {{0, hex(0x0997FF)}, {0.1f, hex(0x0053EE)}, {0.9f, hex(0x0066FF)}, {1, hex(0x003DD7)}};
    vgrad(cv, x, y, kWw, 22, kTitle, 4);
    put(cv, kLunaB13, light ? "Screen" : "Volume", x + 8, y + 11, kWhite);
    cv.fillRect(x + 3, y + 22, kWw - 6, kWh - 25, c565(cv, kBeige));
    // The slider: a groove, ticks, XP's thumb at the level.
    const int gx = x + kWw / 2, g0 = y + 34, g1 = y + kWh - 40;
    cv.fillRect(gx - 2, g0, 4, g1 - g0, c565(cv, hex(0x9D9C99)));
    cv.drawFastVLine(gx + 2, g0, g1 - g0, c565(cv, kWhite));
    for (int k = 0; k <= 10; ++k) cv.drawFastHLine(gx + 12, g0 + k * (g1 - g0) / 10, 5, c565(cv, hex(0xA0A0A0)));
    const int ty = g1 - (g1 - g0) * std::clamp(pct, 0, 100) / 100;
    static const Stop kThumb[] = {{0, hex(0xFFFFFF)}, {0.7f, hex(0xF2F2EE)}, {1, hex(0x21A121)}};
    cv.fillSmoothRoundRect(gx - 11, ty - 6, 22, 12, 2, c565(cv, hex(0x1C5180)));
    vgrad(cv, gx - 10, ty - 5, 20, 10, kThumb, 3);
    char b[16];
    std::snprintf(b, sizeof(b), "%d%%", pct);
    put(cv, kLunaB13, b, gx, y + kWh - 24, kText, lgfx::textdatum_t::middle_center);
    s.glyph(cv, light ? Glyph::Sun : pct == 0 ? Glyph::Mute : Glyph::Speaker, gx, y + kWh - 8, 12, hex(0x1F4FBF), kBeige);
    return true;
}

} // namespace stackchan::ui::detail::luna
