// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "photobooth_screen.hpp"
#include "ui_theme/theme.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <ctime>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <vector>

#include <M5Unified.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <img_converters.h>

#include "audio_owner.hpp"
#include "camera.hpp"
#include "screens.hpp"
#include "sd_card.hpp"
#include "task_util.hpp"
#include "tier.hpp"

namespace stackchan::app::photobooth_ui {

namespace {

using screens::hit;
using screens::kH;
using screens::kW;

constexpr const char* kTag = "booth";
constexpr int kJpegQuality = 85;
constexpr std::size_t kMaxStickerBytes = 512 * 1024;
constexpr std::size_t kMaxPerPack = 60;
constexpr std::size_t kMaxPlaced = 24;
constexpr int kStickerSide = 90; // a new sticker's longest side on screen, px
constexpr int kIconW = 42, kIconH = 48; // a tray cell

SharedState* g_state = nullptr;

std::uint32_t now_ms() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }

std::uint16_t rgb(std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    return static_cast<std::uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}
const std::uint16_t kPink = rgb(240, 90, 150);
const std::uint16_t kDark = rgb(24, 24, 32);
const std::uint16_t kCellBg = rgb(40, 42, 54);

bool ends_with_ci(const std::string& s, const char* suffix)
{
    const std::size_t n = std::strlen(suffix);
    if (s.size() < n) return false;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != suffix[i]) return false;
    }
    return true;
}
bool starts_with_ci(const std::string& s, const char* prefix)
{
    const std::size_t n = std::strlen(prefix);
    if (s.size() < n) return false;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) != prefix[i]) return false;
    }
    return true;
}

// ---- job worker ----------------------------------------------------------------
// One queue, run in order: camera start / stop, countdown + capture, save,
// sticker and gallery loading. PSRAM stack (no internal flash writes here;
// the SD card isn't flash-cache related).

QueueHandle_t g_jobs = nullptr;

void worker(void*)
{
    for (;;) {
        std::function<void()>* job = nullptr;
        if (xQueueReceive(g_jobs, &job, portMAX_DELAY) == pdTRUE && job != nullptr) {
            (*job)();
            delete job;
        }
    }
}

void submit(std::function<void()> job)
{
    auto* p = new std::function<void()>(std::move(job));
    if (g_jobs == nullptr || xQueueSend(g_jobs, &p, 0) != pdTRUE) {
        ESP_LOGW(kTag, "job queue full; dropped");
        delete p;
    }
}

// ---- stickers --------------------------------------------------------------------

struct Sticker {
    std::string name;
    std::vector<std::uint8_t> png;
    int w = 0, h = 0;
    bool frame = false;              // a full-picture border rather than a sticker
    std::vector<std::uint16_t> icon; // kIconW x kIconH tray picture, pre-rendered (no PNG decode per tap)
};
using StickerPtr = std::shared_ptr<const Sticker>;

struct Pack {
    std::string name;
    std::vector<StickerPtr> items;
};

struct Placed {
    StickerPtr img;
    float cx = 0, cy = 0; // centre, screen px (the saved photo is 2x)
    float scale = 1;      // screen scale
};

std::mutex g_mutex; // the fields below
std::vector<Pack> g_packs;
bool g_packs_loaded = false;
std::vector<std::uint16_t> g_still; // the last capture, kStillW x kStillH
std::atomic<int> g_photo_count{-1}; // -1 = no card

bool png_size(const std::vector<std::uint8_t>& d, int& w, int& h)
{
    static constexpr std::uint8_t kSig[] = {0x89, 'P', 'N', 'G'};
    if (d.size() < 24 || std::memcmp(d.data(), kSig, sizeof(kSig)) != 0) return false;
    auto be32 = [&](std::size_t o) {
        return static_cast<int>((d[o] << 24) | (d[o + 1] << 16) | (d[o + 2] << 8) | d[o + 3]);
    };
    w = be32(16);
    h = be32(20);
    return w > 0 && h > 0 && w <= 2048 && h <= 2048;
}

void load_packs() // worker
{
    std::vector<Pack> packs;
    if (auto dirs = sd::list(sd::kStickers)) {
        for (const auto& d : *dirs) {
            if (!d.dir) continue;
            const std::string dir = std::string{sd::kStickers} + "/" + d.name;
            auto files = sd::list(dir);
            if (!files) continue;
            Pack pack{d.name, {}};
            M5Canvas icon;
            icon.setColorDepth(16);
            icon.setPsram(true);
            if (icon.createSprite(kIconW, kIconH) == nullptr) break;
            for (const auto& f : *files) {
                if (f.dir || !ends_with_ci(f.name, ".png") || f.size > kMaxStickerBytes) continue;
                if (pack.items.size() >= kMaxPerPack) break;
                auto data = sd::read_file(dir + "/" + f.name, kMaxStickerBytes);
                if (!data) continue;
                auto s = std::make_shared<Sticker>();
                s->name = f.name;
                s->png = std::move(*data);
                if (!png_size(s->png, s->w, s->h)) continue;
                s->frame = starts_with_ci(f.name, "frame") || s->w >= 300;
                icon.fillScreen(kCellBg);
                const float sc = std::min((kIconW - 6.0f) / s->w, (kIconH - 8.0f) / s->h);
                icon.drawPng(s->png.data(), s->png.size(), (kIconW - static_cast<int>(s->w * sc)) / 2,
                             (kIconH - static_cast<int>(s->h * sc)) / 2, 0, 0, 0, 0, sc, sc);
                const auto* b = static_cast<const std::uint16_t*>(icon.getBuffer());
                s->icon.assign(b, b + kIconW * kIconH);
                pack.items.push_back(std::move(s));
            }
            if (!pack.items.empty()) packs.push_back(std::move(pack));
        }
    }
    ESP_LOGI(kTag, "%u sticker packs", static_cast<unsigned>(packs.size()));
    std::lock_guard lock{g_mutex};
    g_packs = std::move(packs);
    g_packs_loaded = true;
}

// ---- photos ----------------------------------------------------------------------

std::vector<std::string> list_photos() // worker; newest first
{
    std::vector<std::string> out;
    if (auto l = sd::list(sd::kPhotos)) {
        for (const auto& e : *l) {
            if (!e.dir && ends_with_ci(e.name, ".jpg")) out.push_back(e.name);
        }
    }
    std::reverse(out.begin(), out.end()); // names sort by date / number
    g_photo_count.store(sd::mounted() ? static_cast<int>(out.size()) : -1);
    return out;
}

std::string new_photo_name(const std::vector<std::string>& existing)
{
    char buf[40];
    if (std::time(nullptr) > 1600000000) { // the clock is set (SNTP)
        const std::time_t t = std::time(nullptr);
        std::tm lt{};
        localtime_r(&t, &lt);
        std::strftime(buf, sizeof(buf), "IMG_%Y%m%d_%H%M%S.jpg", &lt);
    } else {
        std::snprintf(buf, sizeof(buf), "IMG_%04u.jpg", static_cast<unsigned>(existing.size() + 1));
    }
    return buf;
}

// ---- screens ---------------------------------------------------------------------

void open_decorate();
void open_viewer(std::vector<std::string> names, std::size_t index);

// Photos whose picture is garbage: a bad camera frame saved as a perfectly
// valid JPEG (magenta / green streaks), so decoding can't tell. Judged from
// the gallery's thumbnail: streaks change a lot from row to row and little
// along a row; a real photo changes about as much both ways.
std::mutex g_damaged_mu;
std::set<std::string> g_damaged; // file names; g_damaged_mu

bool looks_damaged(const std::uint16_t* px, int w, int h)
{
    auto rgb8 = [](std::uint16_t v, int& r, int& g, int& b) {
        v = static_cast<std::uint16_t>((v >> 8) | (v << 8)); // sprites store byte-swapped
        r = ((v >> 11) & 0x1F) << 3;
        g = ((v >> 5) & 0x3F) << 2;
        b = (v & 0x1F) << 3;
    };
    long down = 0, across = 0;
    for (int y = 0; y + 1 < h; ++y) {
        for (int x = 0; x + 1 < w; ++x) {
            int r0, g0, b0, r1, g1, b1, r2, g2, b2;
            rgb8(px[y * w + x], r0, g0, b0);
            rgb8(px[(y + 1) * w + x], r1, g1, b1);
            rgb8(px[y * w + x + 1], r2, g2, b2);
            down += std::abs(r0 - r1) + std::abs(g0 - g1) + std::abs(b0 - b1);
            across += std::abs(r0 - r2) + std::abs(g0 - g2) + std::abs(b0 - b2);
        }
    }
    const long n = static_cast<long>(w - 1) * (h - 1);
    // Measured on the card: streaked 79 / 100 down (2.4x / 3.1x across);
    // real photos at most 40 down and 1.25x.
    return n > 0 && down / n > 55 && down * 10 > across * 18;
}

bool damaged(const std::string& name)
{
    std::lock_guard lock{g_damaged_mu};
    return g_damaged.count(name) != 0;
}

void flash_ring()
{
    g_state->led_override_color.store(0x00FFFFFFu);
    g_state->led_override_brightness.store(255);
    g_state->led_override_meter.store(-1);
    g_state->led_override_until_ms.store(now_ms() + 600);
}

// Round, dark button with a label (for chrome over the photo).
void pill(avatar::RichCanvas& cv, int x, int y, int w, int h, const char* label, std::uint16_t bg, bool primary = false)
{
    if (ui::theme() != ui::ThemeId::Default) {
        ui::skin().button(cv, x, y, w, h, label, primary);
        return;
    }
    screens::draw_button(cv, x, y, w, h, label, bg, &fonts::FreeSansBold9pt7b);
}

void centre_text(avatar::RichCanvas& cv, const char* text, int y, std::uint16_t fg, const lgfx::IFont* font)
{
    cv.setFont(font);
    cv.setTextSize(1);
    cv.setTextDatum(lgfx::textdatum_t::middle_center);
    cv.setTextColor(fg);
    cv.drawString(text, kW / 2, y);
}

void notice_box(avatar::RichCanvas& cv, const char* text)
{
    ui::skin().notice(cv, text);
}

// ---- Shoot: live preview, countdown, flash -----------------------------------------

class ShootScreen final : public screens::Screen {
public:
    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        if (frame_.empty()) frame_.resize(static_cast<std::size_t>(camera::kPreviewW) * camera::kPreviewH);
        const bool got = camera::running() && camera::take_preview(frame_.data(), seq_);
        if (got) have_frame_ = true;
        const std::uint32_t start = count_start_.load();
        const std::uint32_t flash = flash_ms_.load();
        const bool animating = start != 0 || (flash != 0 && now - flash < 400);
        if (!take_dirty() && !got && !animating) return false;

        ui::CameraView v;
        v.live = have_frame_ && camera::running();
        std::string msg;
        if (v.live) {
            cv.pushImage565(0, 0, camera::kPreviewW, camera::kPreviewH, frame_.data());
            ui::skin().picture(cv, ui::Rect{0, 0, camera::kPreviewW, camera::kPreviewH});
        } else {
            msg = starting_.load() ? "Starting camera..." : camera::last_error();
            if (msg.empty()) msg = "Camera off";
            v.message = msg.c_str();
        }
        if (start != 0) {
            const std::uint32_t t = now - start;
            v.countdown = t < 3000 ? 3 - static_cast<int>(t / 1000) : -1;
        }
        v.shutter = camera::running() && start == 0;
        if (const char* n = notice_.load(); n != nullptr && now - notice_ms_.load() < 3000) v.notice = n;
        ui::skin().camera(cv, v, hits_);
        ui::skin().finish(cv);
        if (flash != 0 && now - flash < 150) cv.fillScreen(rgb(255, 255, 255));
        return true;
    }

    void on_tap(int x, int y) override
    {
        if (hits_.close.hit(x, y)) {
            screens::close_all();
            return;
        }
        if (hits_.photos.hit(x, y)) {
            open_gallery();
            return;
        }
        if (hits_.shutter.hit(x, y)) shutter();
    }

    bool wants_head_touch() const override { return camera::running() && count_start_.load() == 0; }
    void on_head_touch() override { shutter(); }

    void on_show() override
    {
        have_frame_ = false;
        seq_ = 0;
        count_start_.store(0);
        if (camera::running()) return;
        starting_.store(true);
        submit([this] {
            (void)camera::start();
            starting_.store(false);
            mark_dirty();
        });
    }
    void on_hide() override
    {
        submit([] { camera::stop(); });
    }
    std::uint32_t idle_close_ms() const override { return 3 * 60 * 1000; }

    void show_notice(const char* text) // a literal: the worker sets it while the render task reads
    {
        notice_ms_.store(now_ms());
        notice_.store(text);
        mark_dirty();
    }

private:
    void shutter()
    {
        if (!camera::running() || count_start_.load() != 0) return;
        const std::uint32_t start = now_ms();
        count_start_.store(start);
        mark_dirty();
        submit([this, start] { countdown_and_capture(start); });
    }

    // Worker: beeps on 3, 2, 1, then the flash and the capture.
    void countdown_and_capture(std::uint32_t start)
    {
        // Don't talk over what the tier is doing (Roombot: a song).
        const auto& tier_hooks = tier::get();
        const bool sound = tier_hooks.busy == nullptr || !tier_hooks.busy();
        if (sound) {
            audio_owner::acquire(*g_state, 1500);
            M5.Speaker.begin();
            M5.Speaker.setVolume(std::max<std::uint8_t>(g_state->voice_volume.load(), 60));
        }
        auto wait_until = [](std::uint32_t t) {
            const std::uint32_t n = now_ms();
            if (static_cast<std::int32_t>(t - n) > 0) vTaskDelay(pdMS_TO_TICKS(t - n));
        };
        for (int i = 0; i < 3; ++i) {
            wait_until(start + static_cast<std::uint32_t>(i) * 1000);
            if (sound) M5.Speaker.tone(i == 2 ? 1175 : 880, 140);
            // On "3": the camera to full size for the shot (about a second;
            // the preview stands still meanwhile), so it's ready at zero.
            if (i == 0) (void)camera::set_full(true);
        }
        wait_until(start + 3000);
        std::vector<std::uint16_t> still;
        const bool ok = camera::capture_still(still, 1500);
        flash_ms_.store(now_ms());
        flash_ring();
        if (sound) {
            M5.Speaker.tone(2093, 50);
            vTaskDelay(pdMS_TO_TICKS(60));
            M5.Speaker.tone(1568, 90);
            vTaskDelay(pdMS_TO_TICKS(120));
            M5.Speaker.stop();
            M5.Speaker.end();
            audio_owner::release(*g_state);
        }
        count_start_.store(0);
        if (!ok) {
            (void)camera::set_full(false); // back to the light preview
            show_notice("Missed that - try again");
            return;
        }
        {
            std::lock_guard lock{g_mutex};
            g_still = std::move(still);
        }
        vTaskDelay(pdMS_TO_TICKS(250)); // let the flash show
        open_decorate();
    }

    std::vector<std::uint16_t> frame_; // render task only
    ui::CameraHits hits_;              // where the skin put the buttons
    std::uint32_t seq_ = 0;
    bool have_frame_ = false;
    std::atomic<bool> starting_{false};
    std::atomic<std::uint32_t> count_start_{0};
    std::atomic<std::uint32_t> flash_ms_{0};
    std::atomic<const char*> notice_{nullptr};
    std::atomic<std::uint32_t> notice_ms_{0};
};

// ---- Decorate: stickers on the frozen shot -----------------------------------------

class DecorateScreen final : public screens::Screen {
public:
    void begin()
    {
        placed_.clear();
        frame_.reset();
        selected_ = drag_ = -1;
        pack_ = page_ = 0;
        state_ = State::Editing;
        layer_dirty_ = base_dirty_ = true;
        bool loaded;
        {
            std::lock_guard lock{g_mutex};
            loaded = g_packs_loaded;
        }
        if (!loaded) {
            submit([this] {
                load_packs();
                mark_dirty();
            });
        }
        mark_dirty();
    }

    bool draw(avatar::RichCanvas& cv, std::uint32_t /*now*/) override
    {
        if (!take_dirty()) return false;
        if (layer_.width() == 0) {
            layer_.setColorDepth(16);
            layer_.setPsram(true);
            if (layer_.createSprite(kW, kH) == nullptr) {
                cv.fillScreen(kDark);
                centre_text(cv, "Out of memory", kH / 2, rgb(250, 250, 250), &fonts::FreeSansBold9pt7b);
                return true;
            }
        }
        if (layer_dirty_) build_layer();
        cv.pushImage565(0, 0, kW, kH, static_cast<const std::uint16_t*>(layer_.getBuffer()));
        if (drag_ >= 0) draw_placed(cv, placed_[static_cast<std::size_t>(drag_)], true);
        if (drag_ < 0) draw_chrome(cv);
        switch (state_) {
        case State::Saving: notice_box(cv, "Saving..."); break;
        case State::Saved: notice_box(cv, "Saved to the SD card!"); break;
        case State::Failed: notice_box(cv, error_.load()); break;
        case State::Editing: break;
        }
        return true;
    }

    bool wants_drag(int x, int y) const override
    {
        if (state_ != State::Editing || on_chrome(x, y)) return false;
        return sticker_at(x, y) >= 0;
    }
    void on_press(int x, int y) override
    {
        const int i = sticker_at(x, y);
        if (i < 0) return;
        // Bring it to the front.
        Placed p = placed_[static_cast<std::size_t>(i)];
        placed_.erase(placed_.begin() + i);
        placed_.push_back(p);
        drag_ = selected_ = static_cast<int>(placed_.size()) - 1;
        grab_dx_ = p.cx - static_cast<float>(x);
        grab_dy_ = p.cy - static_cast<float>(y);
        layer_dirty_ = true;
        mark_dirty();
    }
    void on_drag(int x, int y) override
    {
        if (drag_ < 0) return;
        auto& p = placed_[static_cast<std::size_t>(drag_)];
        p.cx = std::clamp(static_cast<float>(x) + grab_dx_, 0.0f, static_cast<float>(kW));
        p.cy = std::clamp(static_cast<float>(y) + grab_dy_, 0.0f, static_cast<float>(kH));
        mark_dirty();
    }
    void on_release(int x, int y) override
    {
        on_drag(x, y);
        drag_ = -1;
        layer_dirty_ = true;
        mark_dirty();
    }

    void on_tap(int x, int y) override
    {
        if (state_ == State::Failed) {
            state_ = State::Editing;
            mark_dirty();
            return;
        }
        if (state_ != State::Editing) return;
        if (hit(x, y, 0, 0, 104, 48)) { // Retake
            screens::remove(*this);
            return;
        }
        if (hit(x, y, kW - 104, 0, 104, 48)) {
            save();
            return;
        }
        if (y >= kH - kBarH) {
            if (selected_ >= 0) tap_toolbar(x);
            else tap_tray(x);
            return;
        }
        // Anywhere else on the picture (not a sticker - those drag): let go.
        if (selected_ >= 0) {
            selected_ = -1;
            layer_dirty_ = true;
            mark_dirty();
        }
    }

    std::uint32_t idle_close_ms() const override { return 15 * 60 * 1000; }

    // Worker, after a save. `error` is a literal.
    void saved(bool ok, const char* error)
    {
        error_.store(error != nullptr ? error : "");
        state_ = ok ? State::Saved : State::Failed;
        mark_dirty();
    }

private:
    enum class State { Editing, Saving, Saved, Failed };
    static constexpr int kBarH = 58;  // tray / toolbar along the bottom
    static constexpr int kCells = 7;  // tray: [pack] 5 stickers [more]
    static constexpr int kCellW = 45;
    static constexpr int kPerPage = kCells - 2;

    bool on_chrome(int x, int y) const
    {
        return y >= kH - kBarH || (y < 48 && (x < 104 || x >= kW - 104));
    }

    int sticker_at(int x, int y) const
    {
        for (int i = static_cast<int>(placed_.size()) - 1; i >= 0; --i) {
            const auto& p = placed_[static_cast<std::size_t>(i)];
            const float hw = p.img->w * p.scale / 2 + 6, hh = p.img->h * p.scale / 2 + 6;
            if (std::fabs(static_cast<float>(x) - p.cx) <= hw && std::fabs(static_cast<float>(y) - p.cy) <= hh) {
                return i;
            }
        }
        return -1;
    }

    template <typename Canvas>
    static void draw_png(Canvas& c, const Placed& p)
    {
        const float w = p.img->w * p.scale, h = p.img->h * p.scale;
        c.drawPng(p.img->png.data(), p.img->png.size(), static_cast<std::int32_t>(std::lround(p.cx - w / 2)),
                  static_cast<std::int32_t>(std::lround(p.cy - h / 2)), 0, 0, 0, 0, p.scale, p.scale);
    }

    void draw_placed(avatar::RichCanvas& cv, const Placed& p, bool outline)
    {
        const float w = p.img->w * p.scale, h = p.img->h * p.scale;
        const auto x = static_cast<std::int32_t>(std::lround(p.cx - w / 2));
        const auto y = static_cast<std::int32_t>(std::lround(p.cy - h / 2));
        cv.drawPng(p.img->png.data(), p.img->png.size(), x, y, p.scale);
        if (outline) cv.drawRoundRect(x - 3, y - 3, static_cast<int>(w) + 6, static_cast<int>(h) + 6, 6, kPink);
    }

    // The photo and the frame (only when the frame changes: a frame is a
    // big PNG), then every sticker but the one being dragged.
    void build_layer()
    {
        const std::uint32_t t0 = now_ms();
        layer_dirty_ = false;
        auto* dst = static_cast<std::uint16_t*>(layer_.getBuffer());
        const std::size_t px = static_cast<std::size_t>(kW) * kH;
        if (base_dirty_ || base_.size() != px) {
            base_dirty_ = false;
            {
                std::lock_guard lock{g_mutex};
                if (g_still.size() == static_cast<std::size_t>(camera::kStillW) * camera::kStillH) {
                    for (int y = 0; y < kH; ++y) {
                        const std::uint16_t* s = g_still.data() + static_cast<std::size_t>(y) * 2 * camera::kStillW;
                        std::uint16_t* d = dst + static_cast<std::size_t>(y) * kW;
                        for (int x = 0; x < kW; ++x) d[x] = s[x * 2];
                    }
                } else {
                    layer_.fillScreen(kDark);
                }
            }
            if (frame_) {
                layer_.drawPng(frame_->png.data(), frame_->png.size(), 0, 0, 0, 0, 0, 0,
                               static_cast<float>(kW) / frame_->w, static_cast<float>(kH) / frame_->h);
            }
            base_.assign(dst, dst + px);
        } else {
            std::memcpy(dst, base_.data(), px * sizeof(std::uint16_t));
        }
        for (int i = 0; i < static_cast<int>(placed_.size()); ++i) {
            if (i == drag_) continue;
            const auto& p = placed_[static_cast<std::size_t>(i)];
            draw_png(layer_, p);
            if (i == selected_) {
                const float w = p.img->w * p.scale, h = p.img->h * p.scale;
                layer_.drawRoundRect(static_cast<std::int32_t>(p.cx - w / 2) - 3, static_cast<std::int32_t>(p.cy - h / 2) - 3,
                                     static_cast<std::int32_t>(w) + 6, static_cast<std::int32_t>(h) + 6, 6, kPink);
            }
        }
        ESP_LOGD(kTag, "layer: %u ms", static_cast<unsigned>(now_ms() - t0));
    }

    void draw_chrome(avatar::RichCanvas& cv)
    {
        pill(cv, 6, 6, 92, 36, "Retake", rgb(60, 64, 80));
        pill(cv, kW - 98, 6, 92, 36, "Save", kPink, true);

        if (ui::theme() == ui::ThemeId::Default) cv.fillRect(0, kH - kBarH, kW, kBarH, kDark);
        else ui::skin().toolbar(cv, ui::Rect{0, kH - kBarH, kW, kBarH});
        if (selected_ >= 0) {
            static const char* const kTools[] = {"Smaller", "Bigger", "Remove", "Done"};
            const int w = (kW - 5 * 6) / 4;
            for (int i = 0; i < 4; ++i) {
                pill(cv, 6 + i * (w + 6), kH - kBarH + 7, w, kBarH - 14, kTools[i],
                     i == 2 ? rgb(170, 60, 70) : i == 3 ? rgb(60, 130, 90) : rgb(60, 64, 80), i == 3);
            }
            return;
        }

        std::lock_guard lock{g_mutex};
        if (!g_packs_loaded || g_packs.empty()) {
            cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
            cv.setTextSize(1);
            cv.setTextDatum(lgfx::textdatum_t::middle_center);
            cv.setTextColor(screens::tc(cv, ui::Ink::Text, rgb(200, 200, 210)));
            cv.drawString(!g_packs_loaded ? "Loading stickers..."
                          : sd::mounted() ? "No stickers: add PNGs to photos/sticker packs"
                                          : "No SD card: stickers live on the card",
                          kW / 2, kH - kBarH / 2);
            return;
        }
        const Pack& pack = g_packs[static_cast<std::size_t>(pack_) % g_packs.size()];
        const int y = kH - kBarH + 5, h = kBarH - 10;
        // [pack name]
        screens::draw_button(cv, 2, y, kCellW - 3, h, "", rgb(70, 50, 90));
        cv.setFont(&fonts::Font0);
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(screens::tc(cv, ui::Ink::Text, rgb(250, 230, 250)));
        cv.setClipRect(3, y, kCellW - 5, h);
        cv.drawString(pack.name.substr(0, 7).c_str(), 2 + (kCellW - 3) / 2, y + h / 2 - 7);
        cv.drawString(g_packs.size() > 1 ? "pack >" : "pack", 2 + (kCellW - 3) / 2, y + h / 2 + 8);
        cv.clearClipRect();
        // Five stickers of this page.
        for (int k = 0; k < kPerPage; ++k) {
            const std::size_t idx = static_cast<std::size_t>(page_ * kPerPage + k);
            const int cx = 2 + (k + 1) * kCellW;
            if (idx >= pack.items.size()) {
                cv.fillRoundRect(cx, y, kIconW, kIconH, 6, kCellBg);
                continue;
            }
            const auto& s = *pack.items[idx];
            if (s.icon.size() == static_cast<std::size_t>(kIconW) * kIconH) {
                cv.pushImage565(cx, y, kIconW, kIconH, s.icon.data());
            }
            if (frame_ && frame_.get() == &s) cv.drawRoundRect(cx, y, kIconW, kIconH, 6, kPink);
        }
        // [more]
        const int pages = static_cast<int>((pack.items.size() + kPerPage - 1) / kPerPage);
        if (pages > 1) {
            char label[24];
            std::snprintf(label, sizeof(label), "%d/%d", page_ % pages + 1, pages);
            screens::draw_button(cv, 2 + (kCells - 1) * kCellW, y, kCellW - 3, h, label, rgb(60, 64, 80));
        }
    }

    void tap_tray(int x)
    {
        std::lock_guard lock{g_mutex};
        if (g_packs.empty()) return;
        const int cell = std::clamp((x - 2) / kCellW, 0, kCells - 1);
        const Pack& pack = g_packs[static_cast<std::size_t>(pack_) % g_packs.size()];
        const int pages = std::max(1, static_cast<int>((pack.items.size() + kPerPage - 1) / kPerPage));
        if (cell == 0) {
            pack_ = (pack_ + 1) % static_cast<int>(g_packs.size());
            page_ = 0;
        } else if (cell == kCells - 1) {
            page_ = (page_ + 1) % pages;
        } else {
            const std::size_t idx = static_cast<std::size_t>(page_ * kPerPage + cell - 1);
            if (idx >= pack.items.size()) return;
            const StickerPtr& s = pack.items[idx];
            if (s->frame) {
                frame_ = frame_ == s ? nullptr : s;
                base_dirty_ = true;
            } else if (placed_.size() < kMaxPlaced) {
                // Scatter new ones a little so a second tap doesn't hide under the first.
                const float jitter = static_cast<float>((placed_.size() % 5) * 14) - 28.0f;
                const float sc = static_cast<float>(kStickerSide) / static_cast<float>(std::max(s->w, s->h));
                placed_.push_back({s, kW / 2.0f + jitter, 100.0f + jitter / 2, std::min(sc, 1.0f)});
            }
            layer_dirty_ = true;
        }
        mark_dirty();
    }

    void tap_toolbar(int x)
    {
        const int w = (kW - 5 * 6) / 4;
        const int i = std::clamp((x - 3) / (w + 6), 0, 3);
        auto& p = placed_[static_cast<std::size_t>(selected_)];
        const float side = static_cast<float>(std::max(p.img->w, p.img->h));
        switch (i) {
        case 0: p.scale = std::max(p.scale * 0.8f, 24.0f / side); break;
        case 1: p.scale = std::min(p.scale * 1.25f, 300.0f / side); break;
        case 2: placed_.erase(placed_.begin() + selected_); [[fallthrough]];
        default: selected_ = -1; break;
        }
        layer_dirty_ = true;
        mark_dirty();
    }

    void save()
    {
        state_ = State::Saving;
        selected_ = -1;
        layer_dirty_ = true;
        mark_dirty();
        submit([this, placed = placed_, frame = frame_] { save_job(placed, frame); });
    }

    // Worker: composite at 2x, JPEG, SD card.
    void save_job(const std::vector<Placed>& placed, const StickerPtr& frame)
    {
        const std::uint32_t t0 = now_ms();
        auto fail = [this](const char* why) {
            ESP_LOGW(kTag, "save failed: %s", why);
            saved(false, why);
        };
        if (!sd::mounted() && !sd::mount()) return fail("No SD card");

        M5Canvas big;
        big.setColorDepth(16);
        big.setPsram(true);
        if (big.createSprite(camera::kStillW, camera::kStillH) == nullptr) return fail("Out of memory");
        {
            std::lock_guard lock{g_mutex};
            if (g_still.size() != static_cast<std::size_t>(camera::kStillW) * camera::kStillH) {
                return fail("No picture");
            }
            std::memcpy(big.getBuffer(), g_still.data(), g_still.size() * sizeof(std::uint16_t));
        }
        if (frame) {
            big.drawPng(frame->png.data(), frame->png.size(), 0, 0, 0, 0, 0, 0,
                        static_cast<float>(camera::kStillW) / frame->w, static_cast<float>(camera::kStillH) / frame->h);
        }
        for (Placed p : placed) {
            p.cx *= 2;
            p.cy *= 2;
            p.scale *= 2;
            draw_png(big, p);
        }

        std::vector<std::uint8_t> jpg;
        jpg.reserve(96 * 1024);
        auto out = [](void* arg, std::size_t index, const void* data, std::size_t len) -> std::size_t {
            auto& v = *static_cast<std::vector<std::uint8_t>*>(arg);
            if (v.size() < index + len) v.resize(index + len);
            std::memcpy(v.data() + index, data, len);
            return len;
        };
        const bool enc = fmt2jpg_cb(static_cast<std::uint8_t*>(big.getBuffer()),
                                    static_cast<std::size_t>(camera::kStillW) * camera::kStillH * 2, camera::kStillW,
                                    camera::kStillH, PIXFORMAT_RGB565, kJpegQuality, out, &jpg);
        big.deleteSprite();
        if (!enc || jpg.empty()) return fail("Couldn't encode the photo");
        const std::uint32_t t1 = now_ms();

        const auto names = list_photos();
        const std::string path = std::string{sd::kPhotos} + "/" + new_photo_name(names);
        if (auto r = sd::write_file(path, jpg); !r) return fail(sd::describe(r.error()));
        (void)list_photos(); // count
        sd::refresh_summary();
        ESP_LOGI(kTag, "saved %s: %u KB (compose+encode %u ms, write %u ms)", path.c_str(),
                 static_cast<unsigned>(jpg.size() / 1024), static_cast<unsigned>(t1 - t0),
                 static_cast<unsigned>(now_ms() - t1));
        saved(true, nullptr);
        vTaskDelay(pdMS_TO_TICKS(1200));
        if (screens::is_top(*this)) screens::remove(*this); // back to the booth for the next one
    }

    M5Canvas layer_;                  // render task
    std::vector<std::uint16_t> base_; // photo + frame, for the layer
    bool base_dirty_ = true;
    std::vector<Placed> placed_;
    StickerPtr frame_;
    int selected_ = -1, drag_ = -1;
    float grab_dx_ = 0, grab_dy_ = 0;
    int pack_ = 0, page_ = 0;
    bool layer_dirty_ = true;
    std::atomic<State> state_{State::Editing};
    std::atomic<const char*> error_{""};
};

// ---- Gallery: the saved photos -------------------------------------------------------

class GalleryScreen final : public screens::Screen {
public:
    void begin()
    {
        page_ = 0;
        reload();
    }

    void reload()
    {
        {
            std::lock_guard lock{mutex_};
            loading_ = true;
        }
        mark_dirty();
        const int page = page_;
        submit([this, page] {
            if (!sd::mounted()) (void)sd::mount();
            auto names = list_photos();
            std::vector<std::vector<std::uint16_t>> thumbs;
            M5Canvas t;
            t.setColorDepth(16);
            t.setPsram(true);
            if (t.createSprite(kThumbW, kThumbH) != nullptr) {
                for (std::size_t i = static_cast<std::size_t>(page) * kPerPage;
                     i < names.size() && i < static_cast<std::size_t>(page + 1) * kPerPage; ++i) {
                    t.fillScreen(kDark);
                    if (auto jpg = sd::read_file(std::string{sd::kPhotos} + "/" + names[i])) {
                        const float sc = static_cast<float>(kThumbW) / camera::kStillW; // 1/8: fast in TJpgDec
                        t.drawJpg(jpg->data(), jpg->size(), 0, 0, kThumbW, kThumbH, 0, 0, sc, sc);
                    }
                    const auto* b = static_cast<const std::uint16_t*>(t.getBuffer());
                    thumbs.emplace_back(b, b + kThumbW * kThumbH);
                    const bool bad = looks_damaged(b, kThumbW, kThumbH);
                    std::lock_guard dl{g_damaged_mu};
                    if (bad) g_damaged.insert(names[i]);
                    else g_damaged.erase(names[i]);
                }
            }
            std::lock_guard lock{mutex_};
            names_ = std::move(names);
            thumbs_ = std::move(thumbs);
            loading_ = false;
            mark_dirty();
        });
    }

    bool draw(avatar::RichCanvas& cv, std::uint32_t /*now*/) override
    {
        if (!take_dirty()) return false;
        std::lock_guard lock{mutex_};
        char title[24];
        std::snprintf(title, sizeof(title), "Photos (%u)", static_cast<unsigned>(names_.size()));
        ui::GalleryView v;
        v.title = title;
        v.back = screens::show_back(*this);
        v.thumb_w = kThumbW;
        v.thumb_h = kThumbH;
        v.page = page_;
        v.pages = std::max(1, page_count());
        std::vector<std::string> page_names;
        for (std::size_t i = static_cast<std::size_t>(page_) * kPerPage;
             i < names_.size() && page_names.size() < static_cast<std::size_t>(kPerPage); ++i) {
            page_names.push_back(names_[i]);
        }
        v.names = &page_names;
        v.count = static_cast<int>(thumbs_.size());
        if (loading_ && thumbs_.empty()) v.message = "Loading...";
        else if (names_.empty()) v.message = sd::mounted() ? "No photos yet" : "No SD card";
        ui::skin().gallery(cv, v, hits_);
        for (std::size_t i = 0; i < thumbs_.size() && i < static_cast<std::size_t>(ui::GalleryHits::kMax); ++i) {
            const ui::Rect& r = hits_.image[i];
            if (r.w == 0) continue;
            const std::size_t at = static_cast<std::size_t>(page_) * kPerPage + i;
            if (at < names_.size() && damaged(names_[at])) {
                // Not the streaks: say what it is (tap: the viewer, with Delete).
                const ui::Skin& sk = ui::skin();
                cv.fillRect(r.x, r.y, r.w, r.h, ui::c565(cv, sk.ink(ui::Ink::Surface2)));
                cv.drawRect(r.x, r.y, r.w, r.h, ui::c565(cv, sk.ink(ui::Ink::Border)));
                cv.setFont(sk.font(ui::Font::Small));
                cv.setTextSize(1);
                cv.setTextDatum(lgfx::textdatum_t::middle_center);
                cv.setTextColor(ui::c565(cv, sk.ink(ui::Ink::Dim)));
                cv.drawString("Damaged", r.x + r.w / 2, r.y + r.h / 2 - 8);
                cv.drawString("tap to delete", r.x + r.w / 2, r.y + r.h / 2 + 8);
                continue;
            }
            cv.pushImage565(r.x, r.y, kThumbW, kThumbH, thumbs_[i].data());
            ui::skin().picture(cv, r);
        }
        ui::skin().finish(cv);
        return true;
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (screens::show_back(*this) && screens::hit_back(x, y)) {
            screens::back();
            return;
        }
        std::lock_guard lock{mutex_};
        for (std::size_t i = 0; i < thumbs_.size() && i < static_cast<std::size_t>(ui::GalleryHits::kMax); ++i) {
            const ui::Rect& r = hits_.image[i];
            if (r.w > 0 && r.hit(x, y, 6)) {
                open_viewer(names_, static_cast<std::size_t>(page_) * kPerPage + i);
                return;
            }
        }
    }

    void on_swipe(int dx, int dy) override
    {
        if (std::abs(dx) < std::abs(dy)) return;
        const int pages = page_count();
        const int next = std::clamp(page_ + (dx < 0 ? 1 : -1), 0, std::max(0, pages - 1));
        if (next == page_) return;
        page_ = next;
        reload();
    }

    void on_show() override
    {
        if (reload_on_show_) {
            reload_on_show_ = false;
            reload();
        }
    }
    std::uint32_t idle_close_ms() const override { return 5 * 60 * 1000; }
    void reload_when_shown() { reload_on_show_ = true; }

private:
    static constexpr int kThumbW = 80, kThumbH = 60, kPerPage = 6;
    ui::GalleryHits hits_; // where the skin put each thumbnail
    int page_count() const { return static_cast<int>((names_.size() + kPerPage - 1) / kPerPage); }

    std::mutex mutex_; // the worker fills these
    std::vector<std::string> names_;
    std::vector<std::vector<std::uint16_t>> thumbs_;
    bool loading_ = false;
    bool reload_on_show_ = false;
    int page_ = 0;
};

// ---- Viewer: one photo, delete ---------------------------------------------------------

class ViewerScreen final : public screens::Screen {
public:
    void begin(std::vector<std::string> names, std::size_t index)
    {
        names_ = std::move(names);
        index_ = std::min(index, names_.empty() ? 0 : names_.size() - 1);
        load();
    }

    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        if (confirm_ms_ != 0 && now - confirm_ms_ > 3000) {
            confirm_ms_ = 0;
            mark_dirty();
        }
        if (!take_dirty()) return false;
        cv.fillScreen(rgb(0, 0, 0));
        {
            std::lock_guard lock{mutex_};
            if (!names_.empty() && damaged(names_[index_])) {
                centre_text(cv, "This photo is damaged", kH / 2 - 10, rgb(220, 220, 230), &fonts::FreeSansBold9pt7b);
                centre_text(cv, "(the camera saved a bad frame)", kH / 2 + 14, rgb(150, 150, 160), &fonts::Font2);
                centre_text(cv, "Delete removes it", kH / 2 + 34, rgb(150, 150, 160), &fonts::Font2);
            } else if (!jpg_.empty()) {
                cv.drawJpgScaled(jpg_.data(), jpg_.size(), 0, 0, kW, kH, 0.5f);
                ui::skin().picture(cv, ui::Rect{0, 0, kW, kH});
            } else centre_text(cv, "Loading...", kH / 2, rgb(200, 200, 210), &fonts::FreeSansBold9pt7b);
        }
        char title[16];
        std::snprintf(title, sizeof(title), "%u / %u", static_cast<unsigned>(index_ + 1),
                      static_cast<unsigned>(names_.size()));
        screens::draw_header(cv, screens::Header{.title = title,
                                                 .back = true,
                                                 .close = true,
                                                 .action = confirm_ms_ != 0 ? "Sure?" : "Delete",
                                                 .action_level = ui::Level::Crit,
                                                 .icon = "photobooth"});
        ui::skin().finish(cv);
        return true;
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
        } else if (screens::hit_back(x, y)) {
            screens::remove(*this);
        } else if (screens::hit_header_action(x, y)) {
            if (confirm_ms_ == 0) { // a second tap deletes
                confirm_ms_ = now_ms();
                mark_dirty();
                return;
            }
            confirm_ms_ = 0;
            const std::string path = std::string{sd::kPhotos} + "/" + names_[index_];
            submit([path] {
                (void)sd::remove(path);
                sd::refresh_summary();
                (void)list_photos();
            });
            names_.erase(names_.begin() + static_cast<std::ptrdiff_t>(index_));
            gallery_changed();
            if (names_.empty()) {
                screens::remove(*this);
                return;
            }
            index_ = std::min(index_, names_.size() - 1);
            load();
        }
    }

    void on_swipe(int dx, int dy) override
    {
        if (std::abs(dx) < std::abs(dy) || names_.empty()) return;
        const std::size_t next = dx < 0 ? std::min(index_ + 1, names_.size() - 1) : (index_ > 0 ? index_ - 1 : 0);
        if (next == index_) return;
        index_ = next;
        load();
    }
    std::uint32_t idle_close_ms() const override { return 5 * 60 * 1000; }

private:
    void load()
    {
        {
            std::lock_guard lock{mutex_};
            jpg_.clear();
        }
        confirm_ms_ = 0;
        mark_dirty();
        const std::string path = std::string{sd::kPhotos} + "/" + names_[index_];
        submit([this, path] {
            auto data = sd::read_file(path);
            std::lock_guard lock{mutex_};
            if (data) jpg_ = std::move(*data);
            mark_dirty();
        });
    }
    static void gallery_changed();

    std::mutex mutex_;
    std::vector<std::uint8_t> jpg_;
    std::vector<std::string> names_;
    std::size_t index_ = 0;
    std::uint32_t confirm_ms_ = 0;
};

ShootScreen g_shoot;
DecorateScreen g_decorate;
GalleryScreen g_gallery;
ViewerScreen g_viewer;

void ViewerScreen::gallery_changed() { g_gallery.reload_when_shown(); }

void open_decorate()
{
    g_decorate.begin();
    screens::push(g_decorate);
}

void open_viewer(std::vector<std::string> names, std::size_t index)
{
    g_viewer.begin(std::move(names), index);
    screens::push(g_viewer);
}

} // namespace

void init(SharedState& state)
{
    g_state = &state;
    camera::init(state);
    g_jobs = xQueueCreate(8, sizeof(std::function<void()>*));
    // Compositing and JPEG encoding go deep: a roomy PSRAM stack.
    (void)spawn_task(worker, "booth", 16384, nullptr, 3);
    submit([] { (void)list_photos(); });
}

void open()
{
    g_shoot.mark_dirty();
    screens::push(g_shoot);
    if (!sd::mounted()) submit([] { (void)sd::mount(); });
}

void open_gallery()
{
    g_gallery.begin();
    screens::push(g_gallery);
}

void reload_stickers()
{
    std::lock_guard lock{g_mutex};
    g_packs_loaded = false;
}

std::string status()
{
    const int n = g_photo_count.load();
    if (n < 0) return "No SD card";
    if (n == 0) return "say cheese";
    return std::to_string(n) + (n == 1 ? " photo" : " photos");
}

} // namespace stackchan::app::photobooth_ui
