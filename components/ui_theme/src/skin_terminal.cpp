// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Terminal: btop in a terminal on a phosphor CRT, kept believable - soft P1
// green, clean 1 px box strokes, blank where there's no data, a light CRT
// pass. Everything sits on an 8 x 16 character grid (unscii-16): 39 columns
// x 15 rows, inset 4 px so the rounded screen edge never clips text.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>

#include "skins.hpp"

namespace stackchan::ui::detail {

namespace {

constexpr int kW = 320, kH = 240;
constexpr int kX0 = 4, kCols = 39, kRows = 15, kCw = 8, kCh = 16;

constexpr Rgb kBg = {6, 11, 7}, kFg = {79, 229, 122}, kDim = {44, 122, 68}, kFaint = {16, 48, 26},
              kTitle = {201, 247, 211}, kAmber = {232, 163, 60}, kRed = {232, 86, 74};

int cx(int col) { return kX0 + col * kCw; }
int cy(int row) { return row * kCh; }

Rgb level_rgb(Level l)
{
    switch (l) {
    case Level::Ok: return kFg;
    case Level::Warn: return kAmber;
    case Level::Crit: return kRed;
    default: return kDim;
    }
}

// Green -> amber -> red as f goes 0 -> 1 (btop's gradients, in phosphor).
Rgb heat(float f)
{
    return f < 0.5f ? mix(kFg, kAmber, f * 2) : mix(kAmber, kRed, (f - 0.5f) * 2);
}

void t(Canvas& cv, const char* s, float col, int row, Rgb c, bool big = false)
{
    put(cv, big ? kTerm32 : kTerm16, s, kX0 + int(col * kCw), cy(row), c, lgfx::textdatum_t::top_left);
}

void t(Canvas& cv, const std::string& s, float col, int row, Rgb c, bool big = false)
{
    t(cv, s.c_str(), col, row, c, big);
}

// A btop box on the grid: strokes through the cell centres, rounded corners,
// the title in a gap in the top border.
void box(Canvas& cv, int col, int row, int w, int h, const std::string& title, Rgb colour, const char* num = nullptr)
{
    const int x0 = cx(col) + 4, y0 = cy(row) + 8, x1 = cx(col + w - 1) + 3, y1 = cy(row + h - 1) + 8;
    cv.drawRoundRect(x0, y0, x1 - x0 + 1, y1 - y0 + 1, 4, c565(cv, colour));
    const std::string label = (num != nullptr ? std::string(num) : std::string()) + title;
    if (label.empty()) return;
    cv.fillRect(cx(col + 1), y0 - 1, int(label.size() + 1) * kCw, 3, c565(cv, kBg));
    put(cv, kTerm16, label.c_str(), cx(col + 1) + 4, cy(row), kTitle, lgfx::textdatum_t::top_left);
}

// Braille dots, 2 x 4 per cell, coloured by height; nothing where there's no data.
void braille(Canvas& cv, const std::vector<float>& v, float lo, float hi, int col, int row, int wcells, int hcells)
{
    const int dots_w = wcells * 2, dots_h = hcells * 4;
    const std::size_t n = v.size();
    if (n == 0) return;
    const float span = hi > lo ? hi - lo : 1.0f;
    for (int i = 0; i < dots_w; ++i) {
        const std::size_t a = std::size_t(i) * n / std::size_t(dots_w), b = std::max(a + 1, std::size_t(i + 1) * n / std::size_t(dots_w));
        float m = NAN;
        for (std::size_t k = a; k < b && k < n; ++k) {
            if (!std::isnan(v[k])) m = std::isnan(m) ? v[k] : std::max(m, v[k]);
        }
        if (std::isnan(m)) continue;
        const int h = int(std::lround(std::clamp((m - lo) / span, 0.0f, 1.0f) * dots_h));
        for (int k = 0; k < h; ++k) {
            cv.fillRect(cx(col) + i * 4 + 1, cy(row + hcells) - 3 - k * 4, 2, 2,
                        c565(cv, heat(dots_h > 1 ? float(k) / (dots_h - 1) : 0)));
        }
    }
}

void meter(Canvas& cv, float frac, int col, int row, int cells)
{
    const int n = int(std::lround(std::clamp(frac, 0.0f, 1.0f) * cells));
    for (int i = 0; i < cells; ++i) {
        t(cv, "\xE2\x96\xA0", float(col + i), row, i < n ? heat(cells > 1 ? float(i) / (cells - 1) : 0) : kFaint);
    }
}

std::string lower(std::string s)
{
    for (auto& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

const char* sup(int i)
{
    static const char* const k[] = {"\xC2\xB9", "\xC2\xB2", "\xC2\xB3", "\xE2\x81\xB4", "\xE2\x81\xB5", "\xE2\x81\xB6"};
    return i >= 0 && i < 6 ? k[i] : "";
}

class TerminalSkin final : public Skin {
public:
    ThemeId id() const override { return ThemeId::Terminal; }
    int bar_h() const override { return kCh; }
    int content_y() const override { return kCh + 2; }
    Rgb face_fg() const override { return kFg; }
    Rgb face_bg() const override { return kBg; }
    bool draws_battery() const override { return true; }

    Rgb ink(Ink i) const override
    {
        switch (i) {
        case Ink::Bg: return kBg;
        case Ink::Surface: return {10, 20, 12};
        case Ink::Surface2: return kFaint;
        case Ink::Border: return kDim;
        case Ink::Text: return kFg;
        case Ink::Dim: return kDim;
        case Ink::Accent: return kTitle;
        case Ink::OnAccent: return kBg;
        case Ink::Ok: return kFg;
        case Ink::Warn: return kAmber;
        case Ink::Crit: return kRed;
        case Ink::Unknown: return kDim;
        case Ink::Line0: return kFg;
        case Ink::Line1: return kAmber;
        case Ink::Line2: return kTitle;
        case Ink::Line3: return kRed;
        }
        return kFg;
    }

    const lgfx::IFont* font(Font f) const override { return f == Font::Number ? kTerm32 : kTerm16; }
    void player_word(Canvas& cv, Rect r, const std::string& word, Rgb ink) const override
    {
        draw_word(cv, r, word, ink, {kTerm48, kTerm32, kTerm16});
    }

    STACKCHAN_APP_OVERRIDES(term)
    void glyph(Canvas& cv, Glyph g, int x, int y, int size, Rgb c, Rgb) const override { term::glyph(cv, g, x, y, size, c); }
    void picture(Canvas& cv, Rect r) const override { term::picture(cv, r); }

    // ---- widgets ----

    void background(Canvas& cv) const override { cv.fillScreen(c565(cv, kBg)); }

    // The header is a shell prompt: "<- <host>:~$ title" ... "[action] [x]".
    void header(Canvas& cv, const HeaderSpec& h) const override
    {
        cv.fillRect(0, 0, kW, kCh, c565(cv, kBg));
        HeaderHits& hh = header_hits();
        hh = {};
        int col = 0;
        if (h.back) {
            t(cv, "[<]", 0, 0, kTitle);
            hh.back = finger({cx(0), 0, 3 * kCw, kCh});
            col = 4;
        }
        t(cv, product_host(), float(col), 0, kFg);
        col += int(std::strlen(product_host()));
        t(cv, ":~$ ", float(col), 0, kDim);
        col += 4;
        const std::string cmd = lower(h.title != nullptr ? h.title : "");
        const int room = kCols - col - 4 - (h.action != nullptr ? int(std::strlen(h.action)) + 3 : 0);
        const std::string shown = cmd.substr(0, std::size_t(std::max(0, room)));
        t(cv, shown, float(col), 0, kTitle);
        col += int(shown.size());
        cv.fillRect(cx(col) + 1, 3, kCw - 1, kCh - 4, c565(cv, kFg)); // the block cursor
        int right = kCols;
        if (h.close) {
            right -= 3;
            t(cv, "[x]", float(right), 0, kTitle);
            hh.close = finger({cx(right), 0, 3 * kCw, kCh});
        }
        if (h.action != nullptr) {
            const std::string a = "[" + lower(h.action) + "]";
            right -= int(a.size()) + 1;
            const Rgb c = h.action_level == Level::Unknown ? kTitle : level_rgb(h.action_level);
            t(cv, a, float(right), 0, c);
            hh.action = finger({cx(right), 0, int(a.size()) * kCw, kCh});
        }
    }

    void button(Canvas& cv, int x, int y, int w, int h, const char* label, bool primary) const override
    {
        cv.fillRect(x, y, w, h, c565(cv, primary ? kFaint : kBg));
        cv.drawRect(x, y, w, h, c565(cv, primary ? kFg : kDim));
        put(cv, kTerm16, label, x + w / 2, y + h / 2, primary ? kTitle : kFg, lgfx::textdatum_t::middle_center);
    }

    void toggle(Canvas& cv, int x, int y, bool on) const override
    {
        cv.fillRect(x, y, 56, 30, c565(cv, kBg));
        put(cv, kTerm16, on ? "[on ]" : "[off]", x + 28, y + 15, on ? kTitle : kDim, lgfx::textdatum_t::middle_center);
    }

    void slider(Canvas& cv, int x, int y, int w, int h, float frac, const char* label) const override
    {
        cv.fillRect(x, y, w, h, c565(cv, kBg));
        const bool bare = label != nullptr && label[0] == '\0'; // "": the cells only
        const int cells = std::max(4, (bare ? w : w - 48) / kCw);
        const int n = int(std::lround(std::clamp(frac, 0.0f, 1.0f) * cells));
        const int ty = y + h / 2 - kCh / 2;
        for (int i = 0; i < cells; ++i) {
            put(cv, kTerm16, "\xE2\x96\xA0", x + i * kCw, ty, i < n ? heat(float(i) / std::max(1, cells - 1)) : kFaint,
                lgfx::textdatum_t::top_left);
        }
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%3d%%", int(std::lround(frac * 100)));
        if (!bare) put(cv, kTerm16, label != nullptr ? label : pct, x + w, y + h / 2, kTitle, lgfx::textdatum_t::middle_right);
    }

    void segmented(Canvas& cv, int x, int y, int w, int h, const char* const* labels, int n, int sel) const override
    {
        cv.fillRect(x, y, w, h, c565(cv, kBg));
        const int seg = w / std::max(1, n);
        for (int i = 0; i < n; ++i) {
            const int sx = x + i * seg;
            if (i == sel) cv.fillRect(sx + 2, y + h / 2 - 8, seg - 4, 16, c565(cv, kFaint));
            const std::string s = lower(labels[i]);
            put(cv, kTerm16, s.c_str(), sx + seg / 2, y + h / 2, i == sel ? kTitle : kDim, lgfx::textdatum_t::middle_center);
        }
    }

    void row(Canvas& cv, int x, int y, int w, int h, int /*index*/) const override
    {
        cv.fillRect(x, y, w, h, c565(cv, kBg));
        cv.drawFastHLine(x + 4, y + h - 1, w - 8, c565(cv, kFaint));
    }

    void card(Canvas& cv, int x, int y, int w, int h, Level l) const override
    {
        cv.fillRect(x, y, w, h, c565(cv, kBg));
        cv.drawRoundRect(x, y, w, h, 4, c565(cv, l == Level::Unknown ? kDim : level_rgb(l)));
    }

    void status_dot(Canvas& cv, int x, int y, Level l) const override
    {
        cv.fillRect(x - 3, y - 3, 7, 7, c565(cv, level_rgb(l)));
    }

    // ---- the dashboards: btop panels ----

    void overview(Canvas& cv, const OverviewView& v, const HeaderSpec& h, OverviewHits& hits) const override
    {
        background(cv);
        header(cv, HeaderSpec{"btop", h.back, h.close, h.action, h.action_level});
        hits.action = action_hit();
        if (!v.have) {
            t(cv, lower(v.waiting), 1, 7, kDim);
            return;
        }
        for (std::size_t i = 0; i < v.tiles.size() && i < 6; ++i) {
            const TileView& tl = v.tiles[i];
            const int col = int(i % 3) * 13, row = 1 + int(i / 3) * 6, w = 13;
            hits.tiles[i] = {cx(col), cy(row), w * kCw, 6 * kCh};
            const bool hot = tl.level == Level::Warn || tl.level == Level::Crit;
            const Rgb c = hot ? level_rgb(tl.level) : kTitle;
            box(cv, col, row, w, 6, lower(tl.key), hot ? level_rgb(tl.level) : kDim, sup(int(i)));
            std::string unit = tl.unit == "\xC2\xB0" "C" ? "\xC2\xB0" "c" : tl.unit == "Mb/s" ? "mb/s" : lower(tl.unit);
            t(cv, tl.value, float(col + 1), row + 1, c, true);
            t(cv, unit, float(col + 1 + int(tl.value.size()) * 2), row + 2, kDim);
            if (tl.bar >= 0) {
                meter(cv, tl.bar, col + 1, row + 4, w - 2);
            } else if (tl.key == "media") {
                t(cv, lower(tl.sub).substr(0, std::size_t(w - 2)), float(col + 1), row + 4, kDim);
            } else if (!tl.spark.v.empty()) {
                // The last half hour fits the panel; btop shows recent history too.
                const std::size_t keep = std::min<std::size_t>(tl.spark.v.size(), 30);
                std::vector<float> recent(tl.spark.v.end() - long(keep), tl.spark.v.end());
                braille(cv, recent, tl.spark.lo, tl.spark.hi, col + 1, row + 3, w - 2, 2);
            }
        }
        hits.problems = {0, cy(13), kW, kH - cy(13)};
        if (v.problems.empty()) {
            t(cv, v.failed ? "can't reach the desk" : "nothing wrong", 2, 14, v.failed ? kAmber : kDim);
        } else {
            t(cv, "!", 0, 14, kRed);
            t(cv, lower(v.problems[0]).substr(0, 34), 2, 14, kRed);
            if (v.problems.size() > 1) {
                char more[16];
                std::snprintf(more, sizeof(more), "+%u", unsigned(v.problems.size() - 1));
                t(cv, more, 36, 14, kDim);
            }
        }
    }

    void page(Canvas& cv, const PageView& v, const HeaderSpec& h, PageHits& hits) const override
    {
        background(cv);
        header(cv, h);
        if (!v.have) {
            t(cv, lower(v.waiting), 1, 7, kDim);
            return;
        }
        int row = 1;
        if (!v.graphs.empty()) {
            const GraphView& g = v.graphs[0];
            const int gh = v.rows.empty() ? 13 : std::max(6, 13 - int(std::min<std::size_t>(v.rows.size(), 4)) - 2);
            box(cv, 0, row, kCols, gh, lower(g.label) + (g.unit.empty() ? "" : " " + lower(g.unit)), kDim, sup(0));
            if (!g.lines.empty()) braille(cv, g.lines[0].v, g.lo, g.hi, 1, row + 1, kCols - 2, gh - 2);
            // Second line (out, swap, ...) as a dim trace over the dots.
            if (g.lines.size() > 1) {
                const auto& l = g.lines[1].v;
                const int pw = (kCols - 2) * kCw, ph = (gh - 2) * kCh;
                plot(cv, l, g.lo, g.hi, cx(1), cy(row + 1), pw, ph, kTitle, kBg, false, 1);
            }
            // Latest values, big, top-left; with two lines both labelled.
            std::string now = fmt_value(g.lines.empty() ? NAN : last_value(g.lines[0].v));
            t(cv, now, 2, row + 1, kTitle, true);
            if (g.lines.size() > 1) {
                const std::string second = lower(g.lines[1].name) + " " + fmt_value(last_value(g.lines[1].v));
                t(cv, second, float(kCols - 2 - int(second.size())), row + 1, kTitle);
            }
            row += gh;
        }
        const bool list_only = v.graphs.empty();
        const int last_row = kRows - 1;
        for (std::size_t i = 0; i < v.rows.size() && row <= last_row; ++i, ++row) {
            const RowView& r = v.rows[i];
            if (r.level == Level::Section) {
                cv.drawFastHLine(cx(1), cy(row) + 8, (kCols - 2) * kCw, c565(cv, kFaint));
                cv.fillRect(cx(2) - 2, cy(row) + 2, int(r.label.size() + 1) * kCw, 12, c565(cv, kBg));
                t(cv, lower(r.label), 2, row, kDim);
                continue;
            }
            hits.set(i, {0, cy(row), kW, kCh});
            const Rgb c = r.level == Level::Ok && list_only ? kDim : level_rgb(r.level);
            const char* mark = r.level == Level::Crit ? "!" : r.level == Level::Warn ? "\xE2\x96\xB2" : "\xC2\xB7";
            t(cv, mark, 0, row, c);
            const std::string val = lower(r.value);
            const int vcols = int(val.size());
            if (r.bar >= 0) {
                t(cv, lower(r.label).substr(0, 12), 2, row, kDim);
                meter(cv, r.bar, 15, row, 12);
                t(cv, val.substr(0, 11), float(kCols - std::min(vcols, 11)), row, kTitle);
            } else {
                t(cv, lower(r.label).substr(0, std::size_t(std::max(4, kCols - 3 - vcols))), 2, row,
                  r.level == Level::Ok && list_only ? kDim : kFg);
                t(cv, val, float(kCols - vcols), row, list_only ? c : kTitle);
            }
        }
        if (v.failed) t(cv, "old", float(kCols - 3), 1, kAmber);
    }

    // ---- launcher: an "ls" in a box ----

    // A boxed list: the apps, then the places, numbered through every page;
    // the name in a fixed column, the live line after a gap.
    void launcher(Canvas& cv, const std::vector<AppView>& apps, const std::vector<PlaceView>& places, int page,
                  LauncherHits& hits) const override
    {
        constexpr int kPerPage = 5, kNameW = 13;
        background(cv);
        header(cv, HeaderSpec{"apps", false, true, nullptr, Level::Unknown});
        hits.close = close_hit();
        const std::vector<LauncherItem> items = launcher_items(apps, places);
        launcher_page(hits, items, std::size_t(page * kPerPage), kPerPage);
        box(cv, 0, 1, kCols, 13, "apps", kDim);
        for (int i = 0; i < kPerPage; ++i) {
            const int idx = page * kPerPage + i;
            if (idx >= int(items.size())) break;
            const LauncherItem& it = items[std::size_t(idx)];
            const int row = 3 + i * 2;
            launcher_hit(hits, it, {cx(1), cy(row) - 8, (kCols - 2) * kCw, kCh + 16});
            char num[12];
            std::snprintf(num, sizeof(num), "%2d", idx + 1);
            t(cv, num, 1, row, kDim);
            std::string name = lower(it.label());
            if (int(name.size()) > kNameW) name = name.substr(0, std::size_t(kNameW - 1)) + "~";
            t(cv, name, 4, row, kFg);
            std::string sub;
            if (it.app != nullptr) sub = lower(!it.app->status.empty() ? it.app->status : std::string(it.app->subtitle));
            else sub = "~/" + lower(it.place->id);
            const int room = kCols - 2 - (5 + kNameW);
            if (int(sub.size()) > room) sub = sub.substr(0, std::size_t(room - 1)) + "~";
            t(cv, sub, float(5 + kNameW), row, kDim);
        }
        if (hits.pages > 1) {
            char p[48];
            std::snprintf(p, sizeof(p), "page %d/%d  swipe: more", page + 1, hits.pages);
            t(cv, p, 0, 14, kDim);
        }
    }

    // ---- HUD over the face: a dim prompt line, a tmux status line ----

    void hud(Canvas& cv, const HudView& v, HudHits& hits) const override
    {
        hits = {};
        Rect& strip = hits.strip;
        cv.begin_group(0, 0, kW, kCh);
        cv.fillRect(0, 0, kW, kCh, c565(cv, kBg));
        t(cv, product_host(), 0, 0, kDim);
        if (v.status != nullptr) {
            const std::string s = lower(v.status);
            const bool dim = v.status_pulse && (v.now_ms / 500u) % 2u == 1u;
            t(cv, s, float((kCols - int(s.size())) / 2), 0, dim ? kDim : kFg);
        }
        // The gear (quick settings) in the top-right cell pair, drawn as a
        // shape so it matches the hint's "Gear" in every theme.
        Skin::glyph(cv, Glyph::Gear, kW - 12, kCh / 2, 13, kFg, kBg);
        if (v.battery >= 0) {
            char b[20];
            std::snprintf(b, sizeof(b), "bat %d%%", v.battery);
            t(cv, b, float(kCols - 3 - int(std::strlen(b))), 0, v.battery < 20 ? kAmber : kDim);
        }
        cv.end_group();
        hits.quick = {kW - 48, 0, 48, 44};
        if (v.admin_left > 0) {
            char a[40];
            std::snprintf(a, sizeof(a), "[sudo %d:%02d %.10s] [exit]", v.admin_left / 60, v.admin_left % 60,
                          lower(v.admin_name).c_str());
            hits.admin = {0, kCh, kW, kCh};
            cv.begin_group(0, kCh, kW, kCh);
            t(cv, a, float((kCols - int(std::strlen(a))) / 2), 1, kAmber);
            cv.end_group();
        }
        if (v.balloon) return;
        const int y = kH - kCh;
        cv.begin_group(0, y, kW, kCh);
        cv.fillRect(0, y, kW, kCh, c565(cv, kFaint));
        if (v.boot_hint) {
            t(cv, lower(kFaceHint), 0, 14, kFg);
            cv.end_group();
            return;
        }
        const int clock_cols = v.clock[0] != '\0' ? int(std::strlen(v.clock)) + 1 : 0;
        if (v.stats) {
            const Rgb tag = !v.desk_ok ? kDim : v.level == Level::Crit ? kRed : v.level == Level::Warn ? kAmber : kFg;
            t(cv, "[srv]", 0, 14, tag);
            char line[48];
            if (!v.desk_ok) std::snprintf(line, sizeof(line), "desk offline");
            else std::snprintf(line, sizeof(line), "cpu %d%%  %d\xC2\xB0" "c  disk %d%%", v.cpu, v.temp, v.disk);
            t(cv, line, 6, 14, kFg);
        } else if (!v.line.empty()) {
            const char* tag = v.line_icon == HudView::LineIcon::Playing  ? "[play]"
                              : v.line_icon == HudView::LineIcon::Paused ? "[paus]"
                                                                         : "[info]";
            t(cv, tag, 0, 14, v.line_icon == HudView::LineIcon::Paused ? kAmber : kFg);
            std::string s = lower(v.line);
            const std::size_t room = std::size_t(std::max(1, kCols - 7 - clock_cols));
            if (s.size() > room) s = s.substr(0, room - 1) + "~";
            t(cv, s, 7, 14, kFg);
        }
        if (v.clock[0] != '\0') t(cv, v.clock, float(kCols - int(std::strlen(v.clock))), 14, kTitle);
        cv.end_group();
        if (v.stats || !v.line.empty()) strip = {0, y - 8, kW, kCh + 8};
    }

    // ---- the CRT pass: soft scanlines, a faint glow, darker corners, a
    // rounded screen edge. On repaint only (screens draw on change). ----
    void finish(Canvas& cv) const override
    {
        std::uint16_t* fb = cv.framebuffer_mut();
        if (fb == nullptr || cv.width() != kW || cv.height() != kH) return;
        // Rows decoded to 8-bit RGB: previous, current, next (PSRAM, made once).
        static std::uint8_t* rows = static_cast<std::uint8_t*>(heap_caps_malloc(3 * kW * 3, MALLOC_CAP_SPIRAM));
        static std::uint8_t* out = static_cast<std::uint8_t*>(heap_caps_malloc(kW * 3, MALLOC_CAP_SPIRAM));
        if (rows == nullptr || out == nullptr) return;
        auto decode = [&](int y, std::uint8_t* dst) {
            const std::uint16_t* src = fb + y * kW;
            for (int x = 0; x < kW; ++x) {
                const std::uint16_t p = std::uint16_t((src[x] >> 8) | (src[x] << 8)); // sprites store byte-swapped
                dst[x * 3] = std::uint8_t(((p >> 11) & 0x1F) * 255 / 31);
                dst[x * 3 + 1] = std::uint8_t(((p >> 5) & 0x3F) * 255 / 63);
                dst[x * 3 + 2] = std::uint8_t((p & 0x1F) * 255 / 31);
            }
        };
        std::uint8_t* prev = rows;
        std::uint8_t* cur = rows + kW * 3;
        std::uint8_t* next = rows + 2 * kW * 3;
        decode(0, cur);
        std::memcpy(prev, cur, kW * 3);
        constexpr int kR = 10; // the screen's rounded corners
        for (int y = 0; y < kH; ++y) {
            if (y + 1 < kH) decode(y + 1, next);
            else std::memcpy(next, cur, kW * 3);
            const float scan = (y & 1) ? 0.84f : 1.0f;
            const float fy = float(y - kH / 2) / (kH / 2);
            for (int x = 0; x < kW; ++x) {
                const int l = std::max(0, x - 1), r = std::min(kW - 1, x + 1);
                const float fx = float(x - kW / 2) / (kW / 2);
                const float vign = std::max(0.6f, 1.0f - 0.22f * (fx * fx * fx * fx + fy * fy * fy * fy));
                for (int c = 0; c < 3; ++c) {
                    const int glow = (prev[x * 3 + c] + next[x * 3 + c] + cur[l * 3 + c] + cur[r * 3 + c]) / 4;
                    const float v = (cur[x * 3 + c] + 0.3f * glow) * scan * vign;
                    out[x * 3 + c] = std::uint8_t(std::min(255.0f, v));
                }
            }
            // Corners outside the rounded edge go black.
            const int dy = y < kR ? kR - y : y >= kH - kR ? y - (kH - kR - 1) : 0;
            const int cut = dy > 0 ? kR - int(std::sqrt(float(kR * kR - dy * dy))) : 0;
            std::uint16_t* dst = fb + y * kW;
            for (int x = 0; x < kW; ++x) {
                std::uint16_t p = 0;
                if (x >= cut && x < kW - cut) {
                    p = std::uint16_t(((out[x * 3] & 0xF8) << 8) | ((out[x * 3 + 1] & 0xFC) << 3) | (out[x * 3 + 2] >> 3));
                }
                dst[x] = std::uint16_t((p >> 8) | (p << 8));
            }
            std::uint8_t* tmp = prev;
            prev = cur;
            cur = next;
            next = tmp;
        }
    }
};

} // namespace

const Skin& terminal_skin()
{
    static const TerminalSkin s;
    return s;
}

} // namespace stackchan::ui::detail
