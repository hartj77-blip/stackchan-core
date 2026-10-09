// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Terminal's app screens, each a TUI program on the phosphor CRT, on the
// same 8 x 16 grid as the rest of the theme:
//   player   ncmpcpp: a box with the track, a ━━━●─── progress line, keys
//            as bracketed boxes
//   clock    tty-clock: big block digits; the night clock in dim red
//   camera   fswebcam: the picture re-inked in phosphor, [ snap ]
//   photos   ls ~/photos: tinted thumbnails, lower-case names
//   tiles    boxes; lists are plain lines with a ▸ for folders
// Pictures (covers, photos, the camera) go through picture(): a green
// monochrome CRT can't show colour.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "skins.hpp"

namespace stackchan::ui::detail::term {

namespace {

constexpr int kW = 320, kH = 240;
constexpr int kX0 = 4, kCols = 39, kCw = 8, kCh = 16;
constexpr Rgb kBg = {6, 11, 7}, kFg = {79, 229, 122}, kDim = {44, 122, 68}, kFaint = {16, 48, 26},
              kTitle = {201, 247, 211}, kAmber = {232, 163, 60}, kRed = {232, 86, 74};
// The night clock: the same phosphor, red and dim.
constexpr Rgb kNightFg = {170, 42, 26}, kNightDim = {96, 24, 14}, kNightFaint = {34, 8, 5};

int cx(float col) { return kX0 + int(col * kCw); }
int cy(int row) { return row * kCh; }

std::string lower(std::string s)
{
    for (auto& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

void t(Canvas& cv, const std::string& s, float col, int row, Rgb c, bool big = false)
{
    put(cv, big ? kTerm32 : kTerm16, s.c_str(), cx(col), cy(row), c, lgfx::textdatum_t::top_left);
}

void box_px(Canvas& cv, int x, int y, int w, int h, Rgb c, const std::string& title = {})
{
    cv.drawRoundRect(x, y, w, h, 4, c565(cv, c));
    if (title.empty()) return;
    cv.fillRect(x + 8, y - 1, int(title.size() + 1) * kCw, 3, c565(cv, kBg));
    put(cv, kTerm16, title.c_str(), x + 12, y - 8, kTitle, lgfx::textdatum_t::top_left);
}

// A btop box on the grid (strokes through the cell centres).
void box(Canvas& cv, int col, int row, int w, int h, Rgb c, const std::string& title = {})
{
    const int x0 = cx(col) + 4, y0 = cy(row) + 8, x1 = cx(col + w - 1) + 3, y1 = cy(row + h - 1) + 8;
    box_px(cv, x0, y0, x1 - x0 + 1, y1 - y0 + 1, c, title);
}

int u8len(const std::string& s)
{
    int n = 0;
    for (const unsigned char ch : s) n += (ch & 0xC0) != 0x80;
    return n;
}

std::string cut(const std::string& s, int cols)
{
    if (u8len(s) <= cols) return s;
    std::string out;
    int n = 0;
    for (std::size_t i = 0; i < s.size() && n < cols - 1; ++i) {
        out += s[i];
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
            // keep a multi-byte char whole
            while (i + 1 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xC0) == 0x80) out += s[++i];
            ++n;
        }
    }
    return out + "~";
}

const char* glyph_text(Glyph g)
{
    switch (g) {
    case Glyph::Play: return "\xE2\x96\xB6";
    case Glyph::Pause: return "\xE2\x80\x96";
    case Glyph::Prev: return "|\xE2\x97\x80";
    case Glyph::Next: return "\xE2\x96\xB6|";
    case Glyph::Rewind: return "-30";
    case Glyph::Back15: return "-15";
    case Glyph::Forward: return "+30";
    case Glyph::Stop: return "\xE2\x96\xA0";
    case Glyph::Speaker: return "vol";
    case Glyph::Mute: return "mute";
    case Glyph::Sun: return "*";
    case Glyph::Heart: return "\xE2\x99\xA5";
    case Glyph::HeartOff: return "\xE2\x99\xA5";
    case Glyph::Moon: return "zz";
    case Glyph::Info: return "i";
    case Glyph::Plus: return "+";
    case Glyph::Minus: return "-";
    case Glyph::Gear: return "cfg";
    case Glyph::Camera: return "cam";
    case Glyph::Photos: return "img";
    case Glyph::Shuffle: return "shuf";
    case Glyph::Folder: return "/";
    case Glyph::Note: return "\xE2\x99\xAA";
    case Glyph::Film: return "\xE2\x96\xB6";
    case Glyph::Close: return "x";
    case Glyph::More: return "...";
    case Glyph::None: break;
    }
    return "";
}

// tty-clock's digits: 3 x 5 blocks.
constexpr std::uint8_t kDigits[10][5] = {
    {7, 5, 5, 5, 7}, {1, 1, 1, 1, 1}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};

// Big block time, centred on (mid_x, top); returns its right edge.
int blocks(Canvas& cv, const std::string& hm, int mid_x, int top, int b, Rgb c)
{
    int w = 0;
    for (const char ch : hm) w += (ch == ':' ? b : 3 * b) + b;
    w -= b;
    int x = mid_x - w / 2;
    const std::uint16_t col = c565(cv, c);
    for (const char ch : hm) {
        if (ch == ':') {
            cv.fillRect(x + 1, top + b + 1, b - 2, b - 2, col);
            cv.fillRect(x + 1, top + 3 * b + 1, b - 2, b - 2, col);
            x += 2 * b;
            continue;
        }
        if (ch < '0' || ch > '9') continue;
        for (int r = 0; r < 5; ++r) {
            for (int k = 0; k < 3; ++k) {
                if (kDigits[ch - '0'][r] & (4 >> k)) cv.fillRect(x + k * b + 1, top + r * b + 1, b - 2, b - 2, col);
            }
        }
        x += 4 * b;
    }
    return x - b;
}

} // namespace

void glyph(Canvas& cv, Glyph g, int x, int y, int size, Rgb c)
{
    const char* s = glyph_text(g);
    // The 32 px face has only the single symbols.
    const bool big = size >= 24 && (g == Glyph::Play || g == Glyph::Pause || g == Glyph::Stop || g == Glyph::Heart ||
                                    g == Glyph::Plus || g == Glyph::Minus);
    put(cv, big ? kTerm32 : kTerm16, s, x, y, c, lgfx::textdatum_t::middle_center);
}

// Re-ink a picture in phosphor: luminance onto the green ramp.
void picture(Canvas& cv, Rect r)
{
    std::uint16_t* fb = cv.framebuffer_mut();
    if (fb == nullptr) return;
    const int x0 = std::max(0, r.x), y0 = std::max(0, r.y), x1 = std::min(kW, r.x + r.w), y1 = std::min(kH, r.y + r.h);
    static std::uint16_t lut[64];
    static bool made = false;
    if (!made) {
        for (int i = 0; i < 64; ++i) {
            const float l = i / 63.0f;
            const Rgb c = l < 0.75f ? mix(kBg, kFg, l / 0.75f) : mix(kFg, kTitle, (l - 0.75f) / 0.25f);
            const std::uint16_t p = std::uint16_t(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3));
            lut[i] = std::uint16_t((p >> 8) | (p << 8));
        }
        made = true;
    }
    for (int y = y0; y < y1; ++y) {
        std::uint16_t* row = fb + y * kW;
        for (int x = x0; x < x1; ++x) {
            const std::uint16_t p = std::uint16_t((row[x] >> 8) | (row[x] << 8));
            const int rr = (p >> 11) & 31, gg = (p >> 5) & 63, bb = p & 31;
            const int l = (rr * 2 * 77 + gg * 150 + bb * 2 * 29) >> 8; // 0..63
            row[x] = lut[std::clamp(l, 0, 63)];
        }
    }
}

// ---- small pieces ------------------------------------------------------------

void tile(const Skin&, Canvas& cv, Rect r, const TileSpec& ts)
{
    const Rgb edge = !ts.enabled ? kFaint : ts.danger ? kRed : ts.selected ? kTitle : kDim;
    cv.fillRect(r.x, r.y, r.w, r.h, c565(cv, ts.selected ? kFaint : kBg));
    cv.drawRoundRect(r.x, r.y, r.w, r.h, 4, c565(cv, edge));
    std::string label = lower(ts.label);
    if (ts.icon != nullptr) label += "/";
    const Rgb fg = !ts.enabled ? kDim : ts.danger ? kRed : ts.selected ? kTitle : kFg;
    const int cols = (r.w - 10) / kCw;
    if (ts.glyph != Glyph::None) {
        const std::string g = glyph_text(ts.glyph);
        const bool sub = ts.sub != nullptr && ts.sub[0] != '\0';
        const int tx = r.x + 8 + (u8len(g) + 1) * kCw, ty = r.y + r.h / 2 - (sub ? 8 : 0);
        put(cv, kTerm16, g.c_str(), r.x + 8, ty, ts.glyph == Glyph::Heart && ts.enabled ? kRed : fg);
        put(cv, kTerm16, cut(label, cols - u8len(g) - 1).c_str(), tx, ty, fg);
        if (sub) put(cv, kTerm16, cut(lower(ts.sub), cols - u8len(g) - 1).c_str(), tx, ty + 17, kDim);
        return;
    }
    if (ts.swatch && r.w < 80) {
        cv.fillRect(r.x + r.w / 2 - 8, r.y + 10, 16, 14, c565(cv, ts.swatch_rgb));
        put(cv, kTerm16, cut(label, cols).c_str(), r.x + r.w / 2, r.y + r.h - 13, fg, lgfx::textdatum_t::middle_center);
        return;
    }
    if (ts.swatch) {
        // The scene's colour, as a phosphor tone would lose it: keep it, small.
        cv.fillRect(r.x + 6, r.y + r.h / 2 - 6, 4, 12, c565(cv, ts.swatch_rgb));
        put(cv, kTerm16, cut(label, cols - 1).c_str(), r.x + 14, r.y + r.h / 2, fg);
        return;
    }
    const bool sub = ts.sub != nullptr && ts.sub[0] != '\0';
    put(cv, kTerm16, cut(label, cols).c_str(), r.x + r.w / 2, r.y + r.h / 2 - (sub ? 8 : 0), fg, lgfx::textdatum_t::middle_center);
    if (sub) put(cv, kTerm16, cut(lower(ts.sub), cols).c_str(), r.x + r.w / 2, r.y + r.h / 2 + 9, kDim, lgfx::textdatum_t::middle_center);
}

void list_row(const Skin&, Canvas& cv, Rect r, const ListRowSpec& row)
{
    cv.fillRect(r.x, r.y, r.w, r.h, c565(cv, kBg));
    cv.drawFastHLine(r.x + 4, r.y + r.h - 1, r.w - 8, c565(cv, kFaint));
    int x = r.x + 8;
    if (row.thumb > 0) {
        cv.drawRect(r.x + 5, r.y + 2, row.thumb + 2, row.thumb + 2, c565(cv, kDim));
        x = r.x + 6 + row.thumb + 8;
    }
    const char* mark = row.chevron ? "\xE2\x96\xB6" : row.dim ? " " : "\xE2\x99\xAA";
    put(cv, kTerm16, mark, x, r.y + r.h / 2 - (row.sub.empty() ? 0 : 8), row.chevron ? kTitle : kDim);
    x += 2 * kCw;
    const int cols = (r.x + r.w - 8 - x) / kCw;
    std::string title = lower(row.title) + (row.chevron ? "/" : "");
    const Rgb fg = row.dim ? kDim : row.chevron ? kTitle : kFg;
    if (row.sub.empty()) {
        put(cv, kTerm16, cut(title, cols).c_str(), x, r.y + r.h / 2, fg);
    } else {
        put(cv, kTerm16, cut(title, cols).c_str(), x, r.y + r.h / 2 - 8, fg);
        put(cv, kTerm16, cut(lower(row.sub), cols).c_str(), x, r.y + r.h / 2 + 9, kDim);
    }
    if (row.progress >= 0) {
        // A thin bar along the bottom edge, under both lines (never through text).
        const int w = std::min(12, cols) * kCw, n = int(std::lround(std::clamp(row.progress, 0.0f, 1.0f) * w));
        cv.fillRect(x, r.y + r.h - 4, w, 2, c565(cv, kFaint));
        cv.fillRect(x, r.y + r.h - 4, n, 2, c565(cv, kFg));
    }
    if (!row.right.empty()) put(cv, kTerm16, lower(row.right).c_str(), r.x + r.w - 8, r.y + r.h / 2, kDim, lgfx::textdatum_t::middle_right);
}

void toolbar(const Skin&, Canvas& cv, Rect r)
{
    cv.fillRect(r.x, r.y, r.w, r.h, c565(cv, kBg));
    cv.drawFastHLine(r.x, r.y, r.w, c565(cv, kFaint));
}

// A box drawn over the screen, its title in the top border, [x] at the right.
Rect sheet(const Skin&, Canvas& cv, Rect r, const char* title)
{
    cv.fillRect(r.x, r.y, r.w, r.h, c565(cv, kBg));
    box_px(cv, r.x + 2, r.y + 8, r.w - 4, r.h - 10, kFg, lower(title));
    cv.fillRect(r.x + r.w - 44, r.y + 7, 34, 3, c565(cv, kBg));
    put(cv, kTerm16, "[x]", r.x + r.w - 27, r.y + 9, kDim, lgfx::textdatum_t::middle_center);
    return {r.x + 10, r.y + 22, r.w - 20, r.h - 30};
}

void notice(const Skin&, Canvas& cv, const char* text)
{
    const std::string s = lower(text);
    const int w = std::max(160, u8len(s) * kCw + 32), h = 44, x = (kW - w) / 2, y = kH / 2 - h / 2;
    cv.fillRect(x, y, w, h, c565(cv, kBg));
    cv.drawRoundRect(x, y, w, h, 4, c565(cv, kFg));
    cv.drawRoundRect(x + 3, y + 3, w - 6, h - 6, 3, c565(cv, kDim));
    put(cv, kTerm16, s.c_str(), kW / 2, kH / 2, kTitle, lgfx::textdatum_t::middle_center);
}

// ---- ncmpcpp --------------------------------------------------------------------------

void player(const Skin& s, Canvas& cv, const PlayerView& v, PlayerHits& hits)
{
    hits = {};
    if (v.word_mode) {
        // A read-along book: the word big in the box, the state above it.
        cv.fillScreen(c565(cv, kBg));
        box(cv, 0, 1, kCols, 8, kDim, v.header.empty() ? "" : cut(lower(v.header), 30));
        const bool paused = v.info_level == Level::Warn, err = v.info_level == Level::Crit;
        const std::string state = err ? "[error]" : paused ? "[paused]" : v.info_level == Level::Unknown ? "[loading]" : "[playing]";
        t(cv, state, 1.5f, 2, err ? kRed : paused ? kAmber : kDim);
        s.player_word(cv, Rect{cx(1), cy(3), kW - 2 * cx(1), cy(8) - cy(3)}, v.word, kTitle);
        hits.word = {0, cy(2), kW, cy(8) - cy(2)};
    } else if (!v.video) {
        cv.fillScreen(c565(cv, kBg));
        box(cv, 0, 1, kCols, 8, kDim, v.header.empty() ? "" : cut(lower(v.header), 30));
        constexpr int kCx = 12, kCy = 36, kC = kPlayerCover;
        if (v.cover != nullptr) {
            cv.setClipRect(kCx, kCy, kC, kC);
            cv.drawJpg(v.cover, v.cover_len, kCx, kCy);
            cv.clearClipRect();
            picture(cv, Rect{kCx, kCy, kC, kC});
        } else {
            cv.drawRect(kCx, kCy, kC, kC, c565(cv, kFaint));
            put(cv, kTerm32, "\xE2\x99\xA5", kCx + kC / 2, kCy + kC / 2, kFaint, lgfx::textdatum_t::middle_center);
        }
        hits.cover = {kCx - 4, kCy - 4, kC + 8, kC + 8};
        const float col = 13.5f;
        const int cols = kCols - 15;
        const bool paused = v.info_level == Level::Warn, err = v.info_level == Level::Crit;
        const std::string state = err ? "[error]" : paused ? "[paused]" : v.info_level == Level::Unknown ? "[loading]" : "[playing]";
        t(cv, state, col, 2, err ? kRed : paused ? kAmber : kFg);
        if (v.favorite) t(cv, "\xE2\x99\xA5", float(kCols - 3), 2, kRed);
        cv.setFont(kTerm16);
        const auto lines = wrap_lines(cv, lower(v.title), cols * kCw, 2);
        for (std::size_t i = 0; i < lines.size(); ++i) t(cv, lines[i], col, 3 + int(i), kTitle);
        t(cv, cut(lower(v.artist), cols), col, 5, kFg);
        // The album line makes room for the details key at its right.
        const int x = cx(31), y = cy(6) + 2, w = 8 * kCw - 4, h = 34;
        if (!err && !paused) t(cv, cut(lower(v.info), cols - 9), col, 6, kDim);
        else if (err) t(cv, cut(lower(v.info), cols - 9), col, 6, kRed);
        cv.drawRoundRect(x, y, w, h, 4, c565(cv, kDim));
        put(cv, kTerm16, "info", x + w / 2, y + h / 2, kTitle, lgfx::textdatum_t::middle_center);
        hits.details = {x - 6, y - 10, kW - x + 6, h + 14};
    } else {
        cv.fillRect(0, 0, kW, kCh, c565(cv, kBg));
        cv.fillRect(0, cy(9) - 6, kW, kH - cy(9) + 6, c565(cv, kBg));
    }
    s.header(cv, HeaderSpec{v.video ? v.title.c_str() : "ncmpcpp", v.has_back, true, "...", Level::Unknown, "media"});
    hits.back = v.has_back ? s.back_hit() : Rect{};
    hits.more = s.action_hit();
    hits.close = s.close_hit();
    hits.panel_y = cy(9) - 6;

    // 1:20 ━━━━━━━●───────────── 3:57
    const std::string a = fmt_time(v.pos_ms), b = v.dur_ms ? fmt_time(v.dur_ms) : "--:--";
    t(cv, a, 0, 9, kFg);
    t(cv, b, float(kCols - u8len(b)), 9, kDim);
    const int c0 = u8len(a) + 1, c1 = kCols - u8len(b) - 1, cells = c1 - c0;
    const int at = v.dur_ms ? int(std::uint64_t(std::min(v.pos_ms, v.dur_ms)) * cells / v.dur_ms) : -1;
    for (int i = 0; i < cells; ++i) {
        const char* ch = i == at ? "\xE2\x97\x8F" : i < at ? "\xE2\x94\x81" : "\xE2\x94\x80";
        t(cv, ch, float(c0 + i), 9, i == at ? kTitle : i < at ? kFg : kFaint);
    }
    hits.seek = {0, cy(9) - 8, kW, kCh + 16};
    hits.bar_x = cx(float(c0));
    hits.bar_w = cells * kCw;
    if (v.scrubbing && at >= 0) {
        const std::string tt = "[" + a + "]";
        const float col = std::clamp(float(c0 + at) - u8len(tt) / 2.0f, 0.0f, float(kCols - u8len(tt)));
        cv.fillRect(cx(col), cy(8), u8len(tt) * kCw, kCh, c565(cv, kBg));
        t(cv, tt, col, 8, kTitle);
    }

    // The keys: [ |◀ ] [ ▶ ] [ ▶| ] [ vol 70% ]
    const int widths[4] = {10, 10, 10, 9};
    int col = 0;
    for (int i = 0; i < 4; ++i) {
        const int x = cx(float(col)), w = widths[i] * kCw - 4, y = cy(10) + 6, h = kH - y - 6;
        hits.ctrl[i] = {x - 2, cy(10), w + 4, kH - cy(10)};
        if (i < 3) {
            const bool primary = v.controls[i] == Glyph::Play || v.controls[i] == Glyph::Pause;
            if (primary) cv.fillRect(x, y, w, h, c565(cv, kFaint));
            cv.drawRoundRect(x, y, w, h, 4, c565(cv, primary ? kTitle : v.enabled[i] ? kDim : kFaint));
            glyph(cv, v.controls[i], x + w / 2, y + h / 2, primary ? 32 : 16, v.enabled[i] ? (primary ? kTitle : kFg) : kFaint);
        } else {
            cv.drawRoundRect(x, y, w, h, 4, c565(cv, kDim));
            char pct[24];
            std::snprintf(pct, sizeof(pct), "%d%%", v.volume);
            put(cv, kTerm16, v.volume == 0 ? "mute" : "vol", x + w / 2, y + h / 2 - 9, v.volume == 0 ? kAmber : kDim,
                lgfx::textdatum_t::middle_center);
            put(cv, kTerm16, pct, x + w / 2, y + h / 2 + 9, kTitle, lgfx::textdatum_t::middle_center);
        }
        col += widths[i];
    }
}

// ---- tty-clock -----------------------------------------------------------------------

void clock(const Skin& s, Canvas& cv, const ClockView& v, ClockHits& hits)
{
    hits = {};
    const Rgb fg = v.night ? kNightFg : kFg, dim = v.night ? kNightDim : kDim, faint = v.night ? kNightFaint : kFaint;
    cv.fillScreen(c565(cv, kBg));
    if (!v.night) s.header(cv, HeaderSpec{"tty-clock -c", false, !v.ambient, nullptr, Level::Unknown, "clock"});
    if (!v.valid) {
        t(cv, "waiting for ntp...", 1, 7, dim);
        return;
    }
    if (v.weather_w > 0) {
        hits.weather = {kW - 6 - v.weather_w, v.night ? 4 : 20, v.weather_w, 16};
        hits.weather_fg = dim;
        hits.weather_bg = kBg;
    }
    const std::string hm_s = hm(v.t, v.h24);
    const int top = v.ambient ? 52 : 40;
    const int right = blocks(cv, hm_s, kW / 2 - (v.h24 ? 0 : 10), top, 16, fg);
    if (!v.h24) put(cv, kTerm16, v.t.tm_hour < 12 ? "am" : "pm", right + 6, top, dim, lgfx::textdatum_t::top_left);
    char date[64];
    std::snprintf(date, sizeof(date), "%s, %s %d %d", day_name(v.t.tm_wday), month_name(v.t.tm_mon), v.t.tm_mday,
                  v.t.tm_year + 1900);
    const std::string d = lower(date);
    const int drow = v.ambient ? 9 : 8;
    t(cv, d, float((kCols - u8len(d)) / 2), drow, fg);
    if (!v.line.empty()) {
        const std::string l = "> " + cut(lower(v.line), kCols - 4);
        t(cv, l, float((kCols - u8len(l)) / 2), drow + 2, v.line_alert ? (v.night ? fg : kAmber) : dim);
    }
    if (v.ambient) {
        if (!v.alarm.empty()) {
            const std::string a = "alarm " + lower(v.alarm);
            t(cv, a, float((kCols - u8len(a)) / 2), 13, dim);
        }
        return;
    }
    // [ alarms  mon 5:30 am ] [ cfg ] [ x ]
    const int y = cy(12) + 6, h = kH - y - 6;
    const int ax = cx(0), aw = 25 * kCw - 4, gx = cx(25), gw = 7 * kCw - 4, xx = cx(32), xw = 7 * kCw - 4;
    // alarms is the main one (filled); [x] is plain.
    cv.fillRect(ax, y, aw, h, c565(cv, faint));
    cv.drawRoundRect(ax, y, aw, h, 4, c565(cv, fg));
    put(cv, kTerm16, "alarms", ax + 10, y + h / 2, v.night ? fg : kTitle);
    put(cv, kTerm16, cut(lower(v.alarm.empty() ? "none on" : v.alarm), 16).c_str(), ax + aw - 10, y + h / 2,
        v.night ? fg : kTitle, lgfx::textdatum_t::middle_right);
    cv.drawRoundRect(gx, y, gw, h, 4, c565(cv, dim));
    put(cv, kTerm16, "cfg", gx + gw / 2, y + h / 2, fg, lgfx::textdatum_t::middle_center);
    cv.drawRoundRect(xx, y, xw, h, 4, c565(cv, dim));
    put(cv, kTerm16, "x", xx + xw / 2, y + h / 2, fg, lgfx::textdatum_t::middle_center);
    hits.alarms = {0, y - 8, gx - 2, kH - y + 8};
    hits.gear = {gx - 2, y - 8, xx - gx, kH - y + 8};
    hits.close = {xx - 2, y - 8, kW - xx + 2, kH - y + 8};
    if (!v.night) hits.title_close = s.close_hit();
}

// ---- fswebcam ---------------------------------------------------------------------------

void camera(const Skin& s, Canvas& cv, const CameraView& v, CameraHits& hits)
{
    hits = {};
    if (!v.live) {
        cv.fillScreen(c565(cv, kBg));
        t(cv, "$ fswebcam --preview", 1, 5, kDim);
        t(cv, lower(v.message != nullptr ? v.message : "camera off"), 1, 6, kAmber);
    }
    s.header(cv, HeaderSpec{"fswebcam", false, true, nullptr, Level::Unknown, "photobooth"});
    hits.close = s.close_hit();
    const int y = cy(12) + 6;
    toolbar(s, cv, Rect{0, cy(12), kW, kH - cy(12)});
    const int h = kH - y - 6;
    cv.drawRoundRect(cx(0), y, 10 * kCw - 4, h, 4, c565(cv, kDim));
    put(cv, kTerm16, "photos", cx(0) + (10 * kCw - 4) / 2, y + h / 2, kFg, lgfx::textdatum_t::middle_center);
    hits.photos = {0, y - 8, cx(10), kH - y + 8};
    if (v.countdown > 0) {
        char d[2] = {char('0' + v.countdown), 0};
        cv.fillRect(kW / 2 - 28, 76, 56, 64, c565(cv, kBg));
        cv.drawRoundRect(kW / 2 - 28, 76, 56, 64, 4, c565(cv, kFg));
        put(cv, kTerm32, d, kW / 2, 108, kTitle, lgfx::textdatum_t::middle_center);
    } else if (v.countdown < 0) {
        cv.fillRect(cx(15), cy(2), 9 * kCw, kCh, c565(cv, kBg));
        t(cv, "smile!", 16, 2, kTitle);
    }
    if (v.shutter && v.countdown == 0) {
        const int sx = cx(11), sw = 12 * kCw - 4;
        cv.fillRect(sx, y, sw, h, c565(cv, kFaint));
        cv.drawRoundRect(sx, y, sw, h, 4, c565(cv, kTitle));
        put(cv, kTerm16, "[ snap ]", sx + sw / 2, y + h / 2, kTitle, lgfx::textdatum_t::middle_center);
        hits.shutter = {sx - 4, y - 8, sw + 8, kH - y + 8};
        t(cv, "or pat", 24, 12, kDim);
        t(cv, "my head", 24, 13, kDim);
        if (v.notice != nullptr) notice(s, cv, v.notice);
    }
}

// ---- ls ~/photos -----------------------------------------------------------------------

void gallery(const Skin& s, Canvas& cv, const GalleryView& v, GalleryHits& hits)
{
    hits = {};
    cv.fillScreen(c565(cv, kBg));
    s.header(cv, HeaderSpec{"ls ~/photos", v.back, true, nullptr, Level::Unknown, "photobooth"});
    if (v.message != nullptr) {
        t(cv, lower(v.message), 1, 3, kAmber);
        return;
    }
    char total[64];
    std::snprintf(total, sizeof(total), "%s", lower(v.title).c_str());
    t(cv, total, 0, 1, kDim);
    constexpr int kCellW = 104, kCellH = 92, kX0 = 4, kY0 = 34;
    for (int i = 0; i < v.count && i < 6; ++i) {
        const int x = kX0 + (i % 3) * kCellW, y = kY0 + (i / 3) * kCellH;
        const int fx = x + (kCellW - v.thumb_w) / 2, fy = y + 4;
        cv.drawRect(fx - 2, fy - 2, v.thumb_w + 4, v.thumb_h + 4, c565(cv, kDim));
        hits.image[i] = {fx, fy, v.thumb_w, v.thumb_h};
        if (v.names != nullptr && std::size_t(i) < v.names->size()) {
            // IMG_20260928_185403.jpg -> 09-28 18:54
            const std::string& n = (*v.names)[std::size_t(i)];
            const std::string cap = n.size() >= 17 && n.compare(0, 4, "IMG_") == 0 && n[12] == '_'
                                        ? n.substr(8, 2) + "-" + n.substr(10, 2) + " " + n.substr(13, 2) + ":" + n.substr(15, 2)
                                        : lower(photo_caption(n));
            put(cv, kTerm16, cut(cap, 12).c_str(), x + kCellW / 2,
                fy + v.thumb_h + 14, kFg, lgfx::textdatum_t::middle_center);
        }
    }
    if (v.pages > 1) {
        char p[64];
        std::snprintf(p, sizeof(p), "page %d/%d  swipe: more", v.page + 1, v.pages);
        t(cv, p, 0, 14, kDim);
    }
}

} // namespace stackchan::ui::detail::term

namespace stackchan::ui::detail::term {

// alsamixer's channel strip: a box, a column of blocks, the percentage.
bool level(const Skin&, Canvas& cv, bool light, int pct)
{
    constexpr int kWw = 9 * kCw, kWh = 12 * kCh;
    const int x = light ? cx(1) : cx(kCols - 10), y = cy(1) + 8;
    cv.fillRect(x, y, kWw, kWh, c565(cv, kBg));
    box_px(cv, x, y, kWw, kWh, kFg, light ? "scrn" : "pcm");
    const int rows = 9, n = (std::clamp(pct, 0, 100) * rows + 50) / 100;
    for (int i = 0; i < rows; ++i) {
        const int ry = y + kWh - 40 - i * kCh;
        const Rgb c = i < n ? (i >= 7 ? kRed : i >= 5 ? kAmber : kFg) : kFaint;
        put(cv, kTerm16, "\xE2\x96\x88\xE2\x96\x88\xE2\x96\x88", x + kWw / 2, ry, c, lgfx::textdatum_t::middle_center);
    }
    char b[16];
    std::snprintf(b, sizeof(b), "%d%%", pct);
    put(cv, kTerm16, b, x + kWw / 2, y + kWh - 16, kTitle, lgfx::textdatum_t::middle_center);
    return true;
}

} // namespace stackchan::ui::detail::term
