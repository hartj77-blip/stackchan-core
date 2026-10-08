// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Luna: Windows XP's blue theme (title-bar gradient and frame colours as
// measured by XP.css). The face is the desktop: the taskbar along the bottom
// (start, the open thing, the tray clock for quick settings) and balloon
// tips. Start lives only there, as on XP; every app is a maximised window
// whose title bar carries the app's icon, Explorer's green Back and the red
// close box. Dashboards are Explorer task-pane panels and Task Manager;
// problems are Event Viewer; the player is Windows Media Player, the clock
// the Date and Time dialog, photos My Pictures.
// Text is crisp (1-bit) like XP without ClearType, sized for a 2" screen.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "skins.hpp"

namespace stackchan::ui::detail {

namespace {

constexpr int kW = 320, kH = 240;
constexpr int kBarH = 30;   // title bar (the start button is 78 x 30)
constexpr int kToolH = 26;  // toolbar / tab strip
constexpr int kStartW = 78;

const Rgb kBeige = hex(0xECE9D8), kText = hex(0x000000), kDim = hex(0x444444), kSel = hex(0x316AC5);
const Rgb kOk = hex(0x1A7F1A), kWarn = hex(0xB35C00), kCrit = hex(0xC81E1E);
const Rgb kTmGreen = hex(0x00FF00), kTmGrid = hex(0x008040);

const Stop kTitleStops[] = {{0, hex(0x0997FF)},    {0.08f, hex(0x0053EE)}, {0.4f, hex(0x0050EE)}, {0.88f, hex(0x0066FF)},
                            {0.95f, hex(0x005BFF)}, {0.96f, hex(0x003DD7)}, {1, hex(0x003DD7)}};

Rgb level_rgb(Level l)
{
    switch (l) {
    case Level::Ok: return kOk;
    case Level::Warn: return kWarn;
    case Level::Crit: return kCrit;
    default: return hex(0x555555);
    }
}

} // namespace

// XP's message icons: error, warning, information; ok gets a green check.
void luna_xp_icon(Canvas& cv, int cx, int cy, Level l)
{
    const std::uint16_t white = c565(cv, hex(0xFFFFFF));
    if (l == Level::Crit) {
        cv.fillSmoothCircle(cx, cy, 7, c565(cv, hex(0xD9351E)));
        cv.drawWideLine(cx - 3, cy - 3, cx + 3, cy + 3, 1.2f, white);
        cv.drawWideLine(cx + 3, cy - 3, cx - 3, cy + 3, 1.2f, white);
    } else if (l == Level::Warn) {
        cv.fillTriangle(cx, cy - 8, cx + 8, cy + 7, cx - 8, cy + 7, c565(cv, hex(0xF2C200)));
        cv.fillRect(cx - 1, cy - 3, 3, 6, c565(cv, hex(0x000000)));
        cv.fillRect(cx - 1, cy + 4, 3, 2, c565(cv, hex(0x000000)));
    } else if (l == Level::Ok) {
        cv.fillSmoothCircle(cx, cy, 7, c565(cv, hex(0x2E9E2E)));
        cv.drawWideLine(cx - 3, cy, cx - 1, cy + 3, 1.2f, white);
        cv.drawWideLine(cx - 1, cy + 3, cx + 4, cy - 3, 1.2f, white);
    } else {
        cv.fillSmoothCircle(cx, cy, 7, c565(cv, hex(0x2F6BD8)));
        cv.fillRect(cx - 1, cy - 1, 3, 6, white);
        cv.fillRect(cx - 1, cy - 4, 3, 2, white);
    }
}

namespace {

void xp_icon(Canvas& cv, int cx, int cy, Level l) { luna_xp_icon(cv, cx, cy, l); }

bool is_range(const char* a)
{
    return a != nullptr && (std::strcmp(a, "1h") == 0 || std::strcmp(a, "24h") == 0 || std::strcmp(a, "7d") == 0);
}

class LunaSkin final : public Skin {
public:
    ThemeId id() const override { return ThemeId::Luna; }
    int bar_h() const override { return kBarH; }
    int content_y() const override { return kBarH + 3; }
    Rect close_hit() const override { return {kW - 48, 0, 48, 44}; }
    Rect back_hit() const override { return back_; }
    Rect action_hit() const override { return action_; }
    Rgb face_fg() const override { return hex(0xFFFFFF); }
    Rgb face_bg() const override { return hex(0x004E98); }
    bool draws_battery() const override { return true; }

    Rgb ink(Ink i) const override
    {
        switch (i) {
        case Ink::Bg: return kBeige;
        case Ink::Surface: return hex(0xFFFFFF);
        case Ink::Surface2: return hex(0xD6DFF7);
        case Ink::Border: return hex(0x7F9DB9);
        case Ink::Text: return kText;
        case Ink::Dim: return kDim;
        case Ink::Accent: return kSel;
        case Ink::OnAccent: return hex(0xFFFFFF);
        case Ink::Ok: return kOk;
        case Ink::Warn: return kWarn;
        case Ink::Crit: return kCrit;
        case Ink::Unknown: return hex(0x555555);
        case Ink::Line0: return kTmGreen;
        case Ink::Line1: return hex(0xFFFF00);
        case Ink::Line2: return hex(0x00FFFF);
        case Ink::Line3: return hex(0xFF4040);
        }
        return kText;
    }

    const lgfx::IFont* font(Font f) const override
    {
        switch (f) {
        case Font::Title: return kLunaTitle;
        case Font::Body: return kLuna15;
        case Font::Small: return kLuna13;
        case Font::Bold: return kLunaB13;
        case Font::Number: return kLunaB24;
        }
        return kLuna15;
    }

    STACKCHAN_APP_OVERRIDES(luna)
    bool face(Canvas& cv, const FaceView& v) const override { return paperclip_face(cv, v); }

    // ---- widgets ----

    void background(Canvas& cv) const override { cv.fillScreen(c565(cv, kBeige)); }

    // The window's own icon, 20 px, at the left of its title bar.
    void window_icon(Canvas& cv, const char* icon, int x, int y) const
    {
        char name[40];
        std::snprintf(name, sizeof(name), "luna_icon_%s_s", icon != nullptr ? icon : "");
        if (icon != nullptr && blit(cv, name, x - 2, y - 2)) return;
        // No icon of its own: a little window.
        cv.fillRect(x + 1, y + 2, 17, 15, c565(cv, hex(0xFFFFFF)));
        cv.drawRect(x + 1, y + 2, 17, 15, c565(cv, hex(0x0A246A)));
        cv.fillRect(x + 2, y + 3, 15, 4, c565(cv, hex(0x2A63D8)));
    }

    // Explorer's Back: a green disc with a white arrow, and the word.
    void back_button(Canvas& cv, int x, int y, Rgb word) const
    {
        cv.fillSmoothCircle(x + 11, y + 12, 11, c565(cv, hex(0x1C6B1C)));
        cv.fillSmoothCircle(x + 11, y + 12, 10, c565(cv, hex(0x3BAA3B)));
        cv.fillTriangle(x + 4, y + 12, x + 12, y + 5, x + 12, y + 19, c565(cv, hex(0xFFFFFF)));
        cv.fillRect(x + 11, y + 10, 7, 5, c565(cv, hex(0xFFFFFF)));
        put(cv, kLunaB13, "Back", x + 26, y + 12, word);
    }

    // One title bar for every window, 30 px:
    //   [icon] [<- Back] Title ........ [action] [X]
    // The range tabs of a dashboard page get a toolbar row under it.
    void header(Canvas& cv, const HeaderSpec& h) const override
    {
        vgrad(cv, 0, 0, kW, kBarH, kTitleStops, 7);
        back_ = action_ = {};
        window_icon(cv, h.icon, 5, 5);
        int x = 30, right = kW - 6;
        if (h.close) {
            blit(cv, "luna_cap_close", kW - 26, 4);
            right = kW - 32;
        }
        if (h.back) {
            back_button(cv, x, 3, hex(0xFFFFFF));
            back_ = {x - 4, 0, 74, 44};
            x += 68;
        }
        const bool range = is_range(h.action);
        if (h.action != nullptr && !range) {
            cv.setFont(kLunaB13);
            const int tw = int(cv.textWidth(h.action)) + (h.action_level != Level::Unknown ? 30 : 16);
            const int bx = right - tw;
            button(cv, bx, 4, tw, 22, nullptr, false);
            int tx = bx + 8;
            if (h.action_level != Level::Unknown) {
                xp_icon(cv, tx + 4, 15, h.action_level);
                tx += 15;
            }
            put(cv, kLunaB13, h.action, tx, 15, kText);
            action_ = {bx - 4, 0, tw + 8, 44};
            right = bx - 4;
        }
        if (h.title != nullptr && h.title[0] != '\0' && right - x > 20) {
            cv.setClipRect(x, 0, right - x, kBarH);
            put(cv, kLunaTitle, h.title, x + 3, 16, hex(0x0F1089));
            put(cv, kLunaTitle, h.title, x + 2, 15, hex(0xFFFFFF));
            cv.clearClipRect();
        }
        if (range) {
            const int y = kBarH;
            cv.fillRect(0, y, kW, kToolH, c565(cv, kBeige));
            cv.drawFastHLine(0, y + kToolH - 1, kW, c565(cv, hex(0xACA899)));
            static const char* const kLabels[] = {"1 hour", "24 hours", "7 days"};
            const int sel = std::strcmp(h.action, "1h") == 0 ? 0 : std::strcmp(h.action, "24h") == 0 ? 1 : 2;
            tabs(cv, 6, y + 3, kLabels, 3, sel);
            action_ = {0, y - 4, kW, kToolH + 10};
        }
    }

    void tabs(Canvas& cv, int x, int y, const char* const* labels, int n, int sel) const
    {
        const int base = y + kToolH - 5;
        for (int i = 0; i < n; ++i) {
            cv.setFont(kLuna13);
            const int w = int(cv.textWidth(labels[i])) + 16;
            const int top = i == sel ? y - 1 : y + 1;
            cv.fillRect(x, top, w, base - top, c565(cv, hex(0x919B9C)));
            cv.fillRect(x + 1, top + 1, w - 2, base - top, c565(cv, i == sel ? hex(0xFCFCFE) : hex(0xF4F3EE)));
            if (i == sel) {
                cv.fillRect(x + 1, top, w - 2, 2, c565(cv, hex(0xE68B2C)));
                cv.drawFastHLine(x + 1, top + 2, w - 2, c565(cv, hex(0xFFC83C)));
            }
            put(cv, i == sel ? kLunaB13 : kLuna13, labels[i], x + w / 2, (top + base) / 2 + 1, kText,
                lgfx::textdatum_t::middle_center);
            x += w;
        }
    }

    void button(Canvas& cv, int x, int y, int w, int h, const char* label, bool primary) const override
    {
        static const Stop kStops[] = {{0, hex(0xFFFFFF)}, {0.85f, hex(0xECEBE6)}, {1, hex(0xD6D0C5)}};
        cv.fillSmoothRoundRect(x, y, w, h, 3, c565(cv, hex(0x003C74)));
        vgrad(cv, x + 1, y + 1, w - 2, h - 2, kStops, 3);
        if (primary) cv.drawRect(x + 1, y + 1, w - 2, h - 2, c565(cv, hex(0x6A93D6)));
        if (label != nullptr) put(cv, kLunaB13, label, x + w / 2, y + h / 2, kText, lgfx::textdatum_t::middle_center);
    }

    void toggle(Canvas& cv, int x, int y, bool on) const override
    {
        blit(cv, on ? "luna_check_on" : "luna_check_off", x + 40, y + 9);
    }

    void slider(Canvas& cv, int x, int y, int w, int h, float frac, const char* label) const override
    {
        frac = std::clamp(frac, 0.0f, 1.0f);
        const int tw = label != nullptr && label[0] != '\0' ? w - 48 : w;
        const int cy = y + h / 2 - 3;
        cv.fillRect(x, cy, tw, 2, c565(cv, hex(0x9D9C99)));
        cv.drawFastHLine(x, cy + 2, tw, c565(cv, hex(0xFFFFFF)));
        for (int k = 0; k <= 10; ++k) cv.drawFastVLine(x + k * (tw - 1) / 10, cy + 10, 3, c565(cv, hex(0xA0A0A0)));
        const int tx = x + int(frac * (tw - 11));
        static const Stop kThumb[] = {{0, hex(0xFFFFFF)}, {0.7f, hex(0xF2F2EE)}, {1, hex(0x21A121)}};
        cv.fillSmoothRoundRect(tx, cy - 8, 11, 15, 2, c565(cv, hex(0x1C5180)));
        vgrad(cv, tx + 1, cy - 7, 9, 13, kThumb, 3);
        cv.fillTriangle(tx, cy + 6, tx + 10, cy + 6, tx + 5, cy + 10, c565(cv, hex(0x1C5180)));
        cv.fillTriangle(tx + 1, cy + 6, tx + 9, cy + 6, tx + 5, cy + 9, c565(cv, hex(0x21A121)));
        if (tw != w) put(cv, kLunaB13, label, x + w, y + h / 2, kText, lgfx::textdatum_t::middle_right);
    }

    // Option buttons, XP's choice control.
    void segmented(Canvas& cv, int x, int y, int w, int h, const char* const* labels, int n, int sel) const override
    {
        const int seg = w / std::max(1, n);
        for (int i = 0; i < n; ++i) {
            const int sx = x + i * seg;
            blit(cv, i == sel ? "luna_radio_on" : "luna_radio_off", sx + 2, y + h / 2 - 6);
            put(cv, i == sel ? kLunaB13 : kLuna13, labels[i], sx + 19, y + h / 2, kText);
        }
    }

    void row(Canvas& cv, int x, int y, int w, int h, int /*index*/) const override
    {
        cv.fillRect(x, y, w, h, c565(cv, hex(0xFFFFFF)));
        cv.drawRect(x, y, w, h, c565(cv, hex(0x7F9DB9)));
    }

    void card(Canvas& cv, int x, int y, int w, int h, Level l) const override
    {
        Rgb body = hex(0xD6DFF7);
        if (l == Level::Warn) body = hex(0xFBE7C6);
        else if (l == Level::Crit) body = hex(0xF7D2CC);
        cv.fillSmoothRoundRect(x, y, w, h, 3, c565(cv, hex(0xFFFFFF)));
        cv.fillRect(x + 1, y + 1, w - 2, h - 2, c565(cv, body));
    }

    void status_dot(Canvas& cv, int cx, int cy, Level l) const override { xp_icon(cv, cx, cy, l); }

    void message(Canvas& cv, const char* t) const override
    {
        put(cv, kLuna15, t, kW / 2, (kBarH + kH) / 2, kText, lgfx::textdatum_t::middle_center);
    }

    // ---- shared pieces ----

    void tm_graph(Canvas& cv, const std::vector<float>& v, float lo, float hi, int x, int y, int w, int h) const
    {
        cv.fillRect(x, y, w, h, c565(cv, hex(0x000000)));
        for (int gx = x; gx < x + w; gx += 12) cv.drawFastVLine(gx, y, h, c565(cv, kTmGrid));
        for (int gy = y + h - 1; gy > y; gy -= 12) cv.drawFastHLine(x, gy, w, c565(cv, kTmGrid));
        plot(cv, v, lo, hi, x + 1, y + 1, w - 2, h - 2, kTmGreen, kTmGreen, false, 1);
    }

    void groupbox(Canvas& cv, int x, int y, int w, int h, const char* label) const
    {
        cv.drawRoundRect(x, y + 7, w, h - 7, 3, c565(cv, hex(0xD0D0BF)));
        cv.setFont(kLunaB13);
        cv.fillRect(x + 6, y, int(cv.textWidth(label)) + 6, 14, c565(cv, hex(0xFCFCFE)));
        put(cv, kLunaB13, label, x + 9, y + 7, hex(0x0046D5));
    }

    void status_bar(Canvas& cv, const std::string& msg, Level l) const
    {
        const int y = kH - 22;
        cv.fillRect(0, y, kW, 22, c565(cv, kBeige));
        cv.drawFastHLine(0, y, kW, c565(cv, hex(0xFFFFFF)));
        cv.fillRect(2, y + 3, kW - 4, 17, c565(cv, kBeige));
        cv.drawFastHLine(2, y + 3, kW - 4, c565(cv, hex(0xACA899)));
        cv.drawFastVLine(2, y + 3, 17, c565(cv, hex(0xACA899)));
        xp_icon(cv, 13, y + 11, l);
        cv.setFont(kLuna13);
        put(cv, kLuna13, fit(cv, msg, kW - 34).c_str(), 26, y + 11, kText);
    }

    // ---- the dashboards ----

    void overview(Canvas& cv, const OverviewView& v, const HeaderSpec& h, OverviewHits& hits) const override
    {
        background(cv);
        header(cv, h);
        hits.action = action_;
        if (!v.have) {
            message(cv, v.waiting);
            return;
        }
        static const Stop kPane[] = {{0, hex(0x7BA2E7)}, {1, hex(0x6375D6)}};
        const int top = kBarH, bottom = kH - 22;
        vgrad(cv, 0, top, kW, bottom - top, kPane, 2);
        constexpr int pw = 100;
        const int ph = (bottom - top - 7) / 2;
        for (std::size_t i = 0; i < v.tiles.size() && i < 6; ++i) {
            const TileView& t = v.tiles[i];
            const int x = 5 + int(i % 3) * (pw + 5), y = top + 3 + int(i / 3) * (ph + 2);
            hits.tiles[i] = {x, y, pw, ph};
            const std::string title = t.key == "cpu" ? "CPU" : t.key == "temp" ? "Temp" : t.key == "mem" ? "Memory"
                                    : t.key == "net" ? "Network" : t.key == "disk" ? "Disk" : t.key == "media" ? "Media" : t.label;
            static const Stop kHead[] = {{0, hex(0xFFFFFF)}, {1, hex(0xC6D3F7)}};
            cv.fillSmoothRoundRect(x, y, pw, 8, 3, c565(cv, hex(0xFFFFFF)));
            hgrad(cv, x, y + 2, pw, 17, kHead, 2);
            put(cv, kLunaB13, title.c_str(), x + 6, y + 11, hex(0x215DC6));
            const bool alarm = t.level == Level::Warn || t.level == Level::Crit;
            if (alarm) xp_icon(cv, x + pw - 11, y + 10, t.level);
            const int by = y + 19;
            cv.fillRect(x, by, pw, ph - 19, c565(cv, hex(0xD6DFF7)));
            cv.drawRect(x, by, pw, ph - 19, c565(cv, hex(0xFFFFFF)));
            const Rgb vc = alarm ? level_rgb(t.level) : kText;
            put(cv, kLunaB24, t.value.c_str(), x + 6, by + 14, vc);
            cv.setFont(kLunaB24);
            const int vw = cv.textWidth(t.value.c_str());
            put(cv, kLuna13, t.unit.c_str(), x + 9 + vw, by + 17, kDim);
            const int gy = by + 30, gh = ph - 19 - 34;
            if (t.key == "media" && !v.services.empty()) {
                for (std::size_t k = 0; k < v.services.size() && k < 2; ++k) {
                    const int ry = gy + 6 + int(k) * 15;
                    if (v.services[k].level == Level::Ok) blit(cv, "luna_check_on", x + 6, ry - 6);
                    else xp_icon(cv, x + 12, ry, v.services[k].level);
                    cv.setFont(kLuna13);
                    put(cv, kLuna13, fit(cv, v.services[k].label, pw - 30).c_str(), x + 24, ry, kText);
                }
            } else if (t.bar >= 0) {
                const int bx = x + 6, bw = pw - 12;
                cv.fillSmoothRoundRect(bx, gy + 2, bw, 14, 3, c565(cv, hex(0x686868)));
                cv.fillSmoothRoundRect(bx + 1, gy + 3, bw - 2, 12, 2, c565(cv, hex(0xFFFFFF)));
                static const Stop kBlock[] = {{0, hex(0xB9F0B9)}, {0.45f, hex(0x3CC43C)}, {1, hex(0x1E9E1E)}};
                const int blocks = int((bw - 6) * std::clamp(t.bar, 0.0f, 1.0f)) / 9;
                for (int k = 0; k < blocks; ++k) vgrad(cv, bx + 3 + k * 9, gy + 5, 7, 8, kBlock, 3);
            } else {
                tm_graph(cv, t.spark.v, t.spark.lo, t.spark.hi, x + 5, gy, pw - 10, gh);
            }
        }
        hits.problems = {0, kH - 26, kW, 26};
        std::string msg;
        for (const auto& p : v.problems) msg += (msg.empty() ? "" : "  |  ") + p;
        if (msg.empty()) msg = v.failed ? "Can't reach the desk" : "Nothing wrong";
        status_bar(cv, msg, v.problems.empty() ? (v.failed ? Level::Warn : Level::Ok) : v.level);
    }

    void page(Canvas& cv, const PageView& v, const HeaderSpec& h, PageHits& hits) const override
    {
        background(cv);
        const bool list_only = v.have && v.graphs.empty();
        const std::string title = list_only ? "Event Viewer" : v.title;
        HeaderSpec hs = h;
        hs.title = title.c_str();
        header(cv, hs);
        const int top = kBarH + (is_range(h.action) ? kToolH : 0);
        if (!v.have) {
            message(cv, v.waiting);
            return;
        }
        if (list_only) {
            event_list(cv, v, top, hits);
            return;
        }
        cv.fillRect(4, top + 2, kW - 8, kH - 22 - top - 4, c565(cv, hex(0xFCFCFE)));
        cv.drawRect(4, top + 2, kW - 8, kH - 22 - top - 4, c565(cv, hex(0x919B9C)));
        const GraphView& g = v.graphs[0];
        const float last = g.lines.empty() ? NAN : last_value(g.lines[0].v);
        const bool two = v.graphs.size() > 1;
        const int gh = two ? 70 : 100;
        const int y0 = top + 5;
        // Usage meter (LED bars) + history, Task Manager style.
        groupbox(cv, 10, y0, 76, gh, "Now");
        cv.fillRect(18, y0 + 18, 60, gh - 22, c565(cv, hex(0x000000)));
        const float f = g.hi > g.lo && !std::isnan(last) ? std::clamp((last - g.lo) / (g.hi - g.lo), 0.0f, 1.0f) : 0;
        const int bars = (gh - 40) / 4;
        const int lit = int(std::lround(f * bars));
        for (int k = 0; k < bars; ++k) {
            const int yy = y0 + gh - 24 - k * 4;
            const std::uint16_t c = c565(cv, k < lit ? kTmGreen : hex(0x005A00));
            cv.fillRect(26, yy, 20, 3, c);
            cv.fillRect(50, yy, 20, 3, c);
        }
        const std::string lv = fmt_value(last) + (g.unit.empty() ? "" : " " + g.unit);
        put(cv, kLunaB13, lv.c_str(), 48, y0 + gh - 12, kTmGreen, lgfx::textdatum_t::middle_center);
        groupbox(cv, 92, y0, kW - 102, gh, (g.label + " history").c_str());
        tm_graph(cv, g.lines.empty() ? std::vector<float>{} : g.lines[0].v, g.lo, g.hi, 100, y0 + 18, kW - 118, gh - 23);
        int y = y0 + gh + 3;
        if (two) {
            const GraphView& g2 = v.graphs[1];
            const std::string cap = g2.label + (g2.unit.empty() ? "" : " (" + g2.unit + ")") + "  " +
                                    fmt_value(g2.lines.empty() ? NAN : last_value(g2.lines[0].v));
            groupbox(cv, 10, y, kW - 20, 46, cap.c_str());
            tm_graph(cv, g2.lines.empty() ? std::vector<float>{} : g2.lines[0].v, g2.lo, g2.hi, 18, y + 17, kW - 36, 24);
            y += 49;
        }
        // Totals: as many rows as fit.
        const int room = (kH - 24 - y - 18) / 17;
        const int rows = std::max(0, std::min(int(v.rows.size()), room));
        if (rows > 0) {
            groupbox(cv, 10, y, kW - 20, 18 + rows * 17, "Totals");
            for (int i = 0; i < rows; ++i) {
                const RowView& r = v.rows[std::size_t(i)];
                const int ry = y + 22 + i * 17;
                cv.setFont(kLuna13);
                put(cv, kLuna13, fit(cv, r.label, 150).c_str(), 20, ry, kDim);
                cv.setFont(kLunaB13);
                put(cv, kLunaB13, fit(cv, r.value, 140).c_str(), kW - 20, ry,
                    r.level == Level::Warn || r.level == Level::Crit ? level_rgb(r.level) : kText, lgfx::textdatum_t::middle_right);
            }
        }
        status_bar(cv, g.label + ": " + lv + (v.rows.empty() ? "" : "   " + v.rows[0].label + ": " + v.rows[0].value),
                   v.failed ? Level::Warn : Level::Unknown);
    }

    // Problems as an Event Viewer list: Type / Item / Time.
    void event_list(Canvas& cv, const PageView& v, int top, PageHits& hits) const
    {
        cv.fillRect(0, top, kW, kH - top, c565(cv, hex(0xFFFFFF)));
        static const Stop kHead[] = {{0, hex(0xFFFFFF)}, {0.8f, hex(0xEBEADB)}, {1, hex(0xD6D2C2)}};
        vgrad(cv, 0, top, kW, 20, kHead, 3);
        cv.drawFastHLine(0, top + 19, kW, c565(cv, hex(0xE2A548)));
        const int cols[] = {4, 100, 268};
        const char* names[] = {"Type", "Item", "Time"};
        for (int i = 0; i < 3; ++i) {
            if (i > 0) cv.drawFastVLine(cols[i] - 4, top + 3, 14, c565(cv, hex(0xC7C5B2)));
            put(cv, kLunaB13, names[i], cols[i] + 2, top + 10, kText);
        }
        int y = top + 21;
        constexpr int kRowH = 21;
        for (std::size_t i = 0; i < v.rows.size() && y + kRowH <= kH; ++i) {
            const RowView& r = v.rows[i];
            if (r.level == Level::Section) continue; // one log, newest first
            hits.set(i, {0, y, kW, kRowH});
            const char* word = r.value == "known" ? "Known"
                               : r.level == Level::Crit ? "Error" : r.level == Level::Warn ? "Warning" : "Info";
            xp_icon(cv, 13, y + 10, r.level == Level::Ok ? Level::Unknown : r.level);
            put(cv, kLuna13, word, 26, y + 10, kText);
            std::string label = r.label, when = "now";
            static const char* const kDays[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
            for (const char* d : kDays) {
                if (label.size() > 10 && label.compare(0, 3, d) == 0) {
                    when = label.substr(4, 5);
                    label = label.substr(10);
                }
            }
            cv.setFont(kLuna13);
            put(cv, kLuna13, fit(cv, label, cols[2] - cols[1] - 10).c_str(), cols[1] + 2, y + 10, kText);
            put(cv, kLuna13, when.c_str(), cols[2] + 2, y + 10, kText);
            cv.drawFastHLine(0, y + kRowH - 1, kW, c565(cv, hex(0xEFEFEF)));
            y += kRowH;
        }
        if (v.failed) put(cv, kLuna13, "(old)", kW - 8, top + 10, kWarn, lgfx::textdatum_t::middle_right);
    }

    // ---- the taskbar (face and start menu) ----

    // start (pressed while the menu is open), the stats button, the tray.
    void taskbar(Canvas& cv, const HudView* v, bool menu_open, HudHits* hits) const
    {
        const int y = kH - 30;
        static const Stop kBar[] = {{0, hex(0x3F8CF3)}, {0.08f, hex(0x2A6FE7)}, {0.5f, hex(0x245EDC)}, {0.92f, hex(0x1D50C5)}, {1, hex(0x1941A5)}};
        vgrad(cv, 0, y, kW, 30, kBar, 5);
        blit(cv, "luna_start", 0, y);
        if (menu_open) cv.drawRoundRect(1, y + 1, kStartW - 4, 28, 12, c565(cv, hex(0x1F5C1F))); // pressed
        if (hits != nullptr) hits->start = {0, y - 8, kStartW + 4, 38};
        if (v != nullptr && v->stats && hits != nullptr) {
            static const Stop kBtn[] = {{0, hex(0x3C7AE8)}, {1, hex(0x2257C9)}};
            cv.fillSmoothRoundRect(82, y + 3, 136, 24, 3, c565(cv, hex(0x1B48B8)));
            vgrad(cv, 83, y + 4, 134, 22, kBtn, 2);
            xp_icon(cv, 94, y + 15, v->desk_ok ? v->level : Level::Unknown);
            char s[48];
            if (v->desk_ok) std::snprintf(s, sizeof(s), "%d%%  %d\xC2\xB0  %d%%", v->cpu, v->temp, v->disk);
            else std::snprintf(s, sizeof(s), "Desk offline");
            put(cv, kLunaB13, s, 106, y + 15, hex(0xFFFFFF));
            hits->strip = {80, y - 8, 140, 38};
        } else if (v != nullptr && !v->line.empty() && hits != nullptr) {
            static const Stop kBtn[] = {{0, hex(0x3C7AE8)}, {1, hex(0x2257C9)}};
            cv.fillSmoothRoundRect(82, y + 3, 136, 24, 3, c565(cv, hex(0x1B48B8)));
            vgrad(cv, 83, y + 4, 134, 22, kBtn, 2);
            const bool glyph = v->line_icon != HudView::LineIcon::None;
            if (glyph) line_glyph(cv, v->line_icon, 96, y + 15, hex(0xFFFFFF));
            cv.setFont(kLunaB13);
            const int tx = glyph ? 108 : 92;
            put(cv, kLunaB13, fit(cv, v->line, 212 - tx).c_str(), tx, y + 15, hex(0xFFFFFF));
            hits->strip = {80, y - 8, 140, 38};
        }
        static const Stop kTray[] = {{0, hex(0x18BBFF)}, {0.1f, hex(0x0F9DF3)}, {1, hex(0x0B78D7)}};
        constexpr int kTrayX = 222; // the tray: the gear (quick settings), mic, battery, clock
        vgrad(cv, kTrayX, y, kW - kTrayX, 30, kTray, 3);
        cv.drawFastVLine(kTrayX, y, 30, c565(cv, hex(0x1042AF)));
        cv.drawFastVLine(kTrayX + 1, y, 30, c565(cv, hex(0x3FC0FF)));
        const std::uint16_t white = c565(cv, hex(0xFFFFFF));
        glyph(cv, Glyph::Gear, kTrayX + 14, y + 15, 14, hex(0xFFFFFF), hex(0x0F9DF3));
        const bool listening = v != nullptr && v->listening;
        cv.fillSmoothRoundRect(248, y + 9, 6, 10, 3, listening ? c565(cv, hex(0xFFE36E)) : white);
        cv.fillRect(250, y + 19, 2, 3, white);
        if (v != nullptr && v->battery >= 0) {
            cv.drawRect(258, y + 10, 13, 9, white);
            cv.fillRect(271, y + 12, 2, 5, white);
            cv.fillRect(260, y + 12, std::max(1, 9 * std::clamp(v->battery, 0, 100) / 100), 5,
                        c565(cv, v->battery < 20 ? hex(0xFF6B5B) : hex(0x7CFC7C)));
        }
        if (v != nullptr && v->clock[0] != '\0') put(cv, kLunaB13, v->clock, 297, y + 15, hex(0xFFFFFF), lgfx::textdatum_t::middle_center);
        if (hits != nullptr) hits->quick = {kTrayX, y - 14, kW - kTrayX, 44};
    }

    // ---- launcher: the start menu over the hillside desktop ----

    void launcher(Canvas& cv, const std::vector<AppView>& apps, const std::vector<PlaceView>& places, int page,
                  LauncherHits& hits) const override
    {
        constexpr int kPerPage = 5;
        if (!blit(cv, "luna_desktop", 0, 0)) cv.fillScreen(c565(cv, hex(0x3A6EA5)));
        taskbar(cv, nullptr, true, nullptr);
        constexpr int mx = 0, my = 0, mw = 240;
        const int mh = kH - 30 - my;
        cv.fillSmoothRoundRect(mx, my, mw, mh + 6, 6, c565(cv, hex(0x0A3FB8)));
        static const Stop kHead[] = {{0, hex(0x3C86F5)}, {0.15f, hex(0x1C66E1)}, {1, hex(0x0F4BC7)}};
        vgrad(cv, mx + 2, my + 3, mw - 4, 36, kHead, 3);
        cv.fillSmoothRoundRect(mx + 6, my + 5, 32, 32, 3, c565(cv, hex(0xFFFFFF)));
        cv.fillRect(mx + 8, my + 7, 28, 28, c565(cv, hex(0x1A1A1A)));
        cv.fillRect(mx + 13, my + 16, 4, 4, c565(cv, hex(0xFFFFFF)));
        cv.fillRect(mx + 27, my + 16, 4, 4, c565(cv, hex(0xFFFFFF)));
        cv.fillRect(mx + 15, my + 27, 14, 2, c565(cv, hex(0xFFFFFF)));
        put(cv, kLunaTitle, product_title(), mx + 47, my + 22, hex(0x0B2A7A));
        put(cv, kLunaTitle, product_title(), mx + 46, my + 21, hex(0xFFFFFF));
        static const Stop kRule[] = {{0, hex(0x0F4BC7)}, {0.5f, hex(0xF8A040)}, {1, hex(0x0F4BC7)}};
        hgrad(cv, mx + 1, my + 39, mw - 2, 2, kRule, 3);
        // Left column: the apps.
        const int lx = mx + 2, ly = my + 41, lw = 138, body_h = mh - 41 - 28;
        cv.fillRect(lx, ly, lw, body_h, c565(cv, hex(0xFFFFFF)));
        hits.per_page = kPerPage;
        hits.first = page * kPerPage;
        hits.count = 0;
        const int n = std::min(kPerPage, int(apps.size()) - page * kPerPage);
        const int rh = body_h / kPerPage;
        for (int i = 0; i < n; ++i) {
            const AppView& a = apps[std::size_t(page * kPerPage + i)];
            const int y = ly + i * rh;
            char name[32];
            std::snprintf(name, sizeof(name), "luna_icon_%s_s", a.icon);
            blit(cv, name, lx + 4, y + (rh - 26) / 2);
            put(cv, kLunaB13, a.label, lx + 30, y + rh / 2 - 7, kText);
            const std::string sub = !a.status.empty() ? a.status : std::string(a.subtitle);
            cv.setFont(kLuna13);
            put(cv, kLuna13, fit(cv, sub, lw - 34).c_str(), lx + 30, y + rh / 2 + 8, hex(0x666666));
            hits.apps[hits.count++] = {lx, y, lw, rh};
        }
        // Right column: places (they work: tap one).
        const int rx = lx + lw, rw = mw - 4 - lw;
        cv.fillRect(rx, ly, rw, body_h, c565(cv, hex(0xD3E5FA)));
        cv.drawFastVLine(rx, ly, body_h, c565(cv, hex(0x95BDEE)));
        hits.place_count = 0;
        const int np = std::min(3, int(places.size()));
        const int ph = body_h / 3; // three slots, from the top, however many there are
        for (int i = 0; i < np; ++i) {
            const PlaceView& p = places[std::size_t(i)];
            const int y = ly + i * ph;
            char icon[32];
            std::snprintf(icon, sizeof(icon), "luna_icon_%s_s", p.icon);
            blit(cv, icon, rx + 3, y + (ph - 26) / 2);
            cv.setFont(kLunaB13);
            put(cv, kLunaB13, fit(cv, p.label, rw - 30).c_str(), rx + 26, y + ph / 2, hex(0x0A246A));
            hits.places[i] = {rx, y, rw, ph};
            hits.place_ids[i] = p.id;
            ++hits.place_count;
        }
        // The pressed start button closes the menu again.
        hits.places[hits.place_count] = {0, kH - 34, kStartW + 6, 34};
        hits.place_ids[hits.place_count++] = "face";
        // Footer: Log Off goes back to the face.
        const int fy = my + mh - 28;
        static const Stop kFoot[] = {{0, hex(0x3C86F5)}, {1, hex(0x0F4BC7)}};
        vgrad(cv, mx + 2, fy, mw - 4, 28, kFoot, 2);
        cv.fillSmoothRoundRect(mx + 128, fy + 5, 18, 18, 3, c565(cv, hex(0xE8A33A)));
        cv.fillRect(mx + 135, fy + 8, 4, 12, c565(cv, hex(0xFFFFFF)));
        put(cv, kLunaB13, "Log Off", mx + 152, fy + 14, hex(0xFFFFFF));
        hits.close = {mx + 118, fy - 4, mw - 118, 36};
        const int pages = apps.empty() ? 1 : (int(apps.size()) + kPerPage - 1) / kPerPage;
        if (pages > 1) {
            char p[24];
            std::snprintf(p, sizeof(p), "%d / %d", page + 1, pages);
            put(cv, kLuna13, p, mx + 10, fy + 16, hex(0xFFFFFF));
        }
    }

    // ---- HUD over the face: the taskbar and balloon tips ----

    void hud(Canvas& cv, const HudView& v, HudHits& hits) const override
    {
        hits = {};
        if (!v.balloon) {
            cv.begin_group(0, kH - 30, kW, 30);
            taskbar(cv, &v, false, &hits);
            cv.end_group();
        }
        // A balloon from the tray: admin rights, the boot hint, or the
        // assistant while it's doing something (not the idle "pat to talk").
        char title[32] = "", body[64] = "";
        if (v.admin_left > 0) {
            std::snprintf(title, sizeof(title), "Administrator");
            std::snprintf(body, sizeof(body), "%d:%02d left  %.12s. Tap to end.", v.admin_left / 60, v.admin_left % 60,
                          v.admin_name.c_str());
        } else if (v.boot_hint) {
            std::snprintf(title, sizeof(title), "%s", product_title());
            std::snprintf(body, sizeof(body), "%s", kFaceHint);
        } else if (v.status != nullptr && std::strcmp(v.status, "PAT TO TALK") != 0) {
            std::snprintf(title, sizeof(title), "%s", product_title());
            std::string s(v.status);
            for (std::size_t i = 1; i < s.size(); ++i) s[i] = char(std::tolower(static_cast<unsigned char>(s[i])));
            std::snprintf(body, sizeof(body), "%s", s.c_str());
        }
        if (title[0] == '\0' || v.balloon) return;
        cv.setFont(kLuna13);
        const int bw = std::max(150, int(cv.textWidth(body)) + 26), bh = 44;
        const int bx = kW - bw - 6, by = kH - 30 - bh - 14;
        cv.begin_group(bx, by, bw, bh + 14);
        cv.fillSmoothRoundRect(bx, by, bw, bh, 7, c565(cv, hex(0x000000)));
        cv.fillSmoothRoundRect(bx + 1, by + 1, bw - 2, bh - 2, 6, c565(cv, hex(0xFFFFE1)));
        const int tx = kW - 44;
        cv.fillTriangle(tx - 8, by + bh - 1, tx + 6, by + bh - 1, tx + 10, by + bh + 12, c565(cv, hex(0x000000)));
        cv.fillTriangle(tx - 6, by + bh - 2, tx + 5, by + bh - 2, tx + 8, by + bh + 9, c565(cv, hex(0xFFFFE1)));
        if (v.admin_left > 0) hits.admin = {bx, by, bw, bh};
        xp_icon(cv, bx + 14, by + 13, v.admin_left > 0 ? Level::Warn : Level::Unknown);
        put(cv, kLunaB13, title, bx + 27, by + 13, kText);
        put(cv, kLuna13, body, bx + 10, by + 31, kText);
        cv.end_group();
    }

private:
    mutable Rect back_, action_;
};

} // namespace

const Skin& luna_skin()
{
    static const LunaSkin s;
    return s;
}

} // namespace stackchan::ui::detail
