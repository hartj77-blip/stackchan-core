// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "balloon.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include <esp_log.h>
#include <flash_assets/flash_assets.hpp>

namespace stackchan::avatar::internal {

namespace {

// Geometry of the bottom-of-screen balloon. Panel dimensions are computed at
// draw time from the live canvas size so the same code paths drive both the
// CoreS3 (320x240) and the AtomS3R (128x128) displays.
constexpr std::int16_t kMargin = 4;
constexpr std::int16_t kPanelRadius = 10;
constexpr std::int16_t kInnerPadding = 8;
// Small panels (e.g. AtomS3R's 128x128) get the 12-px glyph; the 24-px glyph
// would eat half the screen height and leave no room for the avatar above.
constexpr std::int16_t kSmallPanelHeightThreshold = 160;
constexpr std::int16_t kBigPanelH = 40;   // for 24-px font
constexpr std::int16_t kSmallPanelH = 22; // for 12-px font

// Text too long for one line wraps onto up to kMaxLines lines (the panel
// grows upward over the mouth while it's up) and pages through the rest, each
// page held for about as long as it takes to read.
constexpr int kMaxLines = 4;
constexpr std::int16_t kLineH = 27;
constexpr std::int16_t kPageMarkW = 26; // room kept on the right for "2/3"
constexpr std::uint32_t kReadMsPerByte = 65; // ~15 characters a second
constexpr std::uint32_t kMinPageMs = 2500;
constexpr std::uint32_t kLastPageExtraMs = 1500; // the end lingers a little

// Marquee tuning (small panels only: they have no room for more lines).
constexpr std::int32_t kScrollSpeedPxPerSec = 60;
// Gap (px) of "empty space" between the trailing edge of one pass and the
// leading edge of the next so the user perceives the message restarting.
constexpr std::int32_t kRepeatGapPx = 60;

// Default minimum display time for short (non-scrolling) text. The application
// can override with `Avatar::set_balloon_text(text, hold_ms)`.
constexpr std::uint32_t kDefaultStaticHoldMs = 3000;

// The IPA Gothic u8g2 fonts (~390 KB, Japanese + Latin) live in the `assets`
// flash partition rather than the app image. If that partition hasn't been
// written (OTA-only update, erased flash) fall back to built-in ASCII fonts
// so the balloon still works, just without non-ASCII glyphs.
const lgfx::IFont* load_font(const char* asset, const lgfx::IFont* fallback)
{
    if (auto blob = flash_assets::find(asset)) {
        return new lgfx::U8g2font(blob->data());
    }
    ESP_LOGW("balloon", "%s missing, using built-in ASCII font", asset);
    return fallback;
}

const lgfx::IFont* balloon_font(bool small_panel)
{
    if (small_panel) {
        static const lgfx::IFont* const font = load_font("font/japan_gothic_12", &fonts::Font2);
        return font;
    }
    static const lgfx::IFont* const font = load_font("font/japan_gothic_24", &fonts::Font4);
    return font;
}

std::size_t utf8_len(unsigned char c)
{
    return c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
}

// Word-wrap `text` to `width` px: breaks at spaces, or anywhere inside a word
// (or a run of Japanese) too long for a line; '\n' forces a break.
std::vector<std::string> wrap(RichCanvas& canvas, const std::string& text, std::int32_t width)
{
    std::vector<std::string> lines;
    std::string line;
    std::size_t last_space = std::string::npos; // in `line`
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t n = std::min(utf8_len(static_cast<unsigned char>(text[i])), text.size() - i);
        const std::string cp = text.substr(i, n);
        i += n;
        if (cp == "\n") {
            lines.push_back(line);
            line.clear();
            last_space = std::string::npos;
            continue;
        }
        if (line.empty() && cp == " ") continue; // no leading spaces
        line += cp;
        if (canvas.textWidth(line.c_str()) <= width) {
            if (cp == " ") last_space = line.size() - 1;
            continue;
        }
        if (last_space != std::string::npos) { // break at the last space
            lines.push_back(line.substr(0, last_space));
            line.erase(0, last_space + 1);
        } else if (line.size() > cp.size()) { // one long word: break before this character
            lines.push_back(line.substr(0, line.size() - cp.size()));
            line = cp == " " ? "" : cp;
        }
        last_space = std::string::npos;
        for (std::size_t k = 0; k < line.size(); ++k) {
            if (line[k] == ' ') last_space = k;
        }
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

// Wrapping measures every character: do it once per message.
struct Wrapped {
    std::string text;
    std::int32_t width = 0;
    std::vector<std::string> lines;
};

const std::vector<std::string>& wrapped(RichCanvas& canvas, const std::string& text, std::int32_t width)
{
    static Wrapped cache;
    if (cache.text != text || cache.width != width) {
        cache.text = text;
        cache.width = width;
        cache.lines = wrap(canvas, text, width);
    }
    return cache.lines;
}

std::uint32_t page_ms(const std::vector<std::string>& lines, std::size_t first)
{
    std::size_t bytes = 0;
    for (std::size_t k = first; k < std::min(lines.size(), first + kMaxLines); ++k) bytes += lines[k].size();
    return std::max<std::uint32_t>(kMinPageMs, static_cast<std::uint32_t>(bytes) * kReadMsPerByte);
}

void draw_wrapped(RichCanvas& canvas, DrawContext& ctx, const lgfx::IFont* font, std::int16_t canvas_w,
                  std::int16_t canvas_h)
{
    const std::uint16_t fg = ctx.palette.balloon_foreground;
    const std::uint16_t bg = ctx.palette.balloon_background;
    canvas.setFont(font);
    canvas.setTextSize(1);
    const std::int16_t panel_x = kMargin;
    const std::int16_t panel_w = canvas_w - kMargin * 2;
    const std::int32_t text_w = panel_w - 2 * kInnerPadding;
    const auto* lines_p = &wrapped(canvas, *ctx.balloon_text, text_w);
    if (lines_p->size() > kMaxLines) lines_p = &wrapped(canvas, *ctx.balloon_text, text_w - kPageMarkW);
    const auto& lines = *lines_p;
    const std::size_t pages = (lines.size() + kMaxLines - 1) / kMaxLines;

    // Which page is up, from the time since the message was set.
    const std::uint32_t elapsed_ms = ctx.now_ms - ctx.balloon_set_ms;
    std::size_t page = 0;
    std::uint32_t page_end = page_ms(lines, 0);
    while (page + 1 < pages && elapsed_ms >= page_end) {
        ++page;
        page_end += page_ms(lines, page * kMaxLines);
    }
    if (elapsed_ms >= std::max(ctx.balloon_hold_ms, page_end + kLastPageExtraMs) && page + 1 == pages) {
        ctx.balloon_done = true;
    }

    // Every page of a message keeps the height of its first, so it doesn't jump.
    const int rows = static_cast<int>(std::min<std::size_t>(lines.size(), kMaxLines));
    const std::int16_t panel_h = static_cast<std::int16_t>(rows * kLineH + 12);
    const std::int16_t panel_y = canvas_h - panel_h - kMargin;
    canvas.begin_group(panel_x, panel_y, panel_w, panel_h);
    canvas.fillRoundRect(panel_x, panel_y, panel_w, panel_h, kPanelRadius, bg);
    canvas.drawRoundRect(panel_x, panel_y, panel_w, panel_h, kPanelRadius, fg);
    canvas.setTextColor(fg, bg);
    canvas.setTextDatum(lgfx::textdatum_t::middle_left);
    canvas.setClipRect(panel_x + 2, panel_y + 2, panel_w - 4, panel_h - 4);
    for (int r = 0; r < rows; ++r) {
        const std::size_t k = page * kMaxLines + static_cast<std::size_t>(r);
        if (k >= lines.size()) break;
        canvas.drawString(lines[k].c_str(), panel_x + kInnerPadding, panel_y + 6 + r * kLineH + kLineH / 2);
    }
    canvas.clearClipRect();
    if (pages > 1) { // "2/3" in the corner: there's more coming
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%u/%u", static_cast<unsigned>(page + 1), static_cast<unsigned>(pages));
        canvas.setFont(&fonts::Font0);
        canvas.setTextDatum(lgfx::textdatum_t::bottom_right);
        canvas.drawString(buf, panel_x + panel_w - 6, panel_y + panel_h - 2);
    }
    canvas.end_group();
}

} // namespace

void draw_balloon(RichCanvas& canvas, DrawContext& ctx)
{
    if (!ctx.balloon_text.has_value()) {
        return;
    }
    const auto& text = *ctx.balloon_text;
    if (text.empty()) {
        return;
    }

    const std::uint16_t fg = ctx.palette.balloon_foreground;
    const std::uint16_t bg = ctx.palette.balloon_background;

    const std::int16_t canvas_w = static_cast<std::int16_t>(canvas.width());
    const std::int16_t canvas_h = static_cast<std::int16_t>(canvas.height());
    const bool small_panel = canvas_h <= kSmallPanelHeightThreshold;
    const auto* font = balloon_font(small_panel);
    const std::int16_t panel_h = small_panel ? kSmallPanelH : kBigPanelH;
    const std::int16_t panel_x = kMargin;
    const std::int16_t panel_w = canvas_w - kMargin * 2;
    const std::int16_t panel_y = canvas_h - panel_h - kMargin;

    canvas.setFont(font);
    canvas.setTextSize(1);
    const std::int32_t inner_x = panel_x + kInnerPadding;
    const std::int32_t inner_w = panel_w - 2 * kInnerPadding;
    const std::int32_t text_w = canvas.textWidth(text.c_str());
    if (text_w > inner_w && !small_panel) {
        draw_wrapped(canvas, ctx, font, canvas_w, canvas_h);
        return;
    }

    // Composite the bottom balloon strip as one group (direct strategy clears +
    // blits the whole panel; buffered strategy treats it as a no-op).
    canvas.begin_group(panel_x, panel_y, panel_w, panel_h);
    canvas.fillRoundRect(panel_x, panel_y, panel_w, panel_h, kPanelRadius, bg);
    canvas.drawRoundRect(panel_x, panel_y, panel_w, panel_h, kPanelRadius, fg);
    canvas.setTextColor(fg, bg);

    const std::int32_t mid_y = panel_y + panel_h / 2;
    const std::uint32_t elapsed_ms = ctx.now_ms - ctx.balloon_set_ms;

    if (text_w <= inner_w) {
        // Text fits — static centered. Mark done after the configured hold.
        canvas.setTextDatum(lgfx::textdatum_t::middle_center);
        canvas.drawString(text.c_str(), panel_x + panel_w / 2, mid_y);

        const std::uint32_t hold_ms =
            std::max(ctx.balloon_hold_ms, kDefaultStaticHoldMs);
        if (elapsed_ms >= hold_ms) {
            ctx.balloon_done = true;
        }
        canvas.end_group();
        return;
    }

    // Marquee: text starts just past the right inner edge and scrolls left.
    // A single "pass" travels `text_w + inner_w` pixels (entry + traverse +
    // exit). One full cycle adds `kRepeatGapPx` so the message restarts with
    // a perceivable gap.
    const std::int32_t one_pass_px = text_w + inner_w;
    const std::int32_t cycle_px = one_pass_px + kRepeatGapPx;
    const std::int32_t offset_in_cycle =
        static_cast<std::int32_t>(elapsed_ms) * kScrollSpeedPxPerSec / 1000 % cycle_px;
    const std::int32_t x = inner_x + inner_w - offset_in_cycle;

    canvas.setClipRect(inner_x, panel_y, inner_w, panel_h);
    canvas.setTextDatum(lgfx::textdatum_t::middle_left);
    canvas.drawString(text.c_str(), x, mid_y);
    canvas.clearClipRect();

    // Mark done once the message has scrolled across at least once
    // (or the caller-requested hold time has elapsed, whichever is longer).
    const std::uint32_t one_pass_ms =
        static_cast<std::uint32_t>(one_pass_px) * 1000u /
        static_cast<std::uint32_t>(kScrollSpeedPxPerSec);
    const std::uint32_t complete_at = std::max(ctx.balloon_hold_ms, one_pass_ms);
    if (elapsed_ms >= complete_at) {
        ctx.balloon_done = true;
    }
    canvas.end_group();
}

} // namespace stackchan::avatar::internal
