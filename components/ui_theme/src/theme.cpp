// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>

#include "skins.hpp"
#include "ui_theme/art.hpp"

namespace stackchan::ui {

namespace {
std::atomic<std::uint8_t> g_theme{static_cast<std::uint8_t>(ThemeId::Default)};
std::atomic<bool> g_dark{false};
std::atomic<int> g_force_dark{-1};
const char* g_title = "Stack-chan";
const char* g_host = "stackchan";
std::atomic<std::uint32_t> g_version{1};
} // namespace

const char* theme_name(ThemeId id)
{
    switch (id) {
    case ThemeId::Default: return "Default";
    case ThemeId::Aqua: return "Mac";
    case ThemeId::Luna: return "WinXP";
    case ThemeId::Terminal: return "Terminal";
    }
    return "Default";
}

Level level_of(const std::string& s)
{
    if (s == "ok") return Level::Ok;
    if (s == "warn") return Level::Warn;
    if (s == "crit") return Level::Crit;
    if (s == "section") return Level::Section;
    return Level::Unknown;
}

Rgb mix(Rgb a, Rgb b, float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return {static_cast<std::uint8_t>(a.r + (b.r - a.r) * t), static_cast<std::uint8_t>(a.g + (b.g - a.g) * t),
            static_cast<std::uint8_t>(a.b + (b.b - a.b) * t)};
}

std::uint16_t c565(Canvas& cv, Rgb c, float k)
{
    return cv.color565(static_cast<std::uint8_t>(std::min(255.0f, c.r * k)),
                       static_cast<std::uint8_t>(std::min(255.0f, c.g * k)),
                       static_cast<std::uint8_t>(std::min(255.0f, c.b * k)));
}

const Skin& skin()
{
    switch (static_cast<ThemeId>(g_theme.load(std::memory_order_relaxed))) {
    case ThemeId::Aqua: return detail::aqua_skin(g_dark.load(std::memory_order_relaxed));
    case ThemeId::Luna: return detail::luna_skin();
    case ThemeId::Terminal: return detail::terminal_skin();
    default: return detail::default_skin();
    }
}

ThemeId theme()
{
    return static_cast<ThemeId>(g_theme.load(std::memory_order_relaxed));
}

void set_theme(ThemeId id)
{
    if (static_cast<int>(id) >= kThemeCount) id = ThemeId::Default;
    if (g_theme.exchange(static_cast<std::uint8_t>(id)) != static_cast<std::uint8_t>(id)) g_version.fetch_add(1);
}

void set_product(const char* title, const char* host)
{
    if (title != nullptr && title[0] != '\0') g_title = title;
    if (host != nullptr && host[0] != '\0') g_host = host;
}

const char* product_title()
{
    return g_title;
}

const char* product_host()
{
    return g_host;
}

void set_dark(bool d)
{
    if (g_force_dark.load() >= 0) d = g_force_dark.load() != 0;
    if (g_dark.exchange(d) != d && theme() == ThemeId::Aqua) g_version.fetch_add(1);
}

void force_dark(int d)
{
    g_force_dark.store(d < 0 ? -1 : d != 0);
    if (d >= 0) set_dark(d != 0);
}

bool dark()
{
    return g_dark.load(std::memory_order_relaxed);
}

std::uint32_t version()
{
    return g_version.load(std::memory_order_relaxed);
}


// ---- Skin defaults ----------------------------------------------------------

namespace detail {

// Written by header() on the render task, read by the touch loop; a torn
// read costs at most one tap on the previous layout.
HeaderHits& header_hits()
{
    static HeaderHits h;
    return h;
}

Rect finger(Rect r)
{
    if (r.w <= 0) return {};
    const int w = std::max(44, r.w), h = std::max(44, r.h);
    int x = r.x - (w - r.w) / 2, y = r.y - (h - r.h) / 2;
    x = std::clamp(x, 0, 320 - w);
    y = std::clamp(y, 0, 240 - h);
    return {x, y, w, h};
}

} // namespace detail

void forget_header()
{
    detail::header_hits() = {};
}

Rect Skin::close_hit() const { return detail::header_hits().close; }
Rect Skin::back_hit() const { return detail::header_hits().back; }
Rect Skin::action_hit() const { return detail::header_hits().action; }

void Skin::message(Canvas& cv, const char* t) const
{
    detail::put(cv, font(Font::Body), t, 160, (content_y() + 240) / 2, ink(Ink::Dim), lgfx::textdatum_t::middle_center);
}

namespace detail {

void put(Canvas& cv, const lgfx::IFont* f, const char* s, int x, int y, Rgb c, lgfx::textdatum_t datum)
{
    cv.setFont(f);
    cv.setTextSize(1);
    cv.setTextDatum(datum);
    cv.setTextColor(c565(cv, c));
    cv.drawString(s, x, y);
}

void line_glyph(Canvas& cv, HudView::LineIcon icon, int cx, int cy, Rgb c)
{
    const std::uint16_t col = cv.color565(c.r, c.g, c.b);
    if (icon == HudView::LineIcon::Paused) {
        cv.fillRect(cx - 5, cy - 6, 4, 12, col);
        cv.fillRect(cx + 1, cy - 6, 4, 12, col);
    } else if (icon == HudView::LineIcon::Playing) { // a quaver
        cv.fillCircle(cx - 2, cy + 4, 4, col);
        cv.fillRect(cx + 1, cy - 8, 2, 12, col);
        cv.fillTriangle(cx + 1, cy - 8, cx + 7, cy - 4, cx + 1, cy - 3, col);
    }
}

} // namespace detail

// ---- text with symbols ----------------------------------------------------------

namespace {

enum class Sym { None, Degree, Down, Up };

Sym glyph_at(const std::string& s, std::size_t i, std::size_t& len)
{
    if (s.compare(i, 2, "\xC2\xB0") == 0) return len = 2, Sym::Degree;
    if (s.compare(i, 3, "\xE2\x86\x93") == 0) return len = 3, Sym::Down;
    if (s.compare(i, 3, "\xE2\x86\x91") == 0) return len = 3, Sym::Up;
    return len = 1, Sym::None;
}

constexpr int kGlyphW = 8;

template <typename F>
void split(const std::string& s, F run)
{
    std::size_t start = 0;
    for (std::size_t i = 0; i < s.size();) {
        std::size_t len;
        const Sym g = glyph_at(s, i, len);
        if (g != Sym::None) {
            run(s.substr(start, i - start), g);
            start = i + len;
        }
        i += len;
    }
    run(s.substr(start), Sym::None);
}

} // namespace

int text_w(Canvas& cv, const std::string& s)
{
    if (skin().has_symbols()) return cv.textWidth(s.c_str());
    int w = 0;
    split(s, [&](const std::string& part, Sym g) { w += cv.textWidth(part.c_str()) + (g == Sym::None ? 0 : kGlyphW); });
    return w;
}

int text(Canvas& cv, const std::string& s, int x, int y, Rgb colour)
{
    const std::uint16_t c = c565(cv, colour);
    cv.setTextDatum(lgfx::textdatum_t::middle_left);
    cv.setTextColor(c);
    if (skin().has_symbols()) {
        cv.drawString(s.c_str(), x, y);
        return cv.textWidth(s.c_str());
    }
    const int x0 = x;
    split(s, [&](const std::string& part, Sym g) {
        cv.drawString(part.c_str(), x, y);
        x += cv.textWidth(part.c_str());
        if (g == Sym::Degree) cv.drawRoundRect(x + 1, y - 6, 5, 5, 2, c);
        if (g == Sym::Down) cv.fillTriangle(x + 1, y - 3, x + 7, y - 3, x + 4, y + 3, c);
        if (g == Sym::Up) cv.fillTriangle(x + 1, y + 3, x + 7, y + 3, x + 4, y - 3, c);
        if (g != Sym::None) x += kGlyphW;
    });
    return x - x0;
}

std::string fit(Canvas& cv, std::string s, int w)
{
    if (text_w(cv, s) <= w) return s;
    while (s.size() > 1 && text_w(cv, s + "..") > w) {
        s.pop_back();
        while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back(); // whole UTF-8 chars
        if (!s.empty() && static_cast<unsigned char>(s.back()) >= 0xC0) s.pop_back();
    }
    return s + "..";
}

// ---- art ------------------------------------------------------------------------

bool blit(Canvas& cv, const char* name, int x, int y)
{
    const art::Image* im = art::find(name);
    if (im == nullptr) return false;
    if (im->jpeg) return cv.drawJpg(im->data, im->size, x, y);
    cv.pushAlphaImage(x, y, im->w, im->h, im->data);
    return true;
}

bool blit3(Canvas& cv, const char* name, int x, int y, int w)
{
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%s_l", name);
    const art::Image* l = art::find(buf);
    std::snprintf(buf, sizeof(buf), "%s_m", name);
    const art::Image* m = art::find(buf);
    std::snprintf(buf, sizeof(buf), "%s_r", name);
    const art::Image* r = art::find(buf);
    if (l == nullptr || m == nullptr || r == nullptr) return false;
    cv.pushAlphaImage(x, y, l->w, l->h, l->data);
    for (int i = x + l->w; i < x + w - r->w; ++i) cv.pushAlphaImage(i, y, 1, m->h, m->data);
    cv.pushAlphaImage(x + w - r->w, y, r->w, r->h, r->data);
    return true;
}

// ---- gradients and graphs --------------------------------------------------------

namespace {
Rgb stop_at(const Stop* stops, int n, float t)
{
    for (int i = 1; i < n; ++i) {
        if (t <= stops[i].at) {
            const float span = stops[i].at - stops[i - 1].at;
            return mix(stops[i - 1].c, stops[i].c, span <= 0 ? 0 : (t - stops[i - 1].at) / span);
        }
    }
    return stops[n - 1].c;
}
} // namespace

void vgrad(Canvas& cv, int x, int y, int w, int h, const Stop* stops, int n)
{
    for (int i = 0; i < h; ++i) cv.drawFastHLine(x, y + i, w, c565(cv, stop_at(stops, n, h > 1 ? float(i) / (h - 1) : 0)));
}

void hgrad(Canvas& cv, int x, int y, int w, int h, const Stop* stops, int n)
{
    for (int i = 0; i < w; ++i) cv.drawFastVLine(x + i, y, h, c565(cv, stop_at(stops, n, w > 1 ? float(i) / (w - 1) : 0)));
}

void plot(Canvas& cv, const std::vector<float>& v, float lo, float hi, int x, int y, int w, int h, Rgb line, Rgb fill,
          bool filled, int width)
{
    const std::size_t n = v.size();
    if (n == 0 || w < 2 || h < 2) return;
    const float span = hi > lo ? hi - lo : 1.0f;
    auto px = [&](std::size_t i) { return x + static_cast<int>(n == 1 ? 0 : i * (w - 1) / (n - 1)); };
    auto py = [&](float val) {
        const float f = std::clamp((val - lo) / span, 0.0f, 1.0f);
        return y + h - 1 - static_cast<int>(f * (h - 1));
    };
    const std::uint16_t lc = c565(cv, line), fc = c565(cv, fill);
    if (filled) {
        for (std::size_t i = 0; i < n; ++i) {
            if (std::isnan(v[i])) continue;
            const int x0 = px(i), x1 = i + 1 < n ? px(i + 1) : x0 + 1;
            const int top = py(v[i]);
            cv.fillRect(x0, top, std::max(x1 - x0, 1), y + h - top, fc);
        }
    }
    for (std::size_t i = 1; i < n; ++i) {
        if (std::isnan(v[i - 1]) || std::isnan(v[i])) continue;
        if (width <= 1) cv.drawLine(px(i - 1), py(v[i - 1]), px(i), py(v[i]), lc);
        else cv.drawWideLine(px(i - 1), py(v[i - 1]), px(i), py(v[i]), width / 2.0f, lc);
    }
    for (std::size_t i = 0; i < n; ++i) { // a lone point between gaps still shows
        const bool alone = !std::isnan(v[i]) && (i == 0 || std::isnan(v[i - 1])) && (i + 1 == n || std::isnan(v[i + 1]));
        if (alone) cv.fillRect(px(i), py(v[i]) - 1, 2, 2, lc);
    }
}

float last_value(const std::vector<float>& v)
{
    for (auto it = v.rbegin(); it != v.rend(); ++it) {
        if (!std::isnan(*it)) return *it;
    }
    return NAN;
}

std::string fmt_value(float v)
{
    if (std::isnan(v)) return "--";
    char buf[16];
    if (std::fabs(v) < 10 && std::fabs(v - std::round(v)) > 0.05f) std::snprintf(buf, sizeof(buf), "%.1f", v);
    else std::snprintf(buf, sizeof(buf), "%.0f", v);
    return buf;
}

} // namespace stackchan::ui
