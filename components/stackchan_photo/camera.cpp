// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "camera.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#include <M5Unified.h>
#include <esp_camera.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "task_util.hpp"

namespace stackchan::app::camera {

namespace {

constexpr const char* kTag = "camera";

// CoreS3 mainboard wiring (M5's CoreS3 reference firmware). XCLK comes from
// an oscillator on the board, RESET / PWDN are strapped: no GPIO for those.
constexpr int kPinPclk = 45, kPinVsync = 46, kPinHref = 38;
constexpr int kPinD[8] = {39, 40, 41, 42, 15, 16, 48, 47};

// Selfie view: the camera faces the user, so show it like a mirror.
constexpr bool kMirror = true;
constexpr bool kFlip = false;

// esp_camera_init's internal DMA-capable needs: the 15 KB DMA ping-pong
// buffer (CONFIG_CAMERA_DMA_BUFFER_SIZE_MAX, one block) plus LCD_CAM state
// and descriptors; frames are PSRAM. Below this, refuse rather than starve
// TLS (CLAUDE.md "RAM budget").
constexpr std::size_t kMinDmaLargest = 20 * 1024;

// GC0308 page-0 clock divider. At the default (0x00) its VGA pixel rate
// outruns the driver copying each DMA half-buffer out to PSRAM and most
// frames are dropped (~0.3 fps); 0x11 halves it and every frame arrives
// (~5 fps in a dark room, more when exposure is shorter).
constexpr int kRegClkDiv = 0x28;
constexpr int kClkDiv = 0x11;

SharedState* g_state = nullptr;

std::mutex g_mutex; // previews, the still request, g_error
std::array<std::uint16_t*, 2> g_preview{};
int g_front = 0;
std::uint32_t g_seq = 0;
std::vector<std::uint16_t>* g_still_out = nullptr;
SemaphoreHandle_t g_still_done = nullptr;
SemaphoreHandle_t g_worker_done = nullptr;
std::string g_error;

std::atomic<bool> g_running{false};
std::atomic<bool> g_stop{false};
// The driver's mode. Preview (the default): the sensor sends 320 x 240, a
// quarter of the bytes, at its full clock: about twice the frames for well
// under half the work. Full: 640 x 480 for the still, at the halved clock.
std::atomic<bool> g_full{false};
std::atomic<int> g_settle{0}; // full frames to let pass after the switch (exposure) before a still
std::atomic<float> g_fps{0.0f};

std::uint32_t now_ms() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }

// The driver talks to the sensor through the IDF i2c_master driver, which
// doesn't take lgfx's lock: hold the other In_I2C users off while it does.
// They check the flag between transactions, so give an in-flight one (an
// NFC poll is the longest) time to finish first.
class I2cQuiet {
public:
    I2cQuiet()
    {
        g_state->i2c_quiet.store(true);
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    ~I2cQuiet() { g_state->i2c_quiet.store(false); }
    I2cQuiet(const I2cQuiet&) = delete;
    I2cQuiet& operator=(const I2cQuiet&) = delete;
};

// Source column for output column x, mirrored or not.
inline int src_x(int x, int src_w) { return kMirror ? src_w - 1 - x : x; }

void copy_still(const std::uint16_t* src, std::vector<std::uint16_t>& out)
{
    out.resize(static_cast<std::size_t>(kStillW) * kStillH);
    for (int y = 0; y < kStillH; ++y) {
        const std::uint16_t* s = src + static_cast<std::size_t>(kFlip ? kStillH - 1 - y : y) * kStillW;
        std::uint16_t* d = out.data() + static_cast<std::size_t>(y) * kStillW;
        if (kMirror) {
            for (int x = 0; x < kStillW; ++x) d[x] = s[kStillW - 1 - x];
        } else {
            std::memcpy(d, s, kStillW * sizeof(std::uint16_t));
        }
    }
}

// 2:1 point sample of a VGA frame into a 320 x 240 preview.
void downsample(const std::uint16_t* src, std::uint16_t* dst)
{
    for (int y = 0; y < kPreviewH; ++y) {
        const int sy = (kFlip ? kPreviewH - 1 - y : y) * 2;
        const std::uint16_t* s = src + static_cast<std::size_t>(sy) * kStillW;
        std::uint16_t* d = dst + static_cast<std::size_t>(y) * kPreviewW;
        for (int x = 0; x < kPreviewW; ++x) d[x] = s[src_x(x, kPreviewW) * 2];
    }
}

void worker(void*)
{
    std::uint32_t window_start = now_ms();
    int frames = 0;
    while (!g_stop.load()) {
        camera_fb_t* fb = esp_camera_fb_get();
        if (fb == nullptr) {
            ESP_LOGW(kTag, "no frame");
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (fb->format == PIXFORMAT_RGB565 && fb->width == kPreviewW && fb->height == kPreviewH) {
            // Preview mode: the frame is the preview, mirrored on the way.
            const auto* px = reinterpret_cast<const std::uint16_t*>(fb->buf);
            std::uint16_t* dst = g_preview[1 - g_front];
            for (int y = 0; y < kPreviewH; ++y) {
                const std::uint16_t* s = px + static_cast<std::size_t>(kFlip ? kPreviewH - 1 - y : y) * kPreviewW;
                std::uint16_t* d = dst + static_cast<std::size_t>(y) * kPreviewW;
                if (kMirror) {
                    for (int x = 0; x < kPreviewW; ++x) d[x] = s[kPreviewW - 1 - x];
                } else {
                    std::memcpy(d, s, kPreviewW * sizeof(std::uint16_t));
                }
            }
            {
                std::lock_guard lock{g_mutex};
                g_front = 1 - g_front;
                ++g_seq;
            }
            ++frames;
        } else if (fb->format == PIXFORMAT_RGB565 && fb->width == kStillW && fb->height == kStillH) {
            const auto* px = reinterpret_cast<const std::uint16_t*>(fb->buf);
            if (g_settle.load() > 0) {
                g_settle.fetch_sub(1);
            } else {
                std::lock_guard lock{g_mutex};
                if (g_still_out != nullptr) {
                    copy_still(px, *g_still_out);
                    g_still_out = nullptr;
                    xSemaphoreGive(g_still_done);
                }
            }
            downsample(px, g_preview[1 - g_front]); // only this task writes the back buffer
            {
                std::lock_guard lock{g_mutex};
                g_front = 1 - g_front;
                ++g_seq;
            }
            ++frames;
        }
        esp_camera_fb_return(fb);
        if (const std::uint32_t t = now_ms(); t - window_start >= 2000) {
            ESP_LOGI(kTag, "%s: %d frames in %u ms", g_full.load() ? "full" : "preview", frames,
                     static_cast<unsigned>(t - window_start));
            g_fps.store(frames * 1000.0f / static_cast<float>(t - window_start));
            window_start = t;
            frames = 0;
        }
    }
    xSemaphoreGive(g_worker_done);
    vTaskDeleteWithCaps(nullptr);
}

void set_error(std::string e)
{
    ESP_LOGW(kTag, "%s", e.c_str());
    std::lock_guard lock{g_mutex};
    g_error = std::move(e);
}

// Call with the bus quiet, right after esp_camera_init. The write is read
// back and repeated: when it's lost, full-size frames never arrive (the
// sensor outruns the driver) and the shot is missed.
void slow_pclk()
{
    sensor_t* s = esp_camera_sensor_get();
    if (s == nullptr) return;
    for (int attempt = 0; attempt < 5; ++attempt) {
        const int wrote = s->set_reg(s, kRegClkDiv, 0xff, kClkDiv);
        const int now = s->get_reg(s, kRegClkDiv, 0xff);
        if (wrote == 0 && now == kClkDiv) {
            if (attempt > 0) ESP_LOGW(kTag, "clock divider took %d tries", attempt + 1);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    ESP_LOGW(kTag, "clock divider not set");
}

camera_config_t make_config(pixformat_t format, framesize_t size, int fb_count)
{
    camera_config_t cfg{};
    cfg.pin_pwdn = -1;
    cfg.pin_reset = -1;
    cfg.pin_xclk = -1;
    // SCCB on the already-running internal I2C bus (lgfx's port-1 handle).
    cfg.pin_sccb_sda = -1;
    cfg.pin_sccb_scl = -1;
    cfg.sccb_i2c_port = static_cast<int>(m5::In_I2C.getPort());
    cfg.pin_d7 = kPinD[7];
    cfg.pin_d6 = kPinD[6];
    cfg.pin_d5 = kPinD[5];
    cfg.pin_d4 = kPinD[4];
    cfg.pin_d3 = kPinD[3];
    cfg.pin_d2 = kPinD[2];
    cfg.pin_d1 = kPinD[1];
    cfg.pin_d0 = kPinD[0];
    cfg.pin_vsync = kPinVsync;
    cfg.pin_href = kPinHref;
    cfg.pin_pclk = kPinPclk;
    cfg.xclk_freq_hz = 20'000'000; // required field; inert with pin_xclk = -1
    cfg.ledc_timer = LEDC_TIMER_0;
    cfg.ledc_channel = LEDC_CHANNEL_0;
    cfg.pixel_format = format;
    cfg.frame_size = size;
    cfg.jpeg_quality = 0;
    cfg.fb_count = fb_count;
    cfg.fb_location = CAMERA_FB_IN_PSRAM;
    cfg.grab_mode = CAMERA_GRAB_LATEST;
    return cfg;
}

// Brings the driver up in one of its two modes (call with it down).
esp_err_t open_driver(bool full)
{
    const camera_config_t cfg = make_config(PIXFORMAT_RGB565, full ? FRAMESIZE_VGA : FRAMESIZE_QVGA, 2);
    const esp_err_t err = esp_camera_init(&cfg);
    if (err == ESP_OK && full) slow_pclk(); // only the full size outruns the driver
    return err;
}

bool start_worker()
{
    g_stop.store(false);
    xSemaphoreTake(g_worker_done, 0);
    return spawn_task(worker, "cam", 8192, nullptr, 4, 0); // core 0: core 1 is the screen's
}

} // namespace

void init(SharedState& state)
{
    g_state = &state;
    g_still_done = xSemaphoreCreateBinary();
    g_worker_done = xSemaphoreCreateBinary();
}

bool start()
{
    if (g_running.load()) return true;
    if (g_state == nullptr) return false;

    const std::size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (largest < kMinDmaLargest) {
        set_error("Not enough memory for the camera");
        return false;
    }
    for (auto& p : g_preview) {
        if (p == nullptr) {
            p = static_cast<std::uint16_t*>(heap_caps_calloc(kPreviewW * kPreviewH, sizeof(std::uint16_t),
                                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        }
        if (p == nullptr) {
            set_error("Not enough memory for the preview");
            return false;
        }
    }

    esp_err_t err;
    {
        I2cQuiet quiet;
        err = open_driver(false);
    }
    if (err != ESP_OK) {
        set_error(err == ESP_ERR_NOT_FOUND ? "No camera found" : "Camera didn't start");
        ESP_LOGE(kTag, "esp_camera_init: %s", esp_err_to_name(err));
        return false;
    }
    g_full.store(false);

    if (!start_worker()) {
        I2cQuiet quiet;
        esp_camera_deinit();
        set_error("Camera task didn't start");
        return false;
    }
    {
        std::lock_guard lock{g_mutex};
        g_error.clear();
    }
    g_running.store(true);
    ESP_LOGI(kTag, "started (preview 320x240 RGB565); INT largest was %u", static_cast<unsigned>(largest));
    heap_checkpoint("camera");
    return true;
}

void stop()
{
    if (!g_running.load()) return;
    g_stop.store(true);
    if (xSemaphoreTake(g_worker_done, pdMS_TO_TICKS(2000)) != pdTRUE) {
        ESP_LOGE(kTag, "worker didn't stop; leaving the driver up");
        return;
    }
    {
        std::lock_guard lock{g_mutex};
        if (g_still_out != nullptr) { // a capture waiting on a frame that won't come
            g_still_out = nullptr;
            xSemaphoreGive(g_still_done);
        }
    }
    {
        I2cQuiet quiet;
        esp_camera_deinit();
    }
    g_running.store(false);
    g_fps.store(0.0f);
    ESP_LOGI(kTag, "stopped");
}

bool set_full(bool full)
{
    if (!g_running.load()) return false;
    if (g_full.load() == full) return true;
    const std::uint32_t t0 = now_ms();
    g_stop.store(true);
    if (xSemaphoreTake(g_worker_done, pdMS_TO_TICKS(2000)) != pdTRUE) {
        ESP_LOGE(kTag, "worker didn't stop; staying in %s", full ? "preview" : "full");
        g_stop.store(false);
        return false;
    }
    esp_err_t err;
    {
        I2cQuiet quiet;
        esp_camera_deinit();
        err = open_driver(full);
    }
    if (err != ESP_OK || !start_worker()) {
        if (err == ESP_OK) {
            I2cQuiet quiet;
            esp_camera_deinit();
        }
        g_running.store(false);
        set_error("Camera didn't restart");
        return false;
    }
    g_full.store(full);
    g_settle.store(full ? 2 : 0);
    ESP_LOGI(kTag, "now %s (%u ms)", full ? "full 640x480" : "preview 320x240", static_cast<unsigned>(now_ms() - t0));
    return true;
}

bool running() { return g_running.load(); }

std::string last_error()
{
    std::lock_guard lock{g_mutex};
    return g_error;
}

bool take_preview(std::uint16_t* dst, std::uint32_t& seq)
{
    std::lock_guard lock{g_mutex};
    if (!g_running.load() || g_seq == seq || g_preview[g_front] == nullptr) return false;
    std::memcpy(dst, g_preview[g_front], kPreviewW * kPreviewH * sizeof(std::uint16_t));
    seq = g_seq;
    return true;
}

bool capture_still(std::vector<std::uint16_t>& out, std::uint32_t timeout_ms)
{
    if (!g_running.load()) return false;
    if (!g_full.load() && !set_full(true)) return false; // not switched ahead of time: do it now
    xSemaphoreTake(g_still_done, 0);
    {
        std::lock_guard lock{g_mutex};
        g_still_out = &out;
    }
    if (xSemaphoreTake(g_still_done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        std::lock_guard lock{g_mutex};
        g_still_out = nullptr;
        return false;
    }
    return out.size() == static_cast<std::size_t>(kStillW) * kStillH;
}

float fps() { return g_fps.load(); }

std::string grab_raw(const RawOptions& opt, std::vector<std::uint8_t>& out, RawInfo& info)
{
    if (g_running.load()) return "camera is in use";
    if (g_state == nullptr) return "not initialised";
    const bool was_psram = esp_camera_get_psram_mode();
    esp_camera_set_psram_mode(opt.psram_dma);
    const camera_config_t cfg = make_config(opt.format, opt.size, 1);
    esp_err_t err;
    {
        I2cQuiet quiet;
        err = esp_camera_init(&cfg);
        if (err == ESP_OK) slow_pclk();
    }
    std::string e;
    if (err != ESP_OK) {
        e = std::string{"esp_camera_init: "} + esp_err_to_name(err);
    } else {
        sensor_t* s = esp_camera_sensor_get();
        if (s != nullptr) {
            info.pid = s->id.PID;
            if (opt.set_reg >= 0) {
                I2cQuiet quiet;
                s->set_reg(s, opt.set_reg, 0xff, opt.set_val);
            }
            if (opt.reg >= 0) {
                I2cQuiet quiet;
                info.reg_value = s->get_reg(s, opt.reg, 0xff);
            }
        }
        const std::uint32_t t0 = now_ms();
        int got = 0;
        for (int i = 0; i < opt.skip + 1; ++i) {
            camera_fb_t* fb = esp_camera_fb_get();
            if (fb == nullptr) continue;
            ++got;
            if (i == opt.skip) {
                info.width = static_cast<int>(fb->width);
                info.height = static_cast<int>(fb->height);
                info.format = static_cast<int>(fb->format);
                out.assign(fb->buf, fb->buf + fb->len);
            }
            esp_camera_fb_return(fb);
        }
        info.frames = got;
        info.ms = now_ms() - t0;
        if (out.empty()) e = "no frame";
        I2cQuiet quiet;
        esp_camera_deinit();
    }
    esp_camera_set_psram_mode(was_psram);
    return e;
}

} // namespace stackchan::app::camera
