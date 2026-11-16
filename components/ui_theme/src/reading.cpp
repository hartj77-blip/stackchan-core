// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// The read-along reading page: a book read aloud in the reader's own size,
// colours and type, one word at a time or as lines writing themselves out.
// Theme-independent on purpose (the reader picks the look); "Theme" borrows
// the current skin's inks.

#include <algorithm>
#include <array>

#include "skins.hpp"

namespace stackchan::ui {

using detail::put;
using detail::read_font;

namespace {

constexpr int kW = 320, kH = 240;
constexpr int kPad = 10;         // text from the area's sides
constexpr int kLineY = kH - 7;   // the progress line
constexpr int kLineH = 3;

// Lines: the words laid out greedily; calls put(i, x, y) for each.
template <typename F>
int lay_out(Canvas& cv, const ReadingView& v, const lgfx::IFont* f, F&& place)
{
    cv.setFont(f);
    cv.setTextSize(1);
    const int lh = detail::line_height(f), gap = lh / 8, space = std::max(4, static_cast<int>(cv.textWidth(" ")));
    const int x0 = v.area.x + kPad, x1 = v.area.x + v.area.w - kPad;
    int x = x0, y = v.area.y + 12;
    for (std::size_t i = 0; i < v.words.size(); ++i) {
        const int w = cv.textWidth(v.words[i].c_str());
        if (x > x0 && x + w > x1) {
            x = x0;
            y += lh + gap;
        }
        place(i, x, y);
        x += w + space;
    }
    return v.words.empty() ? 0 : y + lh - v.area.y;
}

const lgfx::IFont* lines_font(const ReadingView& v) { return read_font(v.serif, std::clamp(v.size, 0, 3)); }

} // namespace

ReadInk read_ink(ReadColors c)
{
    switch (c) {
    case ReadColors::Night: return {{0, 0, 0}, {205, 200, 190}, {255, 214, 140}, {58, 58, 58}};
    case ReadColors::Candle: return {{36, 25, 16}, {242, 222, 186}, {255, 168, 72}, {92, 68, 46}};
    case ReadColors::Paper: return {{243, 237, 222}, {38, 33, 28}, {176, 64, 24}, {205, 195, 175}};
    case ReadColors::Red: return {{0, 0, 0}, {190, 44, 32}, {255, 96, 64}, {64, 16, 12}};
    case ReadColors::Theme: break;
    }
    const Skin& s = skin();
    return {s.ink(Ink::Bg), s.ink(Ink::Text), s.ink(Ink::Accent), s.ink(Ink::Border)};
}

bool reading_fits(Canvas& cv, const ReadingView& v)
{
    const int used = lay_out(cv, v, lines_font(v), [](std::size_t, int, int) {});
    const int foot = v.progress ? kH - kLineY + 8 : 0;
    return used <= v.area.h - foot;
}

void draw_reading(Canvas& cv, const ReadingView& v)
{
    const ReadInk ink = read_ink(v.colors);
    cv.fillScreen(c565(cv, ink.bg));
    const int foot = v.progress ? kH - kLineY + 8 : 0;

    if (v.lines) {
        const lgfx::IFont* f = lines_font(v);
        const std::size_t last = v.words.empty() ? 0 : v.words.size() - 1;
        lay_out(cv, v, f, [&](std::size_t i, int x, int y) {
            put(cv, f, v.words[i].c_str(), x, y, i == last ? ink.hi : ink.text, lgfx::textdatum_t::top_left);
        });
    } else {
        // The chosen size first, then smaller ones for a word that won't fit.
        const int top = std::clamp(v.size + 1, 1, v.serif ? 3 : 4);
        std::array<const lgfx::IFont*, 5> sizes{};
        std::size_t n = 0;
        for (int s = top; s >= 0; --s) sizes[n++] = read_font(v.serif, s);
        const Rect r{v.area.x + kPad / 2, v.area.y, v.area.w - kPad, v.area.h - foot};
        detail::draw_word(cv, r, v.word, ink.text, sizes.data(), n);
    }

    if (!v.info.empty()) {
        const Rgb ic = v.info_level == Level::Crit ? Rgb{235, 80, 64} : ink.hi;
        put(cv, read_font(false, 0), v.info.c_str(), kW / 2, v.area.y + v.area.h - foot - 14, ic,
            lgfx::textdatum_t::middle_center);
    }
    if (v.progress) {
        const int x = 20, w = kW - 40;
        cv.fillRoundRect(x, kLineY, w, kLineH, 1, c565(cv, ink.line));
        if (v.dur_ms > 0) {
            const int done = static_cast<int>(std::uint64_t(std::min(v.pos_ms, v.dur_ms)) * w / v.dur_ms);
            if (done > 0) cv.fillRoundRect(x, kLineY, std::max(done, kLineH), kLineH, 1, c565(cv, ink.hi));
        }
    }
}

} // namespace stackchan::ui
