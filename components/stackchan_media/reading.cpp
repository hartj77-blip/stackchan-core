// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "reading.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>

#include <nvs.h>

#include "media_player.hpp"
#include "settings_screen.hpp"

namespace stackchan::app::reading {

namespace {

constexpr const char* kNs = "media";
constexpr const char* kKey = "read";

// colors | serif << 4 | size << 5 | lines << 8 (stored: never renumber).
std::atomic<std::uint32_t> g_packed{1u << 5};

std::uint32_t pack(const Prefs& p)
{
    return (static_cast<std::uint32_t>(p.colors) & 0xF) | (p.serif ? 1u << 4 : 0) |
           (static_cast<std::uint32_t>(std::clamp(p.size, 0, ui::kReadSizes - 1)) << 5) | (p.lines ? 1u << 8 : 0);
}

Prefs unpack(std::uint32_t v)
{
    Prefs p;
    const std::uint32_t col = v & 0xF;
    p.colors = col < ui::kReadColors ? static_cast<ui::ReadColors>(col) : ui::ReadColors::Theme;
    p.serif = (v >> 4) & 1;
    p.size = std::clamp(static_cast<int>((v >> 5) & 0x7), 0, ui::kReadSizes - 1);
    p.lines = (v >> 8) & 1;
    return p;
}

void save(std::uint32_t v)
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, kKey, v);
    nvs_commit(h);
    nvs_close(h);
}

std::string clock_text(std::uint32_t ms)
{
    const std::uint32_t s = ms / 1000;
    char b[16];
    if (s >= 3600) std::snprintf(b, sizeof b, "%u:%02u:%02u", unsigned(s / 3600), unsigned(s / 60 % 60), unsigned(s % 60));
    else std::snprintf(b, sizeof b, "%u:%02u", unsigned(s / 60), unsigned(s % 60));
    return b;
}

// ---- Text: how the page looks ------------------------------------------------
//   Size    [ S | M | L | XL ]
//   Colours [Aa][Aa][Aa][Aa][Aa]   (Theme, Night, Candle, Paper, Red)
//   Font    [ Sans | Serif ]
//   Show    [ Word | Lines ]
class TextScreen final : public screens::Screen {
public:
    bool draw(avatar::RichCanvas& cv, std::uint32_t) override
    {
        if (!take_dirty() && !first_) return false;
        first_ = false;
        const ui::Skin& sk = ui::skin();
        sk.background(cv);
        screens::Header h;
        h.title = "Text";
        h.back = true;
        h.icon = "media";
        screens::draw_header(cv, h);
        const Prefs p = prefs();
        const std::uint16_t on = screens::tc(cv, ui::Ink::Accent, cv.color565(50, 120, 200));
        const lgfx::IFont* lf = screens::tf(ui::Font::Body, &fonts::FreeSans9pt7b);
        static const char* const kSizes[] = {"S", "M", "L", "XL"};
        static const char* const kFonts[] = {"Sans", "Serif"};
        static const char* const kShow[] = {"Word", "Lines"};
        static const char* const kLabels[] = {"Size", "Colours", "Font", "Show"};
        const ui::Rgb text = sk.ink(ui::Ink::Text);
        for (int r = 0; r < 4; ++r) {
            cv.setFont(lf);
            cv.setTextSize(1);
            cv.setTextDatum(lgfx::textdatum_t::middle_left);
            cv.setTextColor(screens::tc(cv, ui::Ink::Text, cv.color565(230, 232, 238)));
            cv.drawString(kLabels[r], 8, row_y(r) + kCtlH / 2);
            (void)text;
        }
        screens::draw_segmented(cv, kCtlX, row_y(0), kCtlW, kCtlH, kSizes, 4, p.size, on);
        draw_swatches(cv, p);
        screens::draw_segmented(cv, kCtlX, row_y(2), kCtlW, kCtlH, kFonts, 2, p.serif ? 1 : 0, on);
        screens::draw_segmented(cv, kCtlX, row_y(3), kCtlW, kCtlH, kShow, 2, p.lines ? 1 : 0, on);
        sk.finish(cv);
        return true;
    }

    void on_show() override
    {
        first_ = true;
        mark_dirty();
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_back(x, y)) {
            screens::back();
            return;
        }
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        Prefs p = prefs();
        if (int i = screens::hit_segment(x, y, kCtlX, row_y(0), kCtlW, kCtlH, 4); i >= 0) p.size = i;
        else if (int k = swatch_at(x, y); k >= 0) p.colors = static_cast<ui::ReadColors>(k);
        else if (int f = screens::hit_segment(x, y, kCtlX, row_y(2), kCtlW, kCtlH, 2); f >= 0) p.serif = f == 1;
        else if (int s = screens::hit_segment(x, y, kCtlX, row_y(3), kCtlW, kCtlH, 2); s >= 0) p.lines = s == 1;
        else return;
        set(p);
        mark_dirty();
    }

    std::uint32_t idle_close_ms() const override { return 30000; }

private:
    static constexpr int kCtlX = 84, kCtlW = screens::kW - kCtlX - 6, kCtlH = 40, kSwGap = 6;
    static int row_y(int r)
    {
        const int top = screens::content_y() + 2, pitch = (screens::kH - top - 2) / 4;
        return top + r * pitch + (pitch - kCtlH) / 2;
    }
    static int sw_w() { return (kCtlW - (ui::kReadColors - 1) * kSwGap) / ui::kReadColors; }
    static int swatch_at(int x, int y)
    {
        if (y < row_y(1) - 4 || y > row_y(1) + kCtlH + 4 || x < kCtlX || x >= kCtlX + kCtlW) return -1;
        return std::clamp((x - kCtlX) / (sw_w() + kSwGap), 0, ui::kReadColors - 1);
    }
    void draw_swatches(avatar::RichCanvas& cv, const Prefs& p)
    {
        const lgfx::IFont* f = ui::skin().font(ui::Font::Bold);
        for (int k = 0; k < ui::kReadColors; ++k) {
            const ui::ReadInk ink = ui::read_ink(static_cast<ui::ReadColors>(k));
            const int x = kCtlX + k * (sw_w() + kSwGap), y = row_y(1);
            const bool sel = static_cast<int>(p.colors) == k;
            if (sel) cv.fillRoundRect(x - 3, y - 3, sw_w() + 6, kCtlH + 6, 9, ui::c565(cv, ui::skin().ink(ui::Ink::Accent)));
            cv.fillRoundRect(x, y, sw_w(), kCtlH, 7, ui::c565(cv, ink.bg));
            cv.drawRoundRect(x, y, sw_w(), kCtlH, 7, ui::c565(cv, ink.line));
            cv.setFont(f);
            cv.setTextSize(1);
            cv.setTextDatum(lgfx::textdatum_t::middle_center);
            cv.setTextColor(ui::c565(cv, ink.text));
            cv.drawString("Aa", x + sw_w() / 2, y + kCtlH / 2);
        }
    }
    bool first_ = true;
};

// ---- Chapters ----------------------------------------------------------------
class ChaptersScreen final : public screens::Screen {
public:
    void on_show() override
    {
        const int cur = media::chapter_at(media::status().position_ms);
        scroll_ = std::max(0, cur - 1);
        mark_dirty();
    }

    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        const bool dirty = take_dirty();
        if (!dirty && now - last_ms_ < 1000) return false; // the current chapter's bar moves
        last_ms_ = now;
        const ui::Skin& sk = ui::skin();
        sk.background(cv);
        screens::Header h;
        h.title = "Chapters";
        h.back = true;
        h.icon = "media";
        screens::draw_header(cv, h);
        const int n = static_cast<int>(media::chapter_count());
        const media::Status st = media::status();
        const int cur = media::chapter_at(st.position_ms);
        scroll_ = std::clamp(scroll_, 0, std::max(0, n - kVisible));
        for (int row = 0; row < kVisible; ++row) {
            const int i = scroll_ + row;
            if (i >= n) break;
            ui::ListRowSpec r;
            r.title = media::chapter_title(static_cast<std::size_t>(i));
            if (r.title.empty()) r.title = "Chapter " + std::to_string(i + 1);
            const std::uint32_t start = media::chapter_start(static_cast<std::size_t>(i));
            r.sub = i == cur ? "Now - " + clock_text(start) : clock_text(start);
            r.index = i;
            r.dim = i < cur;
            if (i == cur) {
                const std::uint32_t end = i + 1 < n ? media::chapter_start(static_cast<std::size_t>(i + 1)) : st.duration_ms;
                if (end > start) r.progress = float(st.position_ms - start) / float(end - start);
            }
            sk.list_row(cv, ui::Rect{0, list_y() + row * kRowH, screens::kW, kRowH}, r);
        }
        if (n > kVisible) { // scroll hint
            const int track = screens::kH - list_y() - 4, th = std::max(12, track * kVisible / n);
            const int ty = list_y() + (track - th) * scroll_ / std::max(1, n - kVisible);
            cv.fillRect(screens::kW - 3, ty, 2, th, ui::c565(cv, sk.ink(ui::Ink::Dim)));
        }
        sk.finish(cv);
        return true;
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_back(x, y)) {
            screens::back();
            return;
        }
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (y < list_y()) return;
        const int i = scroll_ + (y - list_y()) / kRowH;
        if (i < 0 || i >= static_cast<int>(media::chapter_count())) return;
        media::seek_to(media::chapter_start(static_cast<std::size_t>(i)));
        screens::back(); // the player, at the new chapter
    }

    void on_swipe(int dx, int dy) override
    {
        if ((dy < 0 ? -dy : dy) <= (dx < 0 ? -dx : dx)) return;
        scroll_ += dy < 0 ? 3 : -3;
        mark_dirty();
    }

    std::uint32_t idle_close_ms() const override { return 30000; }

private:
    static constexpr int kRowH = 49, kVisible = 4;
    static int list_y() { return screens::content_y() - 2; }
    int scroll_ = 0;
    std::uint32_t last_ms_ = 0;
};

TextScreen g_text;
ChaptersScreen g_chapters;

} // namespace

void load()
{
    nvs_handle_t h;
    if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) return;
    std::uint32_t v = 0;
    if (nvs_get_u32(h, kKey, &v) == ESP_OK) g_packed.store(v);
    nvs_close(h);
}

Prefs prefs()
{
    return unpack(g_packed.load());
}

void set(const Prefs& p)
{
    const std::uint32_t v = pack(p);
    if (g_packed.exchange(v) == v) return;
    settings::save_later([v] { save(v); });
}

screens::Screen& text_screen() { return g_text; }
screens::Screen& chapters_screen() { return g_chapters; }

void step_chapter(int dir)
{
    const int n = static_cast<int>(media::chapter_count());
    if (n == 0) return;
    const std::uint32_t pos = media::status().position_ms;
    const int cur = media::chapter_at(pos);
    if (dir < 0 && cur >= 0 && pos - media::chapter_start(static_cast<std::size_t>(cur)) > 4000) {
        media::seek_to(media::chapter_start(static_cast<std::size_t>(cur)));
        return;
    }
    const int to = std::clamp(cur + dir, 0, n - 1);
    if (dir > 0 && cur == n - 1) return; // already in the last
    media::seek_to(media::chapter_start(static_cast<std::size_t>(to)));
}

} // namespace stackchan::app::reading
