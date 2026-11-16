// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// The app screens' Default look (Skin's base implementations): what the
// player, clock, camera and photos drew before themes, so Default stays as it
// was. The other skins override what they lay out their own way.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "skins.hpp"

namespace stackchan::ui {

using detail::put;

namespace {

constexpr int kW = 320, kH = 240;

std::uint16_t c(Canvas& cv, std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    return cv.color565(r, g, b);
}

} // namespace

namespace detail {

void thick(Canvas& cv, int x0, int y0, int x1, int y1, int t, std::uint16_t col)
{
    const float dx = float(x1 - x0), dy = float(y1 - y0);
    const float len = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
    const int ox = int(std::lround(-dy / len * t / 2)), oy = int(std::lround(dx / len * t / 2));
    cv.fillTriangle(x0 + ox, y0 + oy, x1 + ox, y1 + oy, x1 - ox, y1 - oy, col);
    cv.fillTriangle(x0 + ox, y0 + oy, x1 - ox, y1 - oy, x0 - ox, y0 - oy, col);
}

std::string fmt_time(std::uint32_t ms)
{
    const std::uint32_t s = ms / 1000;
    char buf[24];
    if (s >= 3600) std::snprintf(buf, sizeof(buf), "%u:%02u:%02u", unsigned(s / 3600), unsigned(s / 60 % 60), unsigned(s % 60));
    else std::snprintf(buf, sizeof(buf), "%u:%02u", unsigned(s / 60), unsigned(s % 60));
    return buf;
}

std::string ellipsize(Canvas& cv, std::string s, int w)
{
    if (cv.textWidth(s.c_str()) <= w) return s;
    while (!s.empty() && cv.textWidth((s + "...").c_str()) > w) s.pop_back();
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s + "...";
}

std::vector<LauncherItem> launcher_items(const std::vector<AppView>& apps, const std::vector<PlaceView>& places)
{
    std::vector<LauncherItem> out;
    for (const AppView& a : apps) out.push_back({&a, nullptr});
    // A list shows everything once: a place that is also an app (a desktop
    // shortcut to Music, to Settings) is left out here.
    std::size_t shown = 0;
    for (const PlaceView& p : places) {
        if (shown >= 4) break;
        const bool twice = std::any_of(apps.begin(), apps.end(),
                                       [&p](const AppView& a) { return strcasecmp(a.label, p.label) == 0; });
        if (twice) continue;
        out.push_back({nullptr, &p});
        ++shown;
    }
    return out;
}

void launcher_page(LauncherHits& hits, const std::vector<LauncherItem>& items, std::size_t from, int per_page)
{
    std::size_t apps = 0;
    while (apps < items.size() && items[apps].app != nullptr) ++apps;
    hits.first = int(std::min(from, apps));
    hits.count = 0;
    hits.place_count = 0;
    hits.per_page = per_page;
    hits.pages = items.empty() ? 1 : int((items.size() + std::size_t(per_page) - 1) / std::size_t(per_page));
}

void launcher_hit(LauncherHits& hits, const LauncherItem& it, Rect r)
{
    if (it.app != nullptr) {
        if (hits.count < 16) hits.apps[hits.count++] = r;
    } else if (hits.place_count < 4) {
        hits.places[hits.place_count] = r;
        hits.place_ids[hits.place_count++] = it.place->id;
    }
}

std::vector<std::string> wrap_lines(Canvas& cv, const std::string& text, int w, int max_lines)
{
    std::vector<std::string> out;
    std::string rest = text;
    while (!rest.empty() && int(out.size()) < max_lines) {
        if (int(out.size()) == max_lines - 1) {
            out.push_back(ellipsize(cv, rest, w));
            break;
        }
        std::size_t n = rest.size();
        while (n > 0 && cv.textWidth(rest.substr(0, n).c_str()) > w) {
            const std::size_t sp = rest.rfind(' ', n - 1);
            n = (sp == std::string::npos || sp == 0) ? n - 1 : sp;
        }
        if (n == 0) n = 1;
        out.push_back(rest.substr(0, n));
        rest = rest.substr(std::min(rest.size(), n + (n < rest.size() && rest[n] == ' ' ? 1 : 0)));
    }
    return out;
}

void heart(Canvas& cv, int cx, int cy, int r, std::uint16_t col)
{
    const int lobe = r / 2 + 1;
    cv.fillCircle(cx - r / 2, cy - r / 4, lobe, col);
    cv.fillCircle(cx + r / 2, cy - r / 4, lobe, col);
    cv.fillTriangle(cx - r, cy - r / 8, cx + r, cy - r / 8, cx, cy + r, col);
}

// The shapes every skin's glyphs start from, ~size px tall, centred.
void shape(Canvas& cv, Glyph g, int cx, int cy, int size, Rgb rgb, Rgb hole)
{
    const std::uint16_t col = c565(cv, rgb), cut = c565(cv, hole);
    const float k = size / 26.0f;
    auto S = [k](float v) { return int(std::lround(v * k)); };
    switch (g) {
    case Glyph::None: break;
    case Glyph::Play: cv.fillTriangle(cx - S(8), cy - S(13), cx - S(8), cy + S(13), cx + S(13), cy, col); break;
    case Glyph::Pause:
        cv.fillRect(cx - S(10), cy - S(12), S(7), S(24), col);
        cv.fillRect(cx + S(3), cy - S(12), S(7), S(24), col);
        break;
    case Glyph::Prev:
        cv.fillRect(cx - S(12), cy - S(10), std::max(2, S(4)), S(20), col);
        cv.fillTriangle(cx + S(11), cy - S(10), cx + S(11), cy + S(10), cx - S(7), cy, col);
        break;
    case Glyph::Next:
        cv.fillRect(cx + S(8), cy - S(10), std::max(2, S(4)), S(20), col);
        cv.fillTriangle(cx - S(11), cy - S(10), cx - S(11), cy + S(10), cx + S(7), cy, col);
        break;
    case Glyph::Rewind:
    case Glyph::Back15:
    case Glyph::Forward: {
        const int d = g == Glyph::Forward ? 1 : -1;
        for (int i = 0; i < 2; ++i) {
            const int tip = cx + d * (i == 0 ? S(2) : S(13)), base = tip - d * S(11);
            cv.fillTriangle(base, cy - S(15), base, cy + S(1), tip, cy - S(7), col);
        }
        cv.setFont(&fonts::Font2);
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(col);
        cv.drawString(g == Glyph::Back15 ? "15" : "30", cx, cy + S(12));
        break;
    }
    case Glyph::Stop: cv.fillRect(cx - S(8), cy - S(8), S(16), S(16), col); break;
    case Glyph::Speaker:
    case Glyph::Mute:
        cv.fillRect(cx - S(13), cy - S(4), S(6), S(9), col);
        cv.fillTriangle(cx - S(10), cy, cx - S(1), cy - S(10), cx - S(1), cy + S(10), col);
        if (g == Glyph::Speaker) {
            cv.fillRect(cx + S(3), cy - S(4), std::max(2, S(3)), S(9), col);
            cv.fillRect(cx + S(9), cy - S(8), std::max(2, S(3)), S(17), col);
        } else {
            thick(cv, cx + S(3), cy - S(6), cx + S(13), cy + S(6), std::max(2, S(3)), col);
            thick(cv, cx + S(3), cy + S(6), cx + S(13), cy - S(6), std::max(2, S(3)), col);
        }
        break;
    case Glyph::Sun:
        for (int i = 0; i < 8; ++i) {
            static constexpr int kRx[] = {0, 8, 11, 8, 0, -8, -11, -8}, kRy[] = {-11, -8, 0, 8, 11, 8, 0, -8};
            cv.fillCircle(cx + S(kRx[i]), cy + S(kRy[i]), std::max(1, S(2)), col);
        }
        cv.fillCircle(cx, cy, S(6), col);
        break;
    case Glyph::Heart: heart(cv, cx, cy + S(1), S(12), col); break;
    case Glyph::HeartOff:
        heart(cv, cx, cy + S(1), S(12), col);
        heart(cv, cx, cy + S(1), S(12) - 3, cut); 
        break;
    case Glyph::Moon:
        cv.fillCircle(cx, cy, S(11), col);
        cv.fillCircle(cx + S(6), cy - S(5), S(10), cut);
        break;
    case Glyph::Info:
        cv.fillCircle(cx, cy, S(12), col);
        cv.fillRect(cx - S(2), cy - S(2), std::max(2, S(4)), S(9), cut);
        cv.fillCircle(cx, cy - S(6), std::max(1, S(2)), cut);
        break;
    case Glyph::Plus:
        cv.fillRect(cx - S(14), cy - S(3), S(28), S(6), col);
        cv.fillRect(cx - S(3), cy - S(14), S(6), S(28), col);
        break;
    case Glyph::Minus: cv.fillRect(cx - S(14), cy - S(3), S(28), S(6), col); break;
    case Glyph::Gear:
        for (int i = 0; i < 4; ++i) {
            static constexpr int kDx[] = {0, 9, 0, -9}, kDy[] = {-9, 0, 9, 0};
            static constexpr int kEx[] = {6, 6, -6, -6}, kEy[] = {-6, 6, 6, -6};
            cv.fillRect(cx + S(kDx[i]) - S(3), cy + S(kDy[i]) - S(3), S(6), S(6), col);
            cv.fillRect(cx + S(kEx[i]) - S(3), cy + S(kEy[i]) - S(3), S(6), S(6), col);
        }
        cv.fillCircle(cx, cy, S(8), col);
        cv.fillCircle(cx, cy, S(4), cut);
        break;
    case Glyph::Camera:
        cv.fillRoundRect(cx - S(13), cy - S(7), S(26), S(18), S(3), col);
        cv.fillRect(cx - S(5), cy - S(11), S(10), S(5), col);
        cv.fillCircle(cx, cy + S(2), S(6), cut);
        cv.fillCircle(cx, cy + S(2), S(4), col);
        break;
    case Glyph::Photos:
        cv.drawRect(cx - S(13), cy - S(10), S(26), S(20), col);
        cv.drawRect(cx - S(12), cy - S(9), S(24), S(18), col);
        cv.fillTriangle(cx - S(10), cy + S(7), cx - S(2), cy - S(3), cx + S(5), cy + S(7), col);
        cv.fillCircle(cx + S(6), cy - S(4), S(3), col);
        break;
    case Glyph::Shuffle:
        thick(cv, cx - S(12), cy - S(7), cx + S(8), cy + S(7), std::max(2, S(3)), col);
        thick(cv, cx - S(12), cy + S(7), cx + S(8), cy - S(7), std::max(2, S(3)), col);
        cv.fillTriangle(cx + S(6), cy - S(12), cx + S(6), cy - S(2), cx + S(13), cy - S(7), col);
        cv.fillTriangle(cx + S(6), cy + S(2), cx + S(6), cy + S(12), cx + S(13), cy + S(7), col);
        break;
    case Glyph::Folder:
        cv.fillRoundRect(cx - S(13), cy - S(9), S(11), S(6), S(2), col);
        cv.fillRoundRect(cx - S(13), cy - S(6), S(26), S(17), S(2), col);
        break;
    case Glyph::Note:
        cv.fillCircle(cx - S(5), cy + S(7), S(5), col);
        cv.fillRect(cx - S(1), cy - S(12), std::max(2, S(3)), S(19), col);
        cv.fillTriangle(cx - S(1), cy - S(12), cx + S(10), cy - S(6), cx - S(1), cy - S(4), col);
        break;
    case Glyph::Film:
        cv.fillRect(cx - S(12), cy - S(10), S(24), S(20), col);
        for (int i = 0; i < 4; ++i) {
            cv.fillRect(cx - S(10), cy - S(8) + i * S(5), S(3), S(3), cut);
            cv.fillRect(cx + S(7), cy - S(8) + i * S(5), S(3), S(3), cut);
        }
        break;
    case Glyph::Close:
        thick(cv, cx - S(8), cy - S(8), cx + S(8), cy + S(8), std::max(2, S(4)), col);
        thick(cv, cx - S(8), cy + S(8), cx + S(8), cy - S(8), std::max(2, S(4)), col);
        break;
    case Glyph::More:
        for (int i = -1; i <= 1; ++i) cv.fillCircle(cx + i * S(11), cy, std::max(2, S(3)), col);
        break;
    }
}

} // namespace detail

using detail::ellipsize;
using detail::fmt_time;
using detail::shape;

// ---- small pieces ------------------------------------------------------------

void Skin::glyph(Canvas& cv, Glyph g, int cx, int cy, int size, Rgb col, Rgb hole) const
{
    shape(cv, g, cx, cy, size, col, hole);
}

void Skin::tile(Canvas& cv, Rect r, const TileSpec& t) const
{
    const Rgb bg = t.danger ? Rgb{120, 50, 54} : t.selected ? Rgb{50, 120, 200} : t.tinted ? t.tint : Rgb{50, 54, 66};
    cv.fillRoundRect(r.x, r.y, r.w, r.h, 10, c565(cv, bg));
    const Rgb fg = t.enabled ? Rgb{245, 245, 245} : Rgb{110, 115, 128};
    int tx = r.x + r.w / 2;
    auto datum = lgfx::textdatum_t::middle_center;
    if (t.glyph != Glyph::None) {
        glyph(cv, t.glyph, r.x + 27, r.y + r.h / 2, 24, fg, bg);
        tx = r.x + 52;
        datum = lgfx::textdatum_t::middle_left;
    }
    const lgfx::IFont* f = t.glyph != Glyph::None ? &fonts::FreeSansBold9pt7b : &fonts::FreeSans9pt7b;
    cv.setFont(f);
    const int room = datum == lgfx::textdatum_t::middle_left ? r.x + r.w - tx - 4 : r.w - 8;
    if (cv.textWidth(t.label) > room) { // a narrow tile: the small font before cutting the name
        f = &fonts::Font2;
        cv.setFont(f);
    }
    const std::string label = ellipsize(cv, t.label, room);
    if (t.sub != nullptr && t.sub[0] != '\0') {
        put(cv, f, label.c_str(), tx, r.y + r.h / 2 - 9, fg, datum);
        cv.setFont(&fonts::Font2);
        put(cv, &fonts::Font2, ellipsize(cv, t.sub, room).c_str(), tx, r.y + r.h / 2 + 10, {170, 175, 188}, datum);
    } else {
        put(cv, f, label.c_str(), tx, r.y + r.h / 2 + 1, fg, datum);
    }
}

void Skin::list_row(Canvas& cv, Rect r, const ListRowSpec& row) const
{
    cv.fillRoundRect(r.x + 3, r.y + 2, r.w - 6, r.h - 4, 6, c(cv, 34, 38, 48));
    const int tx = r.x + (row.thumb > 0 ? 6 + row.thumb + 6 : 10);
    const int right = r.x + r.w - 22;
    cv.setFont(&fonts::Font2);
    cv.setClipRect(tx, r.y, std::max(0, right - tx), r.h);
    const Rgb fg = row.dim ? Rgb{150, 155, 165} : Rgb{240, 240, 245};
    if (row.sub.empty()) {
        const auto lines = detail::wrap_lines(cv, row.title, right - tx - 2, 2);
        for (std::size_t i = 0; i < lines.size(); ++i) {
            put(cv, &fonts::Font2, lines[i].c_str(), tx, r.y + 6 + int(i) * 19, fg, lgfx::textdatum_t::top_left);
        }
    } else {
        // Cut with ".." like the other themes, never mid-letter at the chevron.
        put(cv, &fonts::Font2, ellipsize(cv, row.title, right - tx - 2).c_str(), tx, r.y + 6, fg, lgfx::textdatum_t::top_left);
        put(cv, &fonts::Font2, ellipsize(cv, row.sub, right - tx - 2).c_str(), tx, r.y + 25, {140, 145, 160},
            lgfx::textdatum_t::top_left);
    }
    cv.clearClipRect();
    if (row.progress >= 0) {
        const int w = right - tx - 8;
        cv.fillRect(tx, r.y + r.h - 7, w, 2, c(cv, 60, 64, 74));
        cv.fillRect(tx, r.y + r.h - 7, int(w * std::clamp(row.progress, 0.0f, 1.0f)), 2, c(cv, 90, 160, 240));
    }
    if (row.chevron) put(cv, &fonts::Font2, ">", r.x + r.w - 14, r.y + r.h / 2, {120, 125, 140}, lgfx::textdatum_t::middle_center);
}

void Skin::toolbar(Canvas& cv, Rect r) const
{
    cv.fillRect(r.x, r.y, r.w, r.h, c(cv, 24, 24, 32));
}

void Skin::notice(Canvas& cv, const char* text) const
{
    cv.fillRoundRect(40, kH / 2 - 26, kW - 80, 52, 12, c(cv, 24, 24, 32));
    cv.drawRoundRect(40, kH / 2 - 26, kW - 80, 52, 12, c(cv, 240, 90, 150));
    put(cv, &fonts::FreeSansBold9pt7b, text, kW / 2, kH / 2, {250, 250, 250}, lgfx::textdatum_t::middle_center);
}

// A raised panel: the title on the left, a close cross on the right.
Rect Skin::sheet(Canvas& cv, Rect r, const char* title) const
{
    constexpr int kTitleH = 30;
    cv.fillRoundRect(r.x - 2, r.y - 2, r.w + 4, r.h + 4, 14, c(cv, 0, 0, 0));
    cv.fillRoundRect(r.x, r.y, r.w, r.h, 12, c(cv, 30, 33, 42));
    cv.drawRoundRect(r.x, r.y, r.w, r.h, 12, c(cv, 70, 76, 92));
    put(cv, &fonts::FreeSansBold9pt7b, title, r.x + 14, r.y + kTitleH / 2 + 1, {200, 204, 214});
    shape(cv, Glyph::Close, r.x + r.w - 22, r.y + kTitleH / 2, 16, {150, 155, 170}, {30, 33, 42});
    return {r.x + 8, r.y + kTitleH, r.w - 16, r.h - kTitleH - 8};
}

// ---- the read-along word -----------------------------------------------------------

namespace detail {
namespace {
int line_h(const lgfx::IFont* f)
{
    lgfx::FontMetrics m{};
    f->getDefaultMetric(&m);
    return m.height;
}

// `word` in f as one line, or two broken after the hyphen nearest the middle;
// false if neither fits w x h.
bool fit_word(Canvas& cv, const lgfx::IFont* f, const std::string& word, int w, int h, std::vector<std::string>& out)
{
    cv.setFont(f);
    cv.setTextSize(1);
    const int lh = line_h(f);
    if (lh > h) return false;
    if (cv.textWidth(word.c_str()) <= w) {
        out = {word};
        return true;
    }
    if (2 * lh > h) return false;
    int best = -1, best_w = w + 1;
    for (std::size_t i = 1; i + 1 < word.size(); ++i) {
        if (word[i] != '-') continue;
        const std::string a = word.substr(0, i + 1), b = word.substr(i + 1);
        const int wide = std::max(cv.textWidth(a.c_str()), cv.textWidth(b.c_str()));
        if (wide <= w && wide < best_w) {
            best = int(i);
            best_w = wide;
        }
    }
    if (best < 0) return false;
    out = {word.substr(0, best + 1), word.substr(best + 1)};
    return true;
}
} // namespace

void draw_word(Canvas& cv, Rect r, const std::string& word, Rgb ink, std::initializer_list<const lgfx::IFont*> sizes)
{
    if (word.empty() || sizes.size() == 0) return;
    std::vector<std::string> lines;
    const lgfx::IFont* f = nullptr;
    for (const lgfx::IFont* s : sizes) {
        if (fit_word(cv, s, word, r.w, r.h, lines)) {
            f = s;
            break;
        }
    }
    if (f == nullptr) { // longer than anything: the smallest size, cut
        f = *(sizes.end() - 1);
        cv.setFont(f);
        lines = {ellipsize(cv, word, r.w)};
    }
    cv.setFont(f);
    const int lh = line_h(f), n = int(lines.size());
    const int y0 = r.y + (r.h - lh * n) / 2;
    for (int i = 0; i < n; ++i) {
        put(cv, f, lines[i].c_str(), r.x + r.w / 2, y0 + i * lh + lh / 2, ink, lgfx::textdatum_t::middle_center);
    }
}
} // namespace detail

void Skin::player_word(Canvas& cv, Rect r, const std::string& word, Rgb ink) const
{
    detail::draw_word(cv, r, word, ink, {detail::kWord44, detail::kAquaB26, detail::kAquaB15});
}

void Skin::player_words(Canvas& cv, const PlayerView& v) const
{
    constexpr int kLineH = 4, kLineY = kH - 10, kLineX = 20;
    const Rgb bg = ink(Ink::Bg), dim = ink(Ink::Border);
    cv.fillScreen(c(cv, bg.r, bg.g, bg.b));
    player_word(cv, Rect{8, 24, kW - 16, kH - 72}, v.word, ink(Ink::Text));
    if (!v.info.empty()) {
        const Rgb ic = ink(v.info_level == Level::Crit ? Ink::Crit : Ink::Warn);
        put(cv, font(Font::Body), v.info.c_str(), kW / 2, kH - 34, ic, lgfx::textdatum_t::middle_center);
    }
    const int w = kW - 2 * kLineX;
    cv.fillRoundRect(kLineX, kLineY, w, kLineH, kLineH / 2, c(cv, dim.r, dim.g, dim.b));
    if (v.dur_ms > 0) {
        const int done = static_cast<int>(std::uint64_t(std::min(v.pos_ms, v.dur_ms)) * w / v.dur_ms);
        const Rgb a = ink(Ink::Accent);
        if (done > 0) cv.fillRoundRect(kLineX, kLineY, std::max(done, kLineH), kLineH, kLineH / 2, c(cv, a.r, a.g, a.b));
    }
}

// ---- the player ------------------------------------------------------------------
//   [<]  Track 3 of 12 - Sleep 14m   [...][X]
//   [cover]  Title, two lines / Artist / Album or state
//   ==========O------------------------------   drag to scrub
//   [ skip ]  [ play ]  [ skip ]  [ vol 70 ]

void Skin::player(Canvas& cv, const PlayerView& v, PlayerHits& hits) const
{
    constexpr int kHdrH = 40, kCloseW = 56, kMoreW = 56, kMoreX = kW - kCloseW - kMoreW - 4;
    constexpr int kCover = kPlayerCover, kCoverX = 8, kCoverY = kHdrH + 6, kTextX = kCoverX + kCover + 10;
    constexpr int kPanelY = 136, kBarX = 14, kBarW = kW - 2 * kBarX, kBarY = 148, kCtrlY = 180, kCtrlH = 56;
    constexpr int kPitch = kW / 4;
    const std::uint16_t bar_bg = c(cv, 24, 26, 34), btn_bg = c(cv, 50, 54, 66);
    const Rgb fg{245, 245, 245};

    hits = {};
    hits.back = v.has_back ? Rect{0, 0, 60, kHdrH + 6} : Rect{};
    hits.more = {kMoreX - 6, 0, kMoreW + 8, kHdrH + 6};
    hits.close = {kW - kCloseW - 4, 0, kCloseW + 4, kHdrH + 6};
    hits.cover = v.video ? Rect{} : Rect{kCoverX - 4, kCoverY - 4, kCover + 8, kCover + 8};
    hits.seek = {0, kPanelY, kW, 178 - kPanelY};
    hits.bar_x = kBarX;
    hits.bar_w = kBarW;
    for (int i = 0; i < 4; ++i) hits.ctrl[i] = {i * kPitch, kCtrlY - 4, kPitch, kH - kCtrlY + 4};
    hits.panel_y = kPanelY;

    if (v.word_mode) { // the word where the cover and title go
        cv.fillScreen(c(cv, 16, 18, 24));
        hits.cover = {};
        hits.word = {0, kHdrH + 2, kW, kPanelY - kHdrH - 2};
        player_word(cv, Rect{8, kHdrH + 6, kW - 16, kPanelY - kHdrH - 12}, v.word, {245, 245, 250});
        if (!v.info.empty()) { // Paused / Loading, small under the word
            const Rgb ic = v.info_level == Level::Crit ? Rgb{255, 120, 100} : Rgb{235, 200, 90};
            put(cv, &fonts::FreeSans9pt7b, v.info.c_str(), kW / 2, kPanelY - 8, ic, lgfx::textdatum_t::middle_center);
        }
    } else if (!v.video) {
        cv.fillScreen(c(cv, 16, 18, 24));
        if (v.cover != nullptr) {
            cv.setClipRect(kCoverX, kCoverY, kCover, kCover);
            cv.drawJpg(v.cover, v.cover_len, kCoverX, kCoverY);
            cv.clearClipRect();
        } else {
            cv.fillRoundRect(kCoverX, kCoverY, kCover, kCover, 10, c(cv, 38, 42, 54));
            shape(cv, Glyph::Note, kCoverX + kCover / 2, kCoverY + kCover / 2, 52, {90, 96, 115}, {38, 42, 54});
        }
        if (v.favorite) {
            const int hx = kCoverX + kCover - 13, hy = kCoverY + kCover - 13;
            cv.fillCircle(hx, hy, 12, c(cv, 0, 0, 0));
            detail::heart(cv, hx, hy + 1, 8, c(cv, 235, 60, 90));
        }
        const int text_w = kW - kTextX - 6;
        cv.setFont(&fonts::FreeSansBold12pt7b);
        const auto lines = detail::wrap_lines(cv, v.title, text_w, 2);
        for (std::size_t i = 0; i < lines.size(); ++i) {
            put(cv, &fonts::FreeSansBold12pt7b, lines[i].c_str(), kTextX, kCoverY + int(i) * 25, {240, 240, 245},
                lgfx::textdatum_t::top_left);
        }
        // Artist and album make room for the details button at their right.
        constexpr int kInfoX = kW - 52, kInfoY = kCoverY + 2 * 25 + 2, kInfoW = 46, kInfoH = 38;
        const int line_w = kInfoX - 6 - kTextX;
        cv.setFont(&fonts::FreeSans9pt7b);
        int y = kInfoY;
        if (!v.artist.empty()) {
            put(cv, &fonts::FreeSans9pt7b, ellipsize(cv, v.artist, line_w).c_str(), kTextX, y, {140, 190, 245},
                lgfx::textdatum_t::top_left);
            y += 19;
        }
        const Rgb ic = v.info_level == Level::Crit   ? Rgb{255, 120, 100}
                       : v.info_level == Level::Warn ? Rgb{235, 200, 90}
                                                     : Rgb{150, 155, 170};
        if (!v.info.empty()) put(cv, &fonts::FreeSans9pt7b, ellipsize(cv, v.info, line_w).c_str(), kTextX, y, ic, lgfx::textdatum_t::top_left);
        cv.fillRoundRect(kInfoX, kInfoY - 4, kInfoW, kInfoH, 10, btn_bg);
        shape(cv, Glyph::Info, kInfoX + kInfoW / 2, kInfoY - 4 + kInfoH / 2, 24, fg, {50, 54, 66});
        hits.details = {kInfoX - 8, kInfoY - 12, kW - kInfoX + 8, kPanelY - kInfoY + 12};
    }

    // Header: [<] status [...] [X]
    cv.fillRect(0, 0, kW, kHdrH, bar_bg);
    int title_x = 12;
    if (v.has_back) {
        cv.fillRect(0, 0, 56, kHdrH, btn_bg);
        detail::thick(cv, 32, 11, 23, 20, 4, c565(cv, fg));
        detail::thick(cv, 23, 20, 32, 29, 4, c565(cv, fg));
        title_x = 66;
    }
    cv.fillRoundRect(kMoreX, 3, kMoreW, kHdrH - 6, 8, btn_bg);
    shape(cv, Glyph::More, kMoreX + kMoreW / 2, kHdrH / 2, 26, fg, {0, 0, 0});
    cv.fillRect(kW - kCloseW, 0, kCloseW, kHdrH, btn_bg);
    shape(cv, Glyph::Close, kW - kCloseW / 2, kHdrH / 2, 26, fg, {0, 0, 0});
    cv.setFont(&fonts::FreeSans9pt7b);
    put(cv, &fonts::FreeSans9pt7b, ellipsize(cv, v.video ? v.title : v.header, kMoreX - 8 - title_x).c_str(), title_x,
        kHdrH / 2 + 1, {200, 204, 214});

    if (v.video) cv.fillRect(0, kPanelY, kW, kH - kPanelY, bar_bg);
    cv.fillRoundRect(kBarX, kBarY - 3, kBarW, 6, 3, c(cv, 60, 64, 74));
    int knob = kBarX;
    if (v.dur_ms > 0) {
        const int f = int(std::uint64_t(std::min(v.pos_ms, v.dur_ms)) * kBarW / v.dur_ms);
        knob = kBarX + f;
        cv.fillRoundRect(kBarX, kBarY - 3, std::max(6, f), 6, 3, c(cv, 90, 160, 240));
        cv.fillCircle(knob, kBarY, v.scrubbing ? 11 : 8, c(cv, 230, 235, 245));
    }
    put(cv, &fonts::FreeSans9pt7b, fmt_time(v.pos_ms).c_str(), kBarX - 2, kBarY + 19, {170, 175, 185});
    put(cv, &fonts::FreeSans9pt7b, v.dur_ms ? fmt_time(v.dur_ms).c_str() : "--:--", kBarX + kBarW + 2, kBarY + 19,
        {170, 175, 185}, lgfx::textdatum_t::middle_right);
    if (v.scrubbing) {
        // Under the bar, over the time labels (it says the same, bigger), so
        // the title and artist stay readable.
        const std::string t = fmt_time(v.pos_ms);
        cv.setFont(&fonts::FreeSansBold9pt7b);
        const int bw = cv.textWidth(t.c_str()) + 20, bh = 24;
        const int bx = std::clamp(knob - bw / 2, 4, kW - 4 - bw), by = kBarY + 7;
        cv.fillRoundRect(bx, by, bw, bh, 8, c(cv, 50, 120, 200));
        put(cv, &fonts::FreeSansBold9pt7b, t.c_str(), bx + bw / 2, by + bh / 2 + 1, fg, lgfx::textdatum_t::middle_center);
    }
    for (int i = 0; i < 3; ++i) {
        const bool primary = v.controls[i] == Glyph::Play || v.controls[i] == Glyph::Pause;
        cv.fillRoundRect(i * kPitch + 3, kCtrlY, kPitch - 6, kCtrlH, 10, primary ? c(cv, 50, 120, 200) : btn_bg);
        shape(cv, v.controls[i], i * kPitch + kPitch / 2, kCtrlY + kCtrlH / 2, 26, v.enabled[i] ? fg : Rgb{95, 100, 112}, {0, 0, 0});
    }
    const int vx = 3 * kPitch + 3, vw = kPitch - 6;
    cv.fillRoundRect(vx, kCtrlY, vw, kCtrlH, 10, btn_bg);
    shape(cv, Glyph::Speaker, vx + vw / 2, kCtrlY + 19, 26, v.volume == 0 ? Rgb{235, 120, 100} : fg, {0, 0, 0});
    char vol[24];
    std::snprintf(vol, sizeof(vol), "%d", v.volume);
    put(cv, &fonts::FreeSansBold9pt7b, vol, vx + vw / 2, kCtrlY + kCtrlH - 13, fg, lgfx::textdatum_t::middle_center);
}

// ---- the clock ----------------------------------------------------------------------

namespace {

const char* const kDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
const char* const kMonths[] = {"January", "February", "March", "April", "May", "June",
                               "July", "August", "September", "October", "November", "December"};

} // namespace

namespace detail {

const char* day_name(int wday) { return kDays[std::clamp(wday, 0, 6)]; }
const char* month_name(int mon) { return kMonths[std::clamp(mon, 0, 11)]; }

// "7:05" / "19:05", and whether it's PM.
std::string hm(const std::tm& t, bool h24)
{
    char b[24];
    if (h24) std::snprintf(b, sizeof(b), "%02d:%02d", t.tm_hour, t.tm_min);
    else std::snprintf(b, sizeof(b), "%d:%02d", t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12, t.tm_min);
    return b;
}

// A hand or tick at angle a (clockwise from 12), radius r0..r1.
void spoke(Canvas& cv, int cx, int cy, float a, float r0, float r1, float half_w, std::uint16_t col)
{
    const float sx = std::sin(a), sy = -std::cos(a);
    const float px = -sy * half_w, py = sx * half_w;
    const float x0 = cx + sx * r0, y0 = cy + sy * r0, x1 = cx + sx * r1, y1 = cy + sy * r1;
    cv.fillTriangle(std::lround(x0 + px), std::lround(y0 + py), std::lround(x0 - px), std::lround(y0 - py),
                    std::lround(x1 + px), std::lround(y1 + py), col);
    cv.fillTriangle(std::lround(x0 - px), std::lround(y0 - py), std::lround(x1 - px), std::lround(y1 - py),
                    std::lround(x1 + px), std::lround(y1 + py), col);
    if (half_w >= 2) cv.fillCircle(std::lround(x1), std::lround(y1), std::lround(half_w), col);
}

} // namespace detail

void Skin::clock(Canvas& cv, const ClockView& v, ClockHits& hits) const
{
    const Rgb fg = v.night ? Rgb{150, 30, 20} : Rgb{240, 240, 245};
    const Rgb dim = v.night ? Rgb{100, 20, 15} : Rgb{150, 155, 170};
    const Rgb accent = v.night ? Rgb{120, 40, 20} : Rgb{255, 170, 60};
    hits = {};
    cv.fillScreen(c(cv, 0, 0, 0));
    if (!v.valid) {
        put(cv, &fonts::Font4, "Waiting for time...", kW / 2, kH / 2, dim, lgfx::textdatum_t::middle_center);
        return;
    }
    const bool bar = !v.ambient;
    const int time_y = bar ? 66 : 78, date_y = bar ? 128 : 150, line_y = bar ? 160 : 184;
    const int r = bar ? 86 : 96, dcx = 6 + r, dcy = bar ? 94 : 120, side_x = dcx + r + 12;
    if (v.analog) {
        constexpr float kPi = 3.14159265f;
        cv.fillCircle(dcx, dcy, r, c565(cv, dim));
        cv.fillCircle(dcx, dcy, r - 2, c(cv, 0, 0, 0));
        for (int i = 0; i < 12; ++i) {
            const bool q = i % 3 == 0;
            detail::spoke(cv, dcx, dcy, i * kPi / 6, r - (q ? 16 : 10), r - 5, q ? 2.5f : 1.2f, c565(cv, q ? fg : dim));
        }
        detail::spoke(cv, dcx, dcy, ((v.t.tm_hour % 12) + v.t.tm_min / 60.0f) * kPi / 6, 0, r * 0.52f, 4.0f, c565(cv, fg));
        detail::spoke(cv, dcx, dcy, v.t.tm_min * kPi / 30, 0, r * 0.8f, 2.5f, c565(cv, fg));
        cv.fillCircle(dcx, dcy, 6, c565(cv, accent));
        put(cv, &fonts::FreeSansBold9pt7b, detail::day_name(v.t.tm_wday), side_x, bar ? 30 : 36, fg, lgfx::textdatum_t::top_left);
        char d[64];
        std::snprintf(d, sizeof(d), "%.3s %d", detail::month_name(v.t.tm_mon), v.t.tm_mday);
        put(cv, &fonts::Font4, d, side_x, bar ? 54 : 60, fg, lgfx::textdatum_t::top_left);
    } else {
        const std::string t = detail::hm(v.t, v.h24);
        cv.setFont(&fonts::Font7);
        cv.setTextSize(1);
        const int w1 = std::max<int>(1, cv.textWidth(t.c_str()));
        const float size = std::min(bar ? 1.9f : 2.2f, (v.h24 ? 296.0f : 270.0f) / float(w1));
        cv.setTextSize(size);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(c565(cv, fg));
        const int tcx = kW / 2 - (v.h24 ? 0 : 14);
        cv.drawString(t.c_str(), tcx, time_y);
        cv.setTextSize(1);
        if (!v.h24) {
            put(cv, &fonts::Font4, v.t.tm_hour < 12 ? "AM" : "PM", tcx + int(w1 * size) / 2 + 6, time_y - int(24 * size), dim,
                lgfx::textdatum_t::top_left);
        }
        char d[64];
        std::snprintf(d, sizeof(d), "%s, %s %d", detail::day_name(v.t.tm_wday), detail::month_name(v.t.tm_mon), v.t.tm_mday);
        put(cv, &fonts::Font4, d, kW / 2, date_y, fg, lgfx::textdatum_t::middle_center);
    }
    if (!v.line.empty()) {
        cv.setFont(&fonts::Font2);
        if (v.analog) {
            const auto lines = detail::wrap_lines(cv, v.line, kW - 6 - side_x, 3);
            for (std::size_t i = 0; i < lines.size(); ++i) {
                put(cv, &fonts::Font2, lines[i].c_str(), side_x, (bar ? 104 : 108) + int(i) * 18, v.line_alert ? accent : dim,
                    lgfx::textdatum_t::top_left);
            }
        } else {
            put(cv, &fonts::Font2, ellipsize(cv, v.line, kW - 12).c_str(), kW / 2, line_y, v.line_alert ? accent : dim,
                lgfx::textdatum_t::middle_center);
        }
    }
    if (v.weather_w > 0) {
        hits.weather = {kW - v.weather_w - 4, 4, v.weather_w, 18};
        hits.weather_fg = dim;
        hits.weather_bg = {0, 0, 0};
    }
    if (bar) {
        constexpr int kBarY = 190, kBarH = 46, kBarX = 6, kCloseW = 56, kCloseX = kW - 6 - kCloseW;
        constexpr int kGearW = 56, kGearX = kCloseX - 6 - kGearW, kAlarmW = kGearX - 6 - kBarX;
        // Alarms is what people come here for: the filled one. Close is plain.
        const std::uint16_t btn = v.night ? c(cv, 40, 12, 8) : c(cv, 40, 44, 54);
        const std::uint16_t main = v.night ? c(cv, 70, 20, 12) : c(cv, 50, 110, 190);
        cv.fillRoundRect(kBarX, kBarY, kAlarmW, kBarH, 10, main);
        put(cv, &fonts::FreeSansBold9pt7b, "Alarms", kBarX + 14, kBarY + kBarH / 2, fg);
        put(cv, &fonts::Font2, v.alarm.empty() ? "none on" : v.alarm.c_str(), kBarX + kAlarmW - 12, kBarY + kBarH / 2,
            v.night ? accent : Rgb{225, 235, 250}, lgfx::textdatum_t::middle_right);
        cv.fillRoundRect(kGearX, kBarY, kGearW, kBarH, 10, btn);
        shape(cv, Glyph::Gear, kGearX + kGearW / 2, kBarY + kBarH / 2, 26, fg, v.night ? Rgb{40, 12, 8} : Rgb{40, 44, 54});
        cv.fillRoundRect(kCloseX, kBarY, kCloseW, kBarH, 10, btn);
        shape(cv, Glyph::Close, kCloseX + kCloseW / 2, kBarY + kBarH / 2, 26, fg, {0, 0, 0});
        hits.alarms = {0, kBarY - 6, kGearX - 4, kH - kBarY + 6};
        hits.gear = {kGearX - 4, kBarY - 6, kGearW + 8, kH - kBarY + 6};
        hits.close = {kCloseX - 4, kBarY - 6, kW - kCloseX + 4, kH - kBarY + 6};
    } else if (!v.alarm.empty() && v.analog) {
        put(cv, &fonts::Font2, "Alarm", side_x, 176, accent, lgfx::textdatum_t::top_left);
        put(cv, &fonts::Font2, v.alarm.c_str(), side_x, 194, accent, lgfx::textdatum_t::top_left);
    } else if (!v.alarm.empty()) {
        put(cv, &fonts::Font2, ("Alarm " + v.alarm).c_str(), kW / 2, 212, accent, lgfx::textdatum_t::middle_center);
    }
}

// ---- the camera ----------------------------------------------------------------------

void Skin::camera(Canvas& cv, const CameraView& v, CameraHits& hits) const
{
    const std::uint16_t dark = c(cv, 24, 24, 32), pink = c(cv, 240, 90, 150);
    hits = {};
    if (!v.live) {
        cv.fillScreen(dark);
        put(cv, &fonts::FreeSansBold9pt7b, v.message != nullptr ? v.message : "Camera off", kW / 2, kH / 2 - 10,
            {220, 220, 230}, lgfx::textdatum_t::middle_center);
    }
    cv.fillCircle(kW - 26, 24, 20, dark);
    shape(cv, Glyph::Close, kW - 26, 24, 26, {240, 240, 245}, {0, 0, 0});
    hits.close = {kW - 60, 0, 60, 52};
    cv.fillRoundRect(8, kH - 52, 88, 44, 8, c(cv, 50, 55, 70));
    put(cv, &fonts::FreeSansBold9pt7b, "Photos", 52, kH - 30, {245, 245, 245}, lgfx::textdatum_t::middle_center);
    hits.photos = {0, kH - 60, 104, 60};
    if (v.countdown > 0) {
        char d[2] = {char('0' + v.countdown), 0};
        cv.setFont(&fonts::FreeSansBold24pt7b);
        cv.setTextSize(2);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(c(cv, 255, 255, 255));
        cv.drawString(d, kW / 2 + 2, kH / 2 + 2);
        cv.setTextColor(pink);
        cv.drawString(d, kW / 2, kH / 2);
        cv.setTextSize(1);
    } else if (v.countdown < 0) {
        put(cv, &fonts::FreeSansBold12pt7b, "Smile!", kW / 2, 30, {240, 90, 150}, lgfx::textdatum_t::middle_center);
    } else if (v.shutter) {
        cv.fillCircle(kW / 2, kH - 38, 32, c(cv, 255, 255, 255));
        cv.fillCircle(kW / 2, kH - 38, 26, pink);
        hits.shutter = {kW / 2 - 50, kH - 90, 100, 90};
        if (v.notice != nullptr) notice(cv, v.notice);
        else put(cv, &fonts::Font2, "or pat my head", kW - 8, kH - 16, {250, 250, 250}, lgfx::textdatum_t::middle_right);
    }
}

// ---- the photos ----------------------------------------------------------------------

void Skin::gallery(Canvas& cv, const GalleryView& v, GalleryHits& hits) const
{
    hits = {};
    cv.fillScreen(c(cv, 24, 24, 32));
    header(cv, HeaderSpec{v.title, v.back, true, nullptr, Level::Unknown, "photobooth"});
    if (v.message != nullptr) {
        put(cv, &fonts::FreeSansBold9pt7b, v.message, kW / 2, kH / 2 + 10, {200, 200, 210}, lgfx::textdatum_t::middle_center);
        return;
    }
    for (int i = 0; i < v.count && i < 6; ++i) {
        hits.image[i] = {14 + (i % 3) * (v.thumb_w + 25), 44 + 10 + (i / 3) * (v.thumb_h + 22), v.thumb_w, v.thumb_h};
    }
    if (v.pages > 1) {
        char p[64];
        std::snprintf(p, sizeof(p), "%d / %d  (swipe)", v.page + 1, v.pages);
        put(cv, &fonts::Font2, p, kW / 2, kH - 2, {150, 155, 170}, lgfx::textdatum_t::bottom_center);
    }
}

} // namespace stackchan::ui

namespace stackchan::ui::detail {

std::string photo_caption(const std::string& name)
{
    // IMG_YYYYMMDD_HHMMSS.jpg
    if (name.size() >= 19 && name.compare(0, 4, "IMG_") == 0 && name[12] == '_') {
        const int mon = std::atoi(name.substr(8, 2).c_str()), day = std::atoi(name.substr(10, 2).c_str());
        const int h = std::atoi(name.substr(13, 2).c_str()), m = std::atoi(name.substr(15, 2).c_str());
        if (mon >= 1 && mon <= 12) {
            char b[32];
            std::snprintf(b, sizeof(b), "%.3s %d %d:%02d %s", month_name(mon - 1), day, h % 12 == 0 ? 12 : h % 12, m,
                          h < 12 ? "AM" : "PM");
            return b;
        }
    }
    const std::size_t dot = name.rfind('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

} // namespace stackchan::ui::detail
