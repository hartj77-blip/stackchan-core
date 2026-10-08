// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Aqua: the Mac OS X 10.0-10.4 look (gel controls, a grey unified title
// bar, Activity Monitor, striped lists, the Dock), with navigation from the
// small screens of the same era (iPod, the first iPhone): a labelled "Back"
// on the left, "Done" on the right, the title in the middle. Desktop window
// controls (traffic lights) mean nothing on a one-screen robot, so there
// are none.
//
// Type is sized for a 2" screen read from a desk away: 15 px text, 13 px
// minimum, 26 px values, black on white panels (pinstripes only behind
// nothing). Graphite at night and in quiet hours.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "skins.hpp"

namespace stackchan::ui::detail {

namespace {

constexpr int kW = 320, kH = 240;
constexpr int kBarH = 36;     // title bar
constexpr int kToolH = 30;    // toolbar row under it (range control)
constexpr int kStatusH = 22;  // Finder-style status line

const Rgb kText = hex(0x000000), kDim = hex(0x4A4A4A), kStripe = hex(0xEDF3FE), kGStripe = hex(0xEEF0F2);
const Rgb kOk = hex(0x2E9E22), kWarn = hex(0xD97E00), kCrit = hex(0xD42A20), kUnknown = hex(0x8A8A8A);
const Rgb kAmGreen = hex(0x2BEA2B), kAmGrid = hex(0x0B3A0B), kAmPurple = hex(0xC46CF0), kAmRed = hex(0xFF4B3E);

Rgb level_rgb(Level l)
{
    switch (l) {
    case Level::Ok: return kOk;
    case Level::Warn: return kWarn;
    case Level::Crit: return kCrit;
    default: return kUnknown;
    }
}

// Status lights keep their colour in Graphite: they carry meaning.
const char* status_light(Level l)
{
    switch (l) {
    case Level::Warn: return "aqua_light_yellow";
    case Level::Crit: return "aqua_light_red";
    default: return "aqua_light_green";
    }
}

const char* level_word(Level l)
{
    switch (l) {
    case Level::Ok: return "OK";
    case Level::Warn: return "Warning";
    case Level::Crit: return "Problem";
    default: return "";
    }
}

bool is_range(const char* a)
{
    return a != nullptr && (std::strcmp(a, "1h") == 0 || std::strcmp(a, "24h") == 0 || std::strcmp(a, "7d") == 0);
}

class AquaSkin final : public Skin {
public:
    explicit AquaSkin(bool graphite) : g_(graphite) {}

    ThemeId id() const override { return ThemeId::Aqua; }
    int bar_h() const override { return kBarH; }
    int content_y() const override { return kBarH + 4; }
    Rgb face_fg() const override { return hex(0x1A1A1A); }
    Rgb face_bg() const override { return hex(0x000000); } // the orb glows on black
    bool draws_battery() const override { return true; }

    Rgb ink(Ink i) const override
    {
        switch (i) {
        case Ink::Bg: return hex(0xE8E8E8);
        case Ink::Surface: return hex(0xFFFFFF);
        case Ink::Surface2: return hex(0xFFFFFF);
        case Ink::Border: return hex(0xA8A8A8);
        case Ink::Text: return kText;
        case Ink::Dim: return kDim;
        case Ink::Accent: return g_ ? hex(0x6E7C8A) : hex(0x2F6FD6);
        case Ink::OnAccent: return hex(0xFFFFFF);
        case Ink::Ok: return kOk;
        case Ink::Warn: return kWarn;
        case Ink::Crit: return kCrit;
        case Ink::Unknown: return kUnknown;
        case Ink::Line0: return kAmGreen;
        case Ink::Line1: return kAmRed;
        case Ink::Line2: return hex(0x3A7DE0);
        case Ink::Line3: return kAmPurple;
        }
        return kText;
    }

    const lgfx::IFont* font(Font f) const override
    {
        switch (f) {
        case Font::Title: return kAquaB15;
        case Font::Body: return kAqua15;
        case Font::Small: return kAqua13;
        case Font::Bold: return kAquaB15;
        case Font::Number: return kAquaB26;
        }
        return kAqua15;
    }

    // ---- helpers ----

    const char* capsule(bool accent) const
    {
        return accent ? (g_ ? "aqua_capsule_graphite" : "aqua_capsule_blue") : "aqua_capsule_clear";
    }
    Rgb stripe() const { return g_ ? kGStripe : kStripe; }

    void pinstripe(Canvas& cv, int y0, int y1) const
    {
        const std::uint16_t a = c565(cv, hex(0xE6E6E6)), b = c565(cv, hex(0xEDEDED));
        for (int y = y0; y < y1; ++y) cv.drawFastHLine(0, y, kW, (y / 2) % 2 ? a : b);
    }

    void metal(Canvas& cv, int y, int h) const
    {
        static const Stop kStops[] = {{0, hex(0xF0F0F0)}, {0.5f, hex(0xDCDCDC)}, {1, hex(0xC4C4C4)}};
        vgrad(cv, 0, y, kW, h, kStops, 3);
        cv.drawFastHLine(0, y, kW, c565(cv, hex(0xFAFAFA)));
        cv.drawFastHLine(0, y + h - 1, kW, c565(cv, hex(0x8A8A8A)));
    }

    // Close: a clear gel with an X (the same mark as every theme's close).
    void close_gel(Canvas& cv, int x, int y) const
    {
        gel(cv, x, y, 44, nullptr, false);
        glyph(cv, Glyph::Close, x + 22, y + 12, 12, hex(0x202020), hex(0xEDEDED));
    }

    // A gel capsule with a label; accent = the blue (default) button.
    void gel(Canvas& cv, int x, int y, int w, const char* label, bool accent, const lgfx::IFont* f = nullptr) const
    {
        blit3(cv, capsule(accent), x, y, w);
        if (label == nullptr) return;
        f = f != nullptr ? f : kAquaB13;
        const bool white = accent && !g_;
        if (white) put(cv, f, label, x + w / 2, y + 13, hex(0x16407F), lgfx::textdatum_t::middle_center);
        put(cv, f, label, x + w / 2, y + 12, white ? hex(0xFFFFFF) : kText, lgfx::textdatum_t::middle_center);
    }

    // ---- widgets ----

    void background(Canvas& cv) const override { pinstripe(cv, 0, kH); }

    // [< Back]   Title   [action] [x]
    void header(Canvas& cv, const HeaderSpec& h) const override
    {
        metal(cv, 0, kBarH);
        HeaderHits& hh = header_hits();
        hh = {};
        constexpr int gy = (kBarH - 24) / 2, ty = kBarH / 2; // the gels are 24 px
        int left = 8, right = kW - 8;
        if (h.close) {
            close_gel(cv, kW - 50, gy);
            hh.close = finger({kW - 50, gy, 44, 24});
            right = kW - 56;
        }
        if (h.back) {
            gel(cv, 6, gy, 66, nullptr, false);
            cv.fillTriangle(16, ty, 23, ty - 5, 23, ty + 5, c565(cv, hex(0x202020)));
            put(cv, kAquaB13, "Back", 27, ty, kText);
            hh.back = finger({6, gy, 66, 24});
            left = 78;
        }
        if (h.action != nullptr && !is_range(h.action)) {
            // One pill left of Done: a status light + word when it carries a level.
            cv.setFont(kAquaB13);
            const int w = int(cv.textWidth(h.action)) + (h.action_level != Level::Unknown ? 34 : 22);
            const int x = right - w;
            gel(cv, x, gy, w, nullptr, false);
            int tx = x + 11;
            if (h.action_level != Level::Unknown) {
                blit(cv, status_light(h.action_level), x + 8, ty - 7);
                tx += 14;
            }
            put(cv, kAquaB13, h.action, tx, ty, kText);
            hh.action = finger({x, gy, w, 24});
            right = x - 6;
        }
        if (h.title != nullptr && h.title[0] != '\0') {
            cv.setFont(kAquaB15);
            const int tw = cv.textWidth(h.title);
            int x = kW / 2;
            if (x - tw / 2 < left) x = left + tw / 2;
            if (x + tw / 2 > right) x = right - tw / 2;
            cv.setClipRect(left, 0, std::max(0, right - left), kBarH);
            put(cv, kAquaB15, h.title, x, ty, kText, lgfx::textdatum_t::middle_center);
            cv.clearClipRect();
        }
        if (is_range(h.action)) {
            // The range sits in a toolbar row under the title, as Tiger's unified toolbars did.
            metal(cv, kBarH - 1, kToolH);
            static const char* const kLabels[] = {"1 Hour", "24 Hours", "7 Days"};
            const int sel = std::strcmp(h.action, "1h") == 0 ? 0 : std::strcmp(h.action, "24h") == 0 ? 1 : 2;
            segmented(cv, 40, kBarH + 2, 240, 24, kLabels, 3, sel);
            hh.action = {30, kBarH - 2, 260, kToolH + 6};
        }
    }

    // A capsule when it's bar-sized; a big target gets the square bevel button.
    void button(Canvas& cv, int x, int y, int w, int h, const char* label, bool primary) const override
    {
        if (h >= 34) aqua::bevel_button(cv, Rect{x, y, w, h}, label, primary, g_);
        else gel(cv, x, y + (h - 24) / 2, w, label, primary, kAquaB15);
    }

    bool face(Canvas& cv, const FaceView& v) const override { return orb_face(cv, v); }
    bool level(Canvas& cv, bool light, int pct) const override { return aqua::level(*this, cv, light, pct); }

    // ---- app screens (aqua_apps.cpp) ----
    void tile(Canvas& cv, Rect r, const TileSpec& t) const override { aqua::tile(*this, cv, r, t, g_); }
    void list_row(Canvas& cv, Rect r, const ListRowSpec& row) const override { aqua::list_row(*this, cv, r, row, g_); }
    void toolbar(Canvas& cv, Rect r) const override { aqua::toolbar(*this, cv, r, g_); }
    void notice(Canvas& cv, const char* text) const override { aqua::notice(*this, cv, text, g_); }
    void player(Canvas& cv, const PlayerView& v, PlayerHits& h) const override { aqua::player(*this, cv, v, h, g_); }
    void clock(Canvas& cv, const ClockView& v, ClockHits& h) const override { aqua::clock(*this, cv, v, h, g_); }
    void camera(Canvas& cv, const CameraView& v, CameraHits& h) const override { aqua::camera(*this, cv, v, h, g_); }
    void gallery(Canvas& cv, const GalleryView& v, GalleryHits& h) const override { aqua::gallery(*this, cv, v, h, g_); }
    Rect sheet(Canvas& cv, Rect r, const char* title) const override { return aqua::sheet(*this, cv, r, title, g_); }

    void toggle(Canvas& cv, int x, int y, bool on) const override
    {
        const char* name = on ? (g_ ? "aqua_check_graphite" : "aqua_check_blue") : "aqua_check_off";
        blit(cv, name, x + 34, y + 7);
    }

    void slider(Canvas& cv, int x, int y, int w, int h, float frac, const char* label) const override
    {
        frac = std::clamp(frac, 0.0f, 1.0f);
        const int tw = label != nullptr && label[0] != '\0' ? w - 52 : w;
        const int cy = y + h / 2;
        cv.fillSmoothRoundRect(x, cy - 3, tw, 6, 3, c565(cv, hex(0x9C9C9C)));
        cv.fillSmoothRoundRect(x + 1, cy - 2, tw - 2, 4, 2, c565(cv, hex(0xE4E4E4)));
        const int fx = int(frac * (tw - 16));
        cv.fillSmoothRoundRect(x + 1, cy - 2, std::max(fx + 8, 4), 4, 2, c565(cv, g_ ? hex(0xA3AEB9) : hex(0x6FA6EE)));
        blit(cv, g_ ? "aqua_thumb_graphite" : "aqua_thumb_blue", x + fx, cy - 12);
        if (tw != w) put(cv, kAquaB15, label, x + w, cy, kText, lgfx::textdatum_t::middle_right);
    }

    void segmented(Canvas& cv, int x, int y, int w, int h, const char* const* labels, int n, int sel) const override
    {
        const int cy = y + (h - 24) / 2;
        blit3(cv, capsule(false), x, cy, w);
        const int seg = w / std::max(1, n);
        if (sel >= 0 && sel < n) blit3(cv, capsule(true), x + sel * seg, cy, sel == n - 1 ? w - sel * seg : seg + 2);
        for (int i = 0; i < n; ++i) {
            if (i > 0 && i != sel && i != sel + 1) cv.drawFastVLine(x + i * seg, cy + 4, 16, c565(cv, hex(0x9A9A9A)));
            const bool on = i == sel && !g_;
            if (on) put(cv, kAquaB13, labels[i], x + i * seg + seg / 2, cy + 13, hex(0x16407F), lgfx::textdatum_t::middle_center);
            put(cv, kAquaB13, labels[i], x + i * seg + seg / 2, cy + 12, on ? hex(0xFFFFFF) : kText,
                lgfx::textdatum_t::middle_center);
        }
    }

    void row(Canvas& cv, int x, int y, int w, int h, int index) const override
    {
        cv.fillRect(x, y, w, h, c565(cv, index % 2 ? stripe() : hex(0xFFFFFF)));
        cv.drawFastHLine(x, y + h - 1, w, c565(cv, hex(0xD4D4D4)));
    }

    // A white rounded panel (tinted by level for Glance).
    void card(Canvas& cv, int x, int y, int w, int h, Level l) const override
    {
        Rgb inner = hex(0xFFFFFF);
        if (l == Level::Warn) inner = hex(0xFFF1D6);
        else if (l == Level::Crit) inner = hex(0xFFDDD9);
        cv.fillSmoothRoundRect(x, y, w, h, 6, c565(cv, hex(0xA8A8A8)));
        cv.fillSmoothRoundRect(x + 1, y + 1, w - 2, h - 2, 5, c565(cv, inner));
    }

    void status_dot(Canvas& cv, int cx, int cy, Level l) const override { blit(cv, status_light(l), cx - 7, cy - 7); }

    void message(Canvas& cv, const char* t) const override
    {
        put(cv, kAqua15, t, kW / 2, (kBarH + kH) / 2, kDim, lgfx::textdatum_t::middle_center);
    }

    // ---- Activity Monitor pieces ----

    void am_graph(Canvas& cv, const std::vector<float>& v, float lo, float hi, int x, int y, int w, int h, Rgb line) const
    {
        cv.fillSmoothRoundRect(x, y, w, h, 3, c565(cv, hex(0x000000)));
        for (int gx = x + 8; gx < x + w - 1; gx += 8) cv.drawFastVLine(gx, y + 1, h - 2, c565(cv, kAmGrid));
        plot(cv, v, lo, hi, x + 1, y + 1, w - 2, h - 2, line, mix(hex(0x000000), line, 0.45f), true, 1);
    }

    void pie(Canvas& cv, int cx, int cy, int r, const float* parts, const Rgb* colours, int n) const
    {
        float a = -90.0f;
        for (int i = 0; i < n; ++i) {
            const float b = a + 360.0f * std::clamp(parts[i], 0.0f, 1.0f);
            if (b > a + 0.5f) cv.fillArc(cx, cy, 0, r, a, b, c565(cv, colours[i]));
            a = b;
        }
    }

    void status_line(Canvas& cv, Level l, const std::string& msg) const
    {
        const int y = kH - kStatusH;
        metal(cv, y, kStatusH);
        blit(cv, status_light(l), 7, y + 4);
        cv.setFont(kAqua13);
        put(cv, kAqua13, fit(cv, msg, kW - 34).c_str(), 26, y + kStatusH / 2, hex(0x222222));
    }

    // ---- the dashboards ----

    void overview(Canvas& cv, const OverviewView& v, const HeaderSpec& h, OverviewHits& hits) const override
    {
        pinstripe(cv, kBarH, kH);
        header(cv, h);
        hits.action = action_hit();
        if (!v.have) {
            message(cv, v.waiting);
            return;
        }
        constexpr int bw = 100, gap = 5;
        const int top = kBarH + 4, bh = (kH - kStatusH - 4 - top - gap) / 2;
        for (std::size_t i = 0; i < v.tiles.size() && i < 6; ++i) {
            const TileView& t = v.tiles[i];
            const int x = 5 + int(i % 3) * (bw + gap), y = top + int(i / 3) * (bh + gap);
            hits.tiles[i] = {x, y, bw, bh};
            card(cv, x, y, bw, bh, Level::Unknown);
            const std::string label = t.key == "cpu" ? "CPU" : t.key == "temp" ? "Temp" : t.key == "mem" ? "Memory"
                                    : t.key == "net" ? "Network" : t.key == "disk" ? "Disk" : t.key == "media" ? "Media" : t.label;
            put(cv, kAquaB13, label.c_str(), x + 8, y + 11, kDim);
            const bool alarm = t.level == Level::Warn || t.level == Level::Crit;
            if (alarm) blit(cv, status_light(t.level), x + bw - 19, y + 4);
            const Rgb vc = alarm ? level_rgb(t.level) : kText;
            if (t.key == "mem" || t.key == "disk") {
                const float f = std::clamp(t.bar >= 0 ? t.bar : float(std::atof(t.value.c_str())) / 100.0f, 0.0f, 1.0f);
                const float parts[] = {f, 1 - f};
                const Rgb cols[] = {t.key == "mem" ? hex(0xE5453B) : hex(0x3A7DE0), hex(0x3EC23E)};
                pie(cv, x + 26, y + bh / 2 + 9, 19, parts, cols, 2);
                put(cv, kAquaB26, t.value.c_str(), x + 50, y + bh / 2 + 2, vc);
                cv.setFont(kAquaB26);
                const int vw = cv.textWidth(t.value.c_str());
                put(cv, kAqua13, "%", x + 52 + vw, y + bh / 2 + 6, kDim);
                put(cv, kAqua13, t.key == "mem" ? "used" : "full", x + 50, y + bh / 2 + 24, kDim);
            } else if (t.key == "media") {
                const std::size_t n = std::min<std::size_t>(v.services.size(), 3);
                for (std::size_t k = 0; k < n; ++k) {
                    const int ry = y + 30 + int(k) * 18;
                    blit(cv, status_light(v.services[k].level), x + 6, ry - 7);
                    cv.setFont(kAqua13);
                    put(cv, kAqua13, fit(cv, v.services[k].label, bw - 30).c_str(), x + 25, ry, kText);
                }
                if (n == 0) put(cv, kAquaB26, t.value.c_str(), x + 8, y + 38, vc);
            } else {
                const std::string val = t.key == "temp" ? t.value + "\xC2\xB0" : t.key == "cpu" ? t.value + "%" : t.value;
                put(cv, kAquaB26, val.c_str(), x + 8, y + 34, vc);
                if (t.key == "net") {
                    cv.setFont(kAquaB26);
                    put(cv, kAqua13, "Mb/s", x + 11 + cv.textWidth(val.c_str()), y + 38, kDim);
                }
                const Rgb line = t.key == "net" ? kAmPurple : alarm ? hex(0xF2A21D) : kAmGreen;
                am_graph(cv, t.spark.v, t.spark.lo, t.spark.hi, x + 6, y + 50, bw - 12, bh - 56, line);
            }
        }
        hits.problems = {0, kH - kStatusH - 4, kW, kStatusH + 4};
        std::string msg;
        if (v.problems.empty()) msg = v.failed ? "Can't reach the desk" : "Nothing wrong";
        else {
            char n[24];
            std::snprintf(n, sizeof(n), "%u problem%s: ", unsigned(v.problems.size()), v.problems.size() == 1 ? "" : "s");
            msg = n + v.problems[0];
        }
        status_line(cv, v.problems.empty() ? (v.failed ? Level::Warn : Level::Ok) : v.level, msg);
    }

    void page(Canvas& cv, const PageView& v, const HeaderSpec& h, PageHits& hits) const override
    {
        cv.fillScreen(c565(cv, hex(0xFFFFFF)));
        header(cv, h);
        const int top = is_range(h.action) ? kBarH + kToolH - 1 : kBarH;
        if (!v.have) {
            pinstripe(cv, top, kH);
            message(cv, v.waiting);
            return;
        }
        int y = top;
        const int ngraphs = int(std::min<std::size_t>(v.graphs.size(), 2));
        if (ngraphs > 0) {
            const int area = ngraphs == 1 ? 84 : 104;
            pinstripe(cv, top, top + area);
            const int gh = ngraphs == 1 ? area - 8 : (area - 12) / 2;
            for (int i = 0; i < ngraphs; ++i) {
                const GraphView& g = v.graphs[std::size_t(i)];
                const int gy = top + 4 + i * (gh + 4);
                const Rgb line = i == 0 ? kAmGreen : kAmPurple;
                cv.fillSmoothRoundRect(6, gy, kW - 12, gh, 4, c565(cv, hex(0x000000)));
                for (int gx = 14; gx < kW - 7; gx += 8) cv.drawFastVLine(gx, gy + 1, gh - 2, c565(cv, kAmGrid));
                for (std::size_t l = 0; l < g.lines.size() && l < 2; ++l) {
                    const Rgb lc = l == 0 ? line : kAmRed;
                    plot(cv, g.lines[l].v, g.lo, g.hi, 7, gy + 1, kW - 14, gh - 2, lc, mix(hex(0x000000), lc, 0.45f), l == 0, 1);
                }
                const float last = g.lines.empty() ? NAN : last_value(g.lines[0].v);
                const std::string big = fmt_value(last) + (g.unit == "%" ? "%" : "");
                const lgfx::IFont* bf = ngraphs == 1 ? kAquaB26 : kAquaB15;
                put(cv, bf, big.c_str(), 14, gy + (ngraphs == 1 ? 18 : 12), hex(0xFFFFFF));
                cv.setFont(bf);
                const int bx = 20 + cv.textWidth(big.c_str());
                std::string cap = g.label + (g.unit.empty() || g.unit == "%" ? "" : " (" + g.unit + ")");
                if (g.lines.size() > 1) cap += "  " + g.lines[1].name + " " + fmt_value(last_value(g.lines[1].v));
                put(cv, kAqua13, cap.c_str(), bx, gy + (ngraphs == 1 ? 20 : 12), hex(0x9BE89B));
            }
            y = top + area;
        }
        const bool list_only = ngraphs == 0;
        int stripe_i = 0;
        constexpr int kRowH = 24;
        for (std::size_t i = 0; i < v.rows.size() && y + kRowH <= kH; ++i) {
            const RowView& r = v.rows[i];
            if (r.level == Level::Section) {
                static const Stop kStops[] = {{0, hex(0xE6EBF3)}, {1, hex(0xD0D8E6)}};
                vgrad(cv, 0, y, kW, 18, kStops, 2);
                put(cv, kAquaB13, r.label.c_str(), 10, y + 9, hex(0x34445C));
                y += 18;
                continue;
            }
            row(cv, 0, y, kW, kRowH, stripe_i++);
            hits.set(i, {0, y, kW, kRowH});
            if (list_only) {
                blit(cv, status_light(r.level), 7, y + 5);
                cv.setFont(kAquaB13);
                const int vw = r.level == Level::Ok ? 0 : int(cv.textWidth(level_word(r.level))) + 10;
                cv.setFont(kAqua15);
                put(cv, kAqua15, fit(cv, r.label, kW - 36 - vw).c_str(), 28, y + kRowH / 2, kText);
                if (vw > 0) put(cv, kAquaB13, level_word(r.level), kW - 8, y + kRowH / 2, level_rgb(r.level), lgfx::textdatum_t::middle_right);
            } else {
                cv.setFont(kAquaB15);
                const int vw = std::min(150, int(cv.textWidth(r.value.c_str())));
                cv.setFont(kAqua15);
                put(cv, kAqua15, fit(cv, r.label, kW - 26 - vw).c_str(), 10, y + kRowH / 2, kDim);
                cv.setFont(kAquaB15);
                put(cv, kAquaB15, fit(cv, r.value, 150).c_str(), kW - 10, y + kRowH / 2,
                    r.level == Level::Warn || r.level == Level::Crit ? level_rgb(r.level) : kText, lgfx::textdatum_t::middle_right);
            }
            y += kRowH;
        }
        if (y < kH) pinstripe(cv, y, kH);
        if (v.failed) put(cv, kAqua13, "old", kW - 8, top + 6, kWarn, lgfx::textdatum_t::top_right);
    }

    // ---- launcher: the desktop and the Dock ----

    // The desktop: places as desktop icons (top left), the apps in the Dock,
    // each label under its own icon, page dots under the Dock.
    void launcher(Canvas& cv, const std::vector<AppView>& apps, const std::vector<PlaceView>& places, int page,
                  LauncherHits& hits) const override
    {
        constexpr int kPerPage = 5, kSlot = 61, kIconY = 140, kDockY = 152, kLabelY = 198;
        if (!blit(cv, g_ ? "graphite_desktop" : "aqua_desktop", 0, 0)) cv.fillScreen(c565(cv, hex(0x2C6FD8)));
        menubar(cv, nullptr, nullptr, -1, nullptr, false);
        close_gel(cv, kW - 50, 28);
        hits.close = finger({kW - 50, 28, 44, 24});
        hits.place_count = 0;
        for (int i = 0; i < std::min(3, int(places.size())); ++i) {
            const PlaceView& p = places[std::size_t(i)];
            const int ix = 6 + i * 74, iy = 30;
            char icon[32];
            std::snprintf(icon, sizeof(icon), "aqua_icon_%s", p.icon);
            blit(cv, icon, ix + 13, iy);
            cv.setFont(kAquaB13);
            const std::string label = fit(cv, p.label, 70);
            const int lw = cv.textWidth(label.c_str()) + 10;
            cv.fillSmoothRoundRect(ix + 37 - lw / 2, iy + 54, lw, 18, 9, c565(cv, hex(0x16407F)));
            put(cv, kAquaB13, label.c_str(), ix + 37, iy + 63, hex(0xFFFFFF), lgfx::textdatum_t::middle_center);
            hits.places[i] = {ix, iy - 4, 74, 80};
            hits.place_ids[i] = p.id;
            ++hits.place_count;
        }
        const int pages = apps.empty() ? 1 : (int(apps.size()) + kPerPage - 1) / kPerPage;
        hits.per_page = kPerPage;
        hits.pages = pages;
        hits.first = page * kPerPage;
        hits.count = 0;
        blit(cv, "aqua_dock", 8, kDockY);
        const int n = std::min(kPerPage, int(apps.size()) - page * kPerPage);
        const int x0 = kW / 2 - n * kSlot / 2;
        for (int i = 0; i < n; ++i) {
            const AppView& a = apps[std::size_t(page * kPerPage + i)];
            const int cx = x0 + i * kSlot + kSlot / 2;
            char name[32];
            std::snprintf(name, sizeof(name), "aqua_icon_%s", a.icon);
            if (!blit(cv, name, cx - 24, kIconY)) cv.fillSmoothRoundRect(cx - 22, kIconY + 2, 44, 44, 10, c565(cv, hex(0x8E8E93)));
            // The label under its icon (no hover on a touch screen): one or
            // two lines, on a dark pill so it reads over the glass.
            cv.setFont(kAqua13);
            // Words wrap (two lines at most); a single long word is cut.
            const std::string label = a.label;
            const std::vector<std::string> lines = label.find(' ') == std::string::npos
                                                       ? std::vector<std::string>{fit(cv, label, kSlot - 1)}
                                                       : wrap_lines(cv, label, kSlot - 1, 2);
            int lw = 0;
            for (const auto& l : lines) lw = std::max(lw, int(cv.textWidth(l.c_str())));
            const int lh = 13 * int(lines.size()) + 4;
            cv.fillSmoothRoundRect(cx - lw / 2 - 4, kLabelY - 2, lw + 8, lh, 7, c565(cv, hex(0x1E1E1E)));
            for (std::size_t k = 0; k < lines.size(); ++k) {
                put(cv, kAqua13, lines[k].c_str(), cx, kLabelY + 5 + int(k) * 13, hex(0xFFFFFF), lgfx::textdatum_t::middle_center);
            }
            hits.apps[hits.count++] = {cx - kSlot / 2, kIconY - 6, kSlot, kH - kIconY + 6};
        }
        if (pages > 1) {
            int dx = kW / 2 - (pages - 1) * 6;
            for (int i = 0; i < pages; ++i, dx += 12) {
                cv.fillSmoothCircle(dx, kH - 5, 3, i == page ? c565(cv, hex(0xFFFFFF)) : c565(cv, hex(0x7FA3D9)));
            }
        }
    }

    // The menu bar: our own mark (not the Apple logo), the app name, a status
    // item; mic, battery and clock as menu extras.
    // Returns where the gear (quick settings) went: its left edge.
    int menubar(Canvas& cv, const char* status, const char* clock, int battery, const char* admin, bool mic) const
    {
        static const Stop kStops[] = {{0, hex(0xFFFFFF)}, {1, hex(0xE4E4E4)}};
        vgrad(cv, 0, 0, kW, 22, kStops, 2);
        cv.drawFastHLine(0, 22, kW, c565(cv, hex(0x8A8A8A)));
        const std::uint16_t ink = c565(cv, hex(0x1C1C1C));
        cv.fillSmoothRoundRect(8, 5, 13, 12, 3, ink);
        cv.fillRect(11, 9, 2, 2, c565(cv, hex(0xFFFFFF)));
        cv.fillRect(16, 9, 2, 2, c565(cv, hex(0xFFFFFF)));
        cv.fillRect(12, 13, 5, 1, c565(cv, hex(0xFFFFFF)));
        put(cv, kAquaB13, product_title(), 28, 11, kText);
        int x = 116;
        if (status != nullptr && status[0] != '\0') {
            put(cv, kAqua13, status, x, 11, kText);
            cv.setFont(kAqua13);
            x += cv.textWidth(status) + 10;
        }
        if (admin != nullptr && admin[0] != '\0') put(cv, kAquaB13, admin, x, 11, hex(0xB34700));
        int rx = kW - 8;
        if (clock != nullptr && clock[0] != '\0') {
            put(cv, kAquaB13, clock, rx, 11, kText, lgfx::textdatum_t::middle_right);
            cv.setFont(kAquaB13);
            rx -= cv.textWidth(clock) + 8;
        }
        // The gear: quick settings (a menu extra beside the clock).
        glyph(cv, Glyph::Gear, rx - 8, 11, 14, kText, hex(0xF0F0F0));
        const int gear_x = rx - 16;
        rx -= 26;
        if (battery >= 0) {
            cv.drawRect(rx - 22, 6, 20, 10, ink);
            cv.fillRect(rx - 2, 9, 2, 4, ink);
            cv.fillRect(rx - 20, 8, std::max(1, 16 * std::clamp(battery, 0, 100) / 100), 6,
                        battery < 20 ? c565(cv, kCrit) : ink);
            rx -= 30;
        }
        if (mic) {
            const std::uint16_t mc = c565(cv, g_ ? hex(0x6E7C8A) : hex(0x2F6FD6));
            cv.fillSmoothRoundRect(rx - 4, 4, 7, 10, 3, mc);
            cv.fillRect(rx - 1, 14, 1, 3, mc);
            cv.fillRect(rx - 4, 17, 7, 1, mc);
        }
        return gear_x;
    }

    // ---- HUD over the face: the menu bar and a gel status bar ----

    void hud(Canvas& cv, const HudView& v, HudHits& hits) const override
    {
        hits = {};
        const std::string status = v.status != nullptr ? sentence(v.status) : "";
        cv.begin_group(0, 0, kW, 23);
        const int gear_x = menubar(cv, status.c_str(), v.clock, v.battery, v.admin_left > 0 ? "Admin" : nullptr, v.listening);
        cv.end_group();
        hits.quick = {gear_x - 14, 0, kW - gear_x + 14, 44}; // the gear and the clock: one target
        if (v.boot_hint && !v.balloon) {
            // The hint, in a wide capsule where the line usually is.
            constexpr int dx = 8, dy = 200, dw = kW - 16, dh = 34;
            cv.begin_group(dx, dy, dw, dh);
            blit3(cv, "aqua_capsule_clear", dx, dy + 5, dw);
            put(cv, kAqua13, kFaceHint, kW / 2, dy + 17, kText, lgfx::textdatum_t::middle_center);
            cv.end_group();
            return;
        }
        if (v.admin_left > 0) {
            // Admin rights: a real button under the menu bar (the bar is
            // too crowded and too thin to tap), saying what a tap does.
            char label[32];
            std::snprintf(label, sizeof(label), "End admin  %d:%02d", v.admin_left / 60, v.admin_left % 60);
            constexpr int gw = 150, gx = (kW - gw) / 2, gy = 27;
            cv.begin_group(gx, gy, gw, 26);
            gel(cv, gx, gy, gw, label, false);
            cv.end_group();
            hits.admin = {gx - 10, gy - 6, gw + 20, 40};
        }
        if (v.balloon) return;
        if (!v.stats) {
            if (v.line.empty()) return;
            constexpr int dx = 50, dy = 200, dw = 220, dh = 34;
            const bool glyph = v.line_icon != HudView::LineIcon::None;
            cv.begin_group(dx, dy, dw, dh);
            blit3(cv, "aqua_capsule_clear", dx, dy + 5, dw);
            if (glyph) line_glyph(cv, v.line_icon, dx + 20, dy + 17, kText);
            cv.setFont(kAquaB15);
            const int tx = dx + (glyph ? 34 : 14);
            put(cv, kAquaB15, fit(cv, v.line, dx + dw - 14 - tx).c_str(), tx, dy + 17, kText);
            cv.end_group();
            hits.strip = {dx, dy - 6, dw, dh + 6};
            return;
        }
        constexpr int dx = 50, dy = 200, dw = 220, dh = 34;
        cv.begin_group(dx, dy, dw, dh);
        blit3(cv, "aqua_capsule_clear", dx, dy + 5, dw);
        blit(cv, status_light(v.desk_ok ? v.level : Level::Unknown), dx + 10, dy + 10);
        char buf[16];
        int x = dx + 32;
        std::snprintf(buf, sizeof(buf), "%d%%", v.cpu);
        put(cv, kAqua13, "CPU", x, dy + 17, kDim);
        put(cv, kAquaB15, v.desk_ok ? buf : "--", x + 32, dy + 17, kText);
        x += 78;
        std::snprintf(buf, sizeof(buf), "%d\xC2\xB0", v.temp);
        put(cv, kAquaB15, v.desk_ok ? buf : "--", x, dy + 17, kText);
        x += 40;
        std::snprintf(buf, sizeof(buf), "%d%%", v.disk);
        put(cv, kAqua13, "Disk", x, dy + 17, kDim);
        put(cv, kAquaB15, v.desk_ok ? buf : "--", x + 32, dy + 17, kText);
        cv.end_group();
        hits.strip = {dx, dy - 6, dw, dh + 6};
    }

    // "PAT TO TALK" -> "Pat to talk": menu text is sentence case.
    static std::string sentence(const char* s)
    {
        std::string out(s);
        for (std::size_t i = 1; i < out.size(); ++i) out[i] = char(std::tolower(static_cast<unsigned char>(out[i])));
        return out;
    }

private:
    bool g_;
};

} // namespace

const Skin& aqua_skin(bool graphite)
{
    static const AquaSkin aqua(false), graphite_skin(true);
    return graphite ? static_cast<const Skin&>(graphite_skin) : static_cast<const Skin&>(aqua);
}

} // namespace stackchan::ui::detail
