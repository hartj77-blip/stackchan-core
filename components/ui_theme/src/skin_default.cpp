// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Default: the robot's own dark look (what every screen drew before themes).

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "skins.hpp"

namespace stackchan::ui::detail {

namespace {

constexpr int kW = 320, kH = 240;
constexpr int kBarH = 40, kContentY = kBarH + 4;
constexpr int kCloseW = 56, kBackW = 56, kActionW = 92;
constexpr int kActionX = kW - kCloseW - kActionW - 6;

Rgb level_rgb(Level l)
{
    switch (l) {
    case Level::Ok: return {32, 224, 160};
    case Level::Warn: return {255, 122, 26};
    case Level::Crit: return {255, 48, 48};
    default: return {120, 125, 135};
    }
}

constexpr Rgb kLine[] = {{32, 200, 150}, {255, 170, 40}, {80, 150, 255}, {230, 90, 180}};

// A thick line: two triangles.
void thick_line(Canvas& cv, int x0, int y0, int x1, int y1, int t, std::uint16_t c)
{
    const float dx = float(x1 - x0), dy = float(y1 - y0);
    const float len = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
    const int ox = int(std::lround(-dy / len * t / 2)), oy = int(std::lround(dx / len * t / 2));
    cv.fillTriangle(x0 + ox, y0 + oy, x1 + ox, y1 + oy, x1 - ox, y1 - oy, c);
    cv.fillTriangle(x0 + ox, y0 + oy, x1 - ox, y1 - oy, x0 - ox, y0 - oy, c);
}

void cross(Canvas& cv, int cx, int cy, int r, std::uint16_t c)
{
    thick_line(cv, cx - r, cy - r, cx + r, cy + r, 4, c);
    thick_line(cv, cx - r, cy + r, cx + r, cy - r, 4, c);
}

void chevron(Canvas& cv, int cx, int cy, int r, int dir, std::uint16_t c)
{
    const int tip = cx + dir * r / 2, tail = cx - dir * r / 2;
    thick_line(cv, tail, cy - r, tip, cy, 4, c);
    thick_line(cv, tip, cy, tail, cy + r, 4, c);
}

class DefaultSkin final : public Skin {
public:
    ThemeId id() const override { return ThemeId::Default; }
    int bar_h() const override { return kBarH; }
    int content_y() const override { return kContentY; }
    bool has_symbols() const override { return false; }

    Rgb ink(Ink i) const override
    {
        switch (i) {
        case Ink::Bg: return {20, 22, 28};
        case Ink::Surface: return {30, 33, 41};
        case Ink::Surface2: return {40, 44, 54};
        case Ink::Border: return {52, 56, 66};
        case Ink::Text: return {240, 242, 246};
        case Ink::Dim: return {150, 155, 168};
        case Ink::Accent: return {50, 130, 200};
        case Ink::OnAccent: return {250, 250, 250};
        case Ink::Ok: return level_rgb(Level::Ok);
        case Ink::Warn: return level_rgb(Level::Warn);
        case Ink::Crit: return level_rgb(Level::Crit);
        case Ink::Unknown: return level_rgb(Level::Unknown);
        case Ink::Line0: return kLine[0];
        case Ink::Line1: return kLine[1];
        case Ink::Line2: return kLine[2];
        case Ink::Line3: return kLine[3];
        }
        return {255, 255, 255};
    }

    const lgfx::IFont* font(Font f) const override
    {
        switch (f) {
        case Font::Title: return &fonts::Font4;
        case Font::Body: return &fonts::Font2;
        case Font::Small: return &fonts::Font0;
        case Font::Bold: return &fonts::FreeSansBold9pt7b;
        case Font::Number: return &fonts::FreeSansBold18pt7b;
        }
        return &fonts::Font2;
    }

    // ---- widgets ----

    void background(Canvas& cv) const override { cv.fillScreen(cv.color565(20, 22, 28)); }

    void header(Canvas& cv, const HeaderSpec& h) const override
    {
        const auto fg = cv.color565(230, 230, 235);
        cv.fillRect(0, 0, kW, kBarH, cv.color565(32, 36, 46));
        HeaderHits& hh = header_hits();
        hh = {};
        int title_x = 12;
        if (h.back) {
            cv.fillRect(0, 0, kBackW, kBarH, cv.color565(50, 54, 66));
            chevron(cv, kBackW / 2, kBarH / 2, 9, -1, fg);
            hh.back = finger({0, 0, kBackW, kBarH});
            title_x = kBackW + 10;
        }
        int title_end = kW - 6;
        if (h.close) {
            // Plain like Back: closing isn't the screen's main action.
            cv.fillRect(kW - kCloseW, 0, kCloseW, kBarH, cv.color565(50, 54, 66));
            cross(cv, kW - kCloseW / 2, kBarH / 2, 8, fg);
            hh.close = finger({kW - kCloseW, 0, kCloseW, kBarH});
            title_end = kW - kCloseW - 6;
        }
        if (h.action != nullptr) {
            const std::uint16_t bg = h.action_level == Level::Unknown ? cv.color565(50, 90, 150)
                                                                      : c565(cv, level_rgb(h.action_level), 0.45f);
            fill_button(cv, kActionX, 4, kActionW, kBarH - 8, h.action, bg, nullptr);
            hh.action = finger({kActionX, 4, kActionW, kBarH - 8});
            title_end = kActionX - 6;
        }
        if (h.title != nullptr && h.title[0] != '\0') {
            // A title too long for the big font steps down a size, then cuts with "..".
            const int room = std::max(0, title_end - title_x);
            const lgfx::IFont* f = &fonts::Font4;
            cv.setFont(f);
            cv.setTextSize(1);
            if (cv.textWidth(h.title) > room) {
                f = &fonts::FreeSansBold9pt7b;
                cv.setFont(f);
            }
            put(cv, f, ellipsize(cv, h.title, room).c_str(), title_x, kBarH / 2 + 1, {230, 230, 235});
        }
    }

    static void fill_button(Canvas& cv, int x, int y, int w, int h, const char* label, std::uint16_t bg,
                            const lgfx::IFont* f)
    {
        cv.fillRoundRect(x, y, w, h, 8, bg);
        cv.setFont(f != nullptr ? f : &fonts::Font2);
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(cv.color565(245, 245, 245));
        cv.setClipRect(x + 2, y, std::max(0, w - 4), h);
        cv.drawString(label, x + w / 2, y + h / 2);
        cv.clearClipRect();
    }

    void button(Canvas& cv, int x, int y, int w, int h, const char* label, bool primary) const override
    {
        fill_button(cv, x, y, w, h, label, primary ? cv.color565(50, 130, 200) : cv.color565(60, 90, 150), nullptr);
    }

    void toggle(Canvas& cv, int x, int y, bool on) const override
    {
        constexpr int kSwW = 56, kSwH = 30;
        cv.fillRoundRect(x, y, kSwW, kSwH, kSwH / 2, on ? cv.color565(76, 200, 110) : cv.color565(70, 72, 82));
        cv.fillCircle(on ? x + kSwW - kSwH / 2 : x + kSwH / 2, y + kSwH / 2, kSwH / 2 - 4, cv.color565(245, 245, 245));
    }

    void slider(Canvas& cv, int x, int y, int w, int h, float frac, const char* label) const override
    {
        frac = std::clamp(frac, 0.0f, 1.0f);
        cv.fillRoundRect(x, y, w, h, 8, cv.color565(40, 44, 54));
        const int f = int(frac * float(w));
        if (f > 0) cv.fillRoundRect(x, y, std::max(16, f), h, 8, cv.color565(90, 140, 220));
        if (label == nullptr || label[0] == '\0') {
            const int hx = std::clamp(x + f, x + 5, x + w - 5);
            cv.fillRoundRect(hx - 3, y + 5, 6, h - 10, 3, cv.color565(245, 245, 245));
        } else {
            put(cv, &fonts::Font4, label, x + w / 2, y + h / 2 + 1, {245, 245, 245}, lgfx::textdatum_t::middle_center);
        }
    }

    void segmented(Canvas& cv, int x, int y, int w, int h, const char* const* labels, int n, int sel) const override
    {
        cv.fillRoundRect(x, y, w, h, 10, cv.color565(40, 44, 54));
        const int seg = w / std::max(1, n);
        for (int i = 0; i < n; ++i) {
            const int sx = x + i * seg, sw = i == n - 1 ? w - seg * (n - 1) : seg;
            if (i == sel) cv.fillRoundRect(sx + 3, y + 3, sw - 6, h - 6, 8, cv.color565(50, 120, 200));
            put(cv, &fonts::Font2, labels[i], sx + sw / 2, y + h / 2,
                i == sel ? Rgb{250, 250, 250} : Rgb{170, 175, 188}, lgfx::textdatum_t::middle_center);
        }
    }

    void row(Canvas& cv, int x, int y, int w, int h, int /*index*/) const override
    {
        cv.fillRoundRect(x, y, w, h, 8, cv.color565(34, 38, 48));
    }

    void card(Canvas& cv, int x, int y, int w, int h, Level l) const override
    {
        switch (l) {
        case Level::Ok: cv.fillRoundRect(x, y, w, h, 8, cv.color565(16, 52, 44)); break;
        case Level::Warn: cv.fillRoundRect(x, y, w, h, 8, cv.color565(70, 36, 10)); break;
        case Level::Crit: cv.fillRoundRect(x, y, w, h, 8, cv.color565(80, 14, 14)); break;
        default: cv.fillRoundRect(x, y, w, h, 10, cv.color565(40, 44, 54)); break;
        }
    }

    void status_dot(Canvas& cv, int cx, int cy, Level l) const override
    {
        cv.fillCircle(cx, cy, 5, c565(cv, level_rgb(l)));
    }

    // ---- the dashboards ----

    void overview(Canvas& cv, const OverviewView& v, const HeaderSpec& h, OverviewHits& hits) const override
    {
        constexpr int kGap = 4, kTileW = (kW - 12 - 2 * kGap) / 3, kProblemsY = kH - 26;
        constexpr int kTileH = (kProblemsY - kContentY - kGap) / 2;
        background(cv);
        header(cv, h);
        hits.action = action_hit();
        if (!v.have) {
            message(cv, v.waiting);
            return;
        }
        for (std::size_t i = 0; i < v.tiles.size() && i < 6; ++i) {
            const int x = 6 + int(i % 3) * (kTileW + kGap), y = kContentY + int(i / 3) * (kTileH + kGap);
            hits.tiles[i] = {x, y, kTileW, kTileH};
            tile(cv, v.tiles[i], x, y, kTileW, kTileH);
        }
        hits.problems = {0, kProblemsY - 2, kW, kH - kProblemsY + 2};
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        std::string line;
        for (const auto& p : v.problems) line += (line.empty() ? "" : "  |  ") + p;
        const int ly = kProblemsY + (kH - kProblemsY) / 2;
        const Rgb hc = level_rgb(v.level);
        if (line.empty()) {
            text(cv, v.failed ? "Can't reach the desk" : "Nothing wrong", 8, ly,
                 v.failed ? level_rgb(Level::Warn) : mix({0, 0, 0}, level_rgb(Level::Ok), 0.8f));
        } else {
            cv.fillCircle(12, ly, 4, c565(cv, hc));
            text(cv, fit(cv, line, kW - 30), 22, ly, hc);
        }
    }

    static void tile(Canvas& cv, const TileView& t, int x, int y, int w, int h)
    {
        const Rgb c = level_rgb(t.level);
        const bool alarm = t.level == Level::Warn || t.level == Level::Crit;
        cv.fillRoundRect(x, y, w, h, 8, alarm ? c565(cv, c, 0.22f) : cv.color565(30, 33, 41));
        if (alarm) cv.drawRoundRect(x, y, w, h, 8, c565(cv, c, 0.7f));
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        text(cv, t.label, x + 7, y + 10, {160, 165, 178});
        cv.fillCircle(x + w - 10, y + 10, 4, c565(cv, c));
        cv.setFont(&fonts::FreeSansBold18pt7b);
        const int vw = text(cv, t.value, x + 6, y + 33, alarm ? c : Rgb{240, 242, 246});
        cv.setFont(&fonts::Font2);
        if (vw + text_w(cv, t.unit) < w - 12) text(cv, t.unit, x + 8 + vw, y + 38, {160, 165, 178});
        text(cv, fit(cv, t.sub, w - 12), x + 7, y + 54, {150, 155, 168});
        const int sx = x + 6, sw = w - 12, sy = y + 63, sh = h - 63 - 5;
        if (t.bar >= 0) {
            cv.fillRoundRect(sx, sy + sh / 2 - 4, sw, 9, 3, cv.color565(48, 52, 62));
            const int fw = int(std::clamp(t.bar, 0.0f, 1.0f) * sw);
            if (fw > 0) cv.fillRoundRect(sx, sy + sh / 2 - 4, std::max(fw, 6), 9, 3, c565(cv, c));
        } else if (!t.spark.v.empty()) {
            const Rgb line = alarm ? c : kLine[0];
            plot(cv, t.spark.v, t.spark.lo, t.spark.hi, sx, sy, sw, sh, line, mix({0, 0, 0}, line, 0.22f), true);
        }
    }

    void page(Canvas& cv, const PageView& v, const HeaderSpec& h, PageHits& hits) const override
    {
        background(cv);
        header(cv, h);
        if (!v.have) {
            message(cv, v.waiting);
            return;
        }
        constexpr int kRowH = 24, kGap = 4;
        const int graphs = int(std::min<std::size_t>(v.graphs.size(), 3));
        const int max_rows = graphs ? 6 : (kH - kContentY - 2) / kRowH;
        const int rows = int(std::min<std::size_t>(v.rows.size(), std::size_t(max_rows)));
        const int rows_y = graphs ? kH - rows * kRowH - 2 : kContentY + 2;
        const int gh = graphs ? (rows_y - kContentY - kGap * graphs) / graphs : 0;
        for (int i = 0; i < graphs; ++i) graph(cv, v.graphs[std::size_t(i)], 6, kContentY + i * (gh + kGap), kW - 12, gh);
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        for (int i = 0; i < rows; ++i) {
            page_row(cv, v.rows[std::size_t(i)], rows_y + i * kRowH, kRowH);
            hits.set(std::size_t(i), {0, rows_y + i * kRowH, kW, kRowH});
        }
        if (v.failed) put(cv, &fonts::Font2, "old", kW - 8, kContentY + 2, level_rgb(Level::Warn), lgfx::textdatum_t::top_right);
    }

    static void graph(Canvas& cv, const GraphView& g, int x, int y, int w, int h)
    {
        constexpr int kLabelH = 18;
        cv.fillRoundRect(x, y, w, h, 6, cv.color565(30, 33, 41));
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        const std::string title = g.unit.empty() ? g.label : g.label + " " + g.unit;
        int right = x + w - 6;
        for (std::size_t i = g.lines.size(); i-- > 0;) {
            const LineView& l = g.lines[i];
            const std::string txt = (g.lines.size() > 1 ? l.name + " " : "") + fmt_value(last_value(l.v));
            right -= text_w(cv, txt);
            text(cv, txt, right, y + kLabelH / 2 + 1, kLine[i % 4]);
            right -= 10;
        }
        text(cv, fit(cv, title, right - x - 10), x + 6, y + kLabelH / 2 + 1, {175, 180, 190});
        const int px = x + 4, pw = w - 8, py = y + kLabelH + 2, ph = h - kLabelH - 6;
        if (ph < 8) return;
        cv.fillRect(px, py + ph / 2, pw, 1, cv.color565(44, 48, 58));
        cv.fillRect(px, py + ph - 1, pw, 1, cv.color565(52, 56, 66));
        for (std::size_t i = 0; i < g.lines.size(); ++i) {
            const Rgb c = kLine[i % 4];
            plot(cv, g.lines[i].v, g.lo, g.hi, px, py, pw, ph, c, mix({0, 0, 0}, c, 0.25f), i == 0);
        }
        put(cv, &fonts::Font0, fmt_value(g.hi).c_str(), px + 2, py + 1, {120, 125, 135}, lgfx::textdatum_t::top_left);
    }

    static void page_row(Canvas& cv, const RowView& r, int y, int h)
    {
        if (r.level == Level::Section) {
            cv.fillRect(10, y + 3, kW - 20, 1, cv.color565(52, 56, 66));
            text(cv, r.label, 10, y + h / 2 + 3, {130, 135, 148});
            return;
        }
        const Rgb c = level_rgb(r.level);
        const int ty = r.bar >= 0 ? y + 8 : y + h / 2;
        const int vw = text_w(cv, r.value);
        text(cv, r.value, kW - 10 - vw, ty, c);
        text(cv, fit(cv, r.label, kW - 30 - vw), 10, ty, {200, 204, 212});
        if (r.bar >= 0) {
            const int bw = kW - 20;
            cv.fillRoundRect(10, y + 17, bw, 5, 2, cv.color565(44, 48, 58));
            const int fw = int(std::clamp(r.bar, 0.0f, 1.0f) * bw);
            if (fw > 0) cv.fillRoundRect(10, y + 17, std::max(fw, 4), 5, 2, c565(cv, c));
        }
    }

    // ---- launcher: a card grid sized to the app count ----

    // A card grid: the apps, then the places, sized to the count (3 x 3 up
    // to 9, else 4 x 3 a page), page dots when there are more.
    void launcher(Canvas& cv, const std::vector<AppView>& apps, const std::vector<PlaceView>& places, int page,
                  LauncherHits& hits) const override
    {
        constexpr int kRows = 3, kMargin = 4, kGap = 4, kStripH = 6;
        const std::vector<LauncherItem> items = launcher_items(apps, places);
        const int n = int(items.size());
        const int cols = n <= 9 ? 3 : 4, per_page = cols * kRows;
        const int pages = n == 0 ? 1 : (n + per_page - 1) / per_page;
        const int cw = (kW - 2 * kMargin - (cols - 1) * kGap) / cols;
        const int ch = (kH - kContentY - (pages > 1 ? 12 : 4) - (kRows - 1) * kGap) / kRows;
        background(cv);
        HeaderSpec h;
        h.title = "Apps";
        header(cv, h);
        hits.close = close_hit();
        launcher_page(hits, items, std::size_t(page * per_page), per_page);
        const bool big = cols == 3;
        for (int slot = 0; slot < per_page; ++slot) {
            const int idx = page * per_page + slot;
            if (idx >= n) break;
            const LauncherItem& it = items[std::size_t(idx)];
            const int x = kMargin + (slot % cols) * (cw + kGap), y = kContentY + (slot / cols) * (ch + kGap);
            launcher_hit(hits, it, {x, y, cw, ch});
            const std::uint16_t accent = it.app != nullptr ? it.app->color : cv.color565(110, 120, 140);
            cv.fillRoundRect(x, y, cw, ch, 8, cv.color565(40, 44, 54));
            cv.fillRoundRect(x, y, cw, kStripH * 2, 8, accent);
            cv.fillRect(x, y + kStripH, cw, kStripH, cv.color565(40, 44, 54));
            const int label_y = y + kStripH + (ch - kStripH) * 2 / 5;
            // The big face where the whole name fits, else the small one: a
            // name is never cut ("Now Playing", "Photo Booth").
            const lgfx::IFont* f = big ? static_cast<const lgfx::IFont*>(&fonts::FreeSansBold9pt7b) : &fonts::Font2;
            cv.setFont(f);
            if (big && cv.textWidth(it.label()) > cw - 8) {
                f = &fonts::Font2;
                cv.setFont(f);
            }
            put(cv, f, ellipsize(cv, it.label(), cw - 8).c_str(), x + cw / 2, label_y, {245, 245, 245},
                lgfx::textdatum_t::middle_center);
            if (it.app == nullptr) continue;
            const AppView& a = *it.app;
            const char* line = !a.status.empty() ? a.status.c_str() : a.subtitle;
            cv.setFont(&fonts::Font2);
            if (line != nullptr && line[0] != '\0') {
                put(cv, &fonts::Font2, ellipsize(cv, line, cw - 8).c_str(), x + cw / 2, label_y + (big ? 22 : 20),
                    !a.status.empty() ? lighten(a.color) : Rgb{140, 145, 158}, lgfx::textdatum_t::middle_center);
            }
        }
        if (pages > 1) {
            int dx = (kW - pages * 12) / 2 + 6;
            for (int i = 0; i < pages; ++i, dx += 12) {
                cv.fillCircle(dx, kH - 6, 3, i == page ? cv.color565(235, 235, 235) : cv.color565(90, 95, 105));
            }
        }
    }

    static Rgb lighten(std::uint16_t c)
    {
        const int r = ((c >> 11) & 0x1F) * 255 / 31, g = ((c >> 5) & 0x3F) * 255 / 63, b = (c & 0x1F) * 255 / 31;
        return {std::uint8_t((r + 255) / 2), std::uint8_t((g + 255) / 2), std::uint8_t((b + 255) / 2)};
    }

    // The volume / brightness pop-up while sliding on the player: a panel at
    // the side with the symbol, a bar and the percent.
    bool level(Canvas& cv, bool light, int pct) const override
    {
        constexpr int kPw = 76, kPh = 176, y = 30;
        const int x = light ? 10 : kW - 10 - kPw;
        const Rgb lit = light ? Rgb{240, 200, 90} : Rgb{90, 160, 240};
        cv.fillRoundRect(x, y, kPw, kPh, 12, cv.color565(20, 22, 28));
        cv.drawRoundRect(x, y, kPw, kPh, 12, cv.color565(70, 75, 88));
        glyph(cv, light ? Glyph::Sun : pct == 0 ? Glyph::Mute : Glyph::Speaker, x + kPw / 2, y + 22, 22,
              {235, 235, 240}, {20, 22, 28});
        constexpr int kBw = 22, kBy = y + 42, kBh = kPh - 42 - 34;
        const int bx = x + (kPw - kBw) / 2;
        cv.fillRoundRect(bx, kBy, kBw, kBh, 8, cv.color565(40, 44, 54));
        const int f = kBh * std::clamp(pct, 0, 100) / 100;
        if (f > 0) cv.fillRoundRect(bx, kBy + kBh - f, kBw, std::max(f, 10), 8, c565(cv, lit));
        char b[8];
        std::snprintf(b, sizeof(b), "%d%%", pct);
        put(cv, &fonts::FreeSansBold9pt7b, b, x + kPw / 2, y + kPh - 16, {245, 245, 245}, lgfx::textdatum_t::middle_center);
        return true;
    }

    // ---- HUD over the face ----

    void hud(Canvas& cv, const HudView& v, HudHits& hits) const override
    {
        hits = {};
        Rect& strip = hits.strip;
        status_chip(cv, v);
        if (cv.width() < 200) return;
        hits.quick = clock(cv, v);
        hits.admin = admin_chip(cv, v);
        if (v.boot_hint && !v.balloon) boot_hint(cv);
        else if (!v.balloon) strip = v.stats ? stats_strip(cv, v) : line_strip(cv, v);
    }

    static Rect line_strip(Canvas& cv, const HudView& v)
    {
        if (v.line.empty()) return {};
        constexpr int kStripH = 28, kTextMax = 206;
        const bool glyph = v.line_icon != HudView::LineIcon::None;
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        // Font2 has no "\u00B0": split there and draw a small ring instead.
        const std::string text = fit(cv, v.line, kTextMax);
        std::vector<std::string> parts;
        for (std::size_t from = 0;;) {
            const std::size_t at = text.find("\xC2\xB0", from);
            parts.push_back(text.substr(from, at == std::string::npos ? std::string::npos : at - from));
            if (at == std::string::npos) break;
            from = at + 2;
        }
        constexpr int kDegW = 7;
        int text_w = 0;
        for (const auto& p : parts) text_w += cv.textWidth(p.c_str());
        text_w += kDegW * static_cast<int>(parts.size() - 1);
        const int pad = glyph ? 32 : 14;
        const int w = pad + text_w + 14;
        const int x0 = cv.width() / 2 - w / 2, y0 = cv.height() - kStripH - 6, cy = y0 + kStripH / 2;
        const Rgb accent = v.line_icon == HudView::LineIcon::Paused    ? Rgb{235, 200, 90}
                           : v.line_icon == HudView::LineIcon::Playing ? Rgb{90, 160, 240}
                                                                       : Rgb{80, 86, 98};
        cv.begin_group(x0, y0, w, kStripH);
        cv.fillRoundRect(x0, y0, w, kStripH, kStripH / 2, cv.color565(20, 22, 28));
        cv.drawRoundRect(x0, y0, w, kStripH, kStripH / 2, c565(cv, accent));
        if (glyph) line_glyph(cv, v.line_icon, x0 + 18, cy, accent);
        const Rgb fg{225, 228, 235};
        int x = x0 + pad;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            put(cv, &fonts::Font2, parts[i].c_str(), x, cy, fg);
            x += cv.textWidth(parts[i].c_str());
            if (i + 1 < parts.size()) {
                cv.drawRoundRect(x + 1, cy - 7, 5, 5, 2, c565(cv, fg));
                x += kDegW;
            }
        }
        cv.end_group();
        return {x0, y0, w, kStripH};
    }

    static constexpr int kChipY = 4, kChipH = 18, kDotR = 4;

    static void status_chip(Canvas& cv, const HudView& v)
    {
        if (v.status == nullptr) return;
        const int w = cv.width();
        const bool dim_phase = v.status_pulse && ((v.now_ms / 400u) % 2u == 1u);
        const Rgb s = v.status_rgb;
        const std::uint16_t dot = dim_phase ? cv.color565(s.r / 3, s.g / 3, s.b / 3) : c565(cv, s);
        if (w < 200) {
            const int cx = w / 2;
            cv.begin_group(cx - kDotR - 2, kChipY, 2 * (kDotR + 2), kChipH);
            cv.fillCircle(cx, kChipY + kChipH / 2, kDotR, dot);
            cv.end_group();
            return;
        }
        const int text_w = int(std::strlen(v.status)) * 8;
        const int chip_w = 8 + 2 * kDotR + 6 + text_w + 8;
        const int x0 = w / 2 - chip_w / 2;
        cv.begin_group(x0, kChipY, chip_w, kChipH);
        cv.fillRoundRect(x0, kChipY, chip_w, kChipH, kChipH / 2, cv.color565(20, 22, 28));
        cv.drawRoundRect(x0, kChipY, chip_w, kChipH, kChipH / 2, cv.color565(s.r / 2, s.g / 2, s.b / 2));
        cv.fillCircle(x0 + 8 + kDotR, kChipY + kChipH / 2, kDotR, dot);
        put(cv, &fonts::Font2, v.status, x0 + 8 + 2 * kDotR + 6, kChipY + kChipH / 2, {235, 235, 235});
        cv.end_group();
    }

    // The gear (quick settings) and the clock beside it, top right: one
    // target, at least 44 px for a finger. The gear shows before the clock
    // has synced, so the way in is always there.
    static Rect clock(Canvas& cv, const HudView& v)
    {
        const int w = cv.width();
        constexpr int kClockW = 46, kGearW = 26;
        const bool has_clock = v.clock[0] != '\0';
        const int x0 = w - kClockW - 4;
        const int gx0 = (has_clock ? x0 - 4 : w - 4) - kGearW;
        const int gx = gx0 + kGearW / 2, gy = kChipY + kChipH / 2;
        const auto gear = cv.color565(170, 175, 190), bg = cv.color565(20, 22, 28);
        cv.begin_group(gx0, kChipY, kGearW, kChipH);
        cv.fillRoundRect(gx0, kChipY, kGearW, kChipH, 4, bg);
        for (int i = 0; i < 4; ++i) {
            static constexpr int kDx[] = {0, 5, 0, -5}, kDy[] = {-5, 0, 5, 0};
            cv.fillRect(gx + kDx[i] - 1, gy + kDy[i] - 1, 3, 3, gear);
            static constexpr int kEx[] = {3, 3, -3, -3}, kEy[] = {-3, 3, 3, -3};
            cv.fillRect(gx + kEx[i] - 1, gy + kEy[i] - 1, 3, 3, gear);
        }
        cv.fillCircle(gx, gy, 4, gear);
        cv.fillCircle(gx, gy, 2, bg);
        cv.end_group();
        if (has_clock) {
            cv.begin_group(x0, kChipY, kClockW, kChipH);
            cv.fillRoundRect(x0, kChipY, kClockW, kChipH, 4, bg);
            put(cv, &fonts::Font2, v.clock, x0 + kClockW / 2, kChipY + kChipH / 2, {200, 205, 215},
                lgfx::textdatum_t::middle_center);
            cv.end_group();
        }
        const int hx = std::min(gx0 - 6, w - 56);
        return {hx, 0, w - hx, 44};
    }

    static Rect admin_chip(Canvas& cv, const HudView& v)
    {
        if (v.admin_left <= 0) return {};
        char label[48];
        std::snprintf(label, sizeof(label), "ADMIN %d:%02d%s%.12s  | End", v.admin_left / 60, v.admin_left % 60,
                      v.admin_name.empty() ? "" : "  ", v.admin_name.c_str());
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        const int chip_w = cv.textWidth(label) + 20;
        const int x0 = cv.width() / 2 - chip_w / 2, y0 = kChipY + kChipH + 4;
        cv.begin_group(x0, y0, chip_w, kChipH);
        cv.fillRoundRect(x0, y0, chip_w, kChipH, kChipH / 2, cv.color565(110, 40, 20));
        cv.drawRoundRect(x0, y0, chip_w, kChipH, kChipH / 2, cv.color565(255, 140, 60));
        put(cv, &fonts::Font2, label, x0 + chip_w / 2, y0 + kChipH / 2, {255, 225, 200}, lgfx::textdatum_t::middle_center);
        cv.end_group();
        return {x0, y0, chip_w, kChipH};
    }

    static void boot_hint(Canvas& cv)
    {
        const char* kHint = kFaceHint;
        const int w = cv.width(), h = cv.height();
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        const int box_w = cv.textWidth(kHint) + 20, box_h = 18;
        const int x0 = w / 2 - box_w / 2, y0 = h - box_h - 4;
        cv.begin_group(x0, y0, box_w, box_h);
        cv.fillRoundRect(x0, y0, box_w, box_h, box_h / 2, cv.color565(20, 22, 28));
        put(cv, &fonts::Font2, kHint, w / 2, y0 + box_h / 2, {170, 175, 185}, lgfx::textdatum_t::middle_center);
        cv.end_group();
    }

    static Rect stats_strip(Canvas& cv, const HudView& v)
    {
        if (!v.stats) return {};
        constexpr int kStripH = 22;
        Rgb dot{110, 115, 125};
        if (v.desk_ok && v.level != Level::Unknown) dot = level_rgb(v.level);
        std::string cpu = v.cpu >= 0 ? "CPU " + std::to_string(v.cpu) + "%" : "";
        std::string temp = v.temp >= 0 ? std::to_string(v.temp) : "";
        std::string disk = v.disk >= 0 ? "DISK " + std::to_string(v.disk) + "%" : "";
        if (!v.desk_ok) cpu = "desk offline", temp.clear(), disk.clear();
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        constexpr int kSep = 14, kDeg = 14;
        int tw = cv.textWidth(cpu.c_str());
        if (!temp.empty()) tw += kSep + cv.textWidth(temp.c_str()) + kDeg;
        if (!disk.empty()) tw += kSep + cv.textWidth(disk.c_str());
        const int w = 8 + 8 + 6 + tw + 10;
        const int x0 = cv.width() / 2 - w / 2, y0 = cv.height() - kStripH - 2, cy = y0 + kStripH / 2;
        cv.begin_group(x0, y0, w, kStripH);
        cv.fillRoundRect(x0, y0, w, kStripH, kStripH / 2, cv.color565(20, 22, 28));
        cv.fillCircle(x0 + 12, cy, 4, c565(cv, dot));
        const Rgb fg{200, 205, 215};
        int x = x0 + 22;
        put(cv, &fonts::Font2, cpu.c_str(), x, cy, fg);
        x += cv.textWidth(cpu.c_str());
        if (!temp.empty()) {
            x += kSep;
            put(cv, &fonts::Font2, temp.c_str(), x, cy, fg);
            x += cv.textWidth(temp.c_str());
            cv.drawRoundRect(x + 1, cy - 6, 5, 5, 2, c565(cv, fg));
            put(cv, &fonts::Font2, "C", x + 6, cy, fg);
            x += kDeg;
        }
        if (!disk.empty()) put(cv, &fonts::Font2, disk.c_str(), x + kSep, cy, fg);
        cv.end_group();
        return {x0, y0, w, kStripH};
    }
};

} // namespace

const Skin& default_skin()
{
    static const DefaultSkin s;
    return s;
}

} // namespace stackchan::ui::detail
