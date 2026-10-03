// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "render_task.hpp"
#include "task_util.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

#include <esp_log.h>
#include <esp_psram.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "app_launcher.hpp"
#include "avatar/avatar.hpp"
#include "avatar/canvas.hpp"
#include "avatar/canvas_m5gfx.hpp"
#include "face_config.hpp"
#include "ui_theme/theme.hpp"
#include "hud.hpp"
#include "screens.hpp"

namespace stackchan::app {

namespace {

constexpr const char* kTag = "render";
constexpr TickType_t kPeriodTicks = pdMS_TO_TICKS(33);

using avatar::RichCanvas;

// Battery gauge overlay, composited into the frame just before present (same
// frame as the face — drawing after present flickers). `pct` is 0..100; values
// < 0 are filtered out by the caller. Wrapped in a group so the direct strategy
// composites it off-screen.
void draw_battery_gauge(RichCanvas& canvas, int pct)
{
    constexpr int x = 6, y = 6, w = 34, h = 16; // battery body
    constexpr int nub_w = 3, nub_h = 6;          // positive terminal nub
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    const std::uint16_t white = canvas.color565(235, 235, 235);
    const std::uint16_t black = canvas.color565(0, 0, 0);
    const std::uint16_t fill = pct >= 50 ? canvas.color565(80, 220, 120)
                              : (pct >= 20 ? canvas.color565(235, 200, 90)
                                           : canvas.color565(230, 110, 110));

    canvas.begin_group(x - 1, y - 1, w + nub_w + 44, h + 2);
    // Backing panel behind the icon + text so it stays legible over the face.
    canvas.fillRect(x - 1, y - 1, w + nub_w + 44, h + 2, black);
    // Body outline + terminal.
    canvas.drawRoundRect(x, y, w, h, 2, white);
    canvas.fillRect(x + w, y + (h - nub_h) / 2, nub_w, nub_h, white);
    // Charge fill proportional to percent.
    const int inner_w = w - 4;
    const int filled = (inner_w * pct + 50) / 100;
    if (filled > 0) {
        canvas.fillRect(x + 2, y + 2, filled, h - 4, fill);
    }
    // Percent text to the right of the icon.
    char label[8];
    std::snprintf(label, sizeof(label), "%d%%", pct);
    canvas.setTextDatum(lgfx::textdatum_t::middle_left);
    canvas.setTextColor(white, black);
    canvas.setTextSize(1);
    canvas.drawString(label, x + w + nub_w + 4, y + h / 2);
    canvas.end_group();
}

// Screenshot hand-off: the requester sets g_snap_req and waits on
// g_snap_done; the render task copies its framebuffer at the top of a loop.
std::atomic<bool> g_snap_req{false};
SemaphoreHandle_t g_snap_done = nullptr;
std::vector<std::uint16_t>* g_snap_out = nullptr;
int g_snap_w = 0, g_snap_h = 0;

void render_task_entry(void* arg)
{
    auto& args = *static_cast<RenderTaskArgs*>(arg);
    M5GFX& display = *args.display;
    SharedState* state = args.state;

    // The drawing strategy (= how the system reaches the panel) is owned here
    // (main), not by the avatar / on-device UI — they render through the
    // abstract Canvas. Chosen at runtime by PSRAM availability:
    //   - PSRAM present: BufferedCanvas — one full-screen sprite, pushed once.
    //   - PSRAM absent:  DirectCanvas   — draw to the panel + small scratch.
    // Both objects are cheap to construct (no buffer until used), so we hold
    // both and bind the base reference to the chosen one.
    // Canvas dims follow the display at runtime (CoreS3 = 320x240,
    // AtomS3R = 128x128) so the avatar / device-UI / balloon all adapt
    // without per-board ifdefs.
    const std::int32_t canvas_w = display.width();
    const std::int32_t canvas_h = display.height();
    avatar::BufferedCanvas buffered{display};
    avatar::DirectCanvas direct{display};
    avatar::RichCanvas* cv = nullptr;
    if (esp_psram_get_size() > 0 && buffered.begin(canvas_w, canvas_h)) {
        cv = &buffered;
        ESP_LOGI(kTag, "PSRAM detected: buffered full-screen framebuffer (%dx%d)",
                 static_cast<int>(canvas_w), static_cast<int>(canvas_h));
    } else {
        direct.begin();
        cv = &direct;
        ESP_LOGI(kTag, "no PSRAM framebuffer: direct + partial-buffer rendering (%dx%d)",
                 static_cast<int>(canvas_w), static_cast<int>(canvas_h));
    }
    RichCanvas& canvas = *cv;

    avatar::Avatar avatar;
    // A theme with its own character (WinXP's paperclip, Mac's orb) draws the
    // face; the others leave it to the robot's face.
    avatar.set_face_painter([state](RichCanvas& cv, const avatar::DrawContext& ctx) {
        ui::FaceView v;
        v.expression = static_cast<int>(ctx.expression);
        v.gaze_x = ctx.gaze_horizontal;
        v.gaze_y = ctx.gaze_vertical;
        v.eye_open = ctx.eye_open_ratio;
        v.mouth_open = ctx.mouth_open_ratio;
        v.breath = ctx.breath;
        v.now_ms = ctx.now_ms;
        v.listening = state->conversation_status.load(std::memory_order_relaxed) == ConvStatus::Listening;
        return ui::skin().face(cv, v);
    });

    int last_expression = -1;
    std::uint32_t last_balloon_version = 0;
    std::uint32_t last_face_config_version = 0;
    std::uint32_t last_theme_version = 0;
    std::uint32_t last_face_bytecode_version = 0;
    std::string balloon_scratch;
    bool balloon_pending = false;
    bool ui_was_active = false;

    for (;;) {
        const std::uint32_t now_ms = static_cast<std::uint32_t>(esp_timer_get_time() / 1000);

        if (g_snap_req.exchange(false)) {
            if (const std::uint16_t* fb = canvas.framebuffer(); fb != nullptr && g_snap_out != nullptr) {
                g_snap_out->assign(fb, fb + canvas_w * canvas_h);
                g_snap_w = canvas_w;
                g_snap_h = canvas_h;
            }
            xSemaphoreGive(g_snap_done);
        }

        // On-device overlays (the tabbed settings UI and the swipe-open app
        // launcher) take over the display while shown. The settings UI wins
        // over the launcher (an app card can open it). Both render lazily and
        // return whether they repainted.
        // App screens sit above everything.
        if (screens::active()) {
            if (screens::draw(canvas, now_ms)) {
                int px, py, pw, ph;
                if (screens::take_present_rect(px, py, pw, ph)) canvas.end_frame_rect(px, py, pw, ph);
                else canvas.end_frame();
                // A repaint already took a while (video: ~70 ms); come straight
                // back for the next frame, yielding one tick for IDLE.
                ui_was_active = true;
                vTaskDelay(1);
                continue;
            }
            ui_was_active = true;
            vTaskDelay(kPeriodTicks);
            continue;
        }

        if (launcher::active()) {
            const bool repainted = launcher::draw(canvas);
            if (repainted) {
                canvas.end_frame();
            }
            ui_was_active = true;
            vTaskDelay(kPeriodTicks);
            continue;
        }
        if (ui_was_active) {
            // Returning to the avatar — force a full repaint so the direct
            // strategy clears the whole panel (UI content) before redrawing.
            ui_was_active = false;
            avatar.request_full_repaint();
            last_expression = -1; // force a fresh expression apply
        }

        // Live face-tuning updates (BLE settings UI / boot-time NVS restore).
        // Parsing the JSON here keeps it off the BLE host task's small stack.
        // The UI theme colours the face too, unless the face config sets its
        // own colours.
        const std::uint32_t face_config_version = args.state->face_config_version();
        if (face_config_version != last_face_config_version || ui::version() != last_theme_version) {
            const std::string json = args.state->snapshot_face_config();
            auto tuning = parse_face_tuning(json);
            const ui::Skin& sk = ui::skin();
            auto to565 = [](ui::Rgb c) {
                return static_cast<std::uint16_t>(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3));
            };
            if (json.find("\"face_color\"") == std::string::npos) tuning.face_color = to565(sk.face_fg());
            if (json.find("\"bg_color\"") == std::string::npos) tuning.bg_color = to565(sk.face_bg());
            avatar.set_face_tuning(tuning);
            avatar.request_full_repaint();
            last_face_config_version = face_config_version;
            last_theme_version = ui::version();
        }

        // Live face DSL bytecode swap. The HTTP / BLE upload sinks push the
        // raw .avbc into SharedState here (off the host task), and we apply it
        // — empty payload means "revert to firmware default".
        const std::uint32_t face_bc_version = args.state->face_bytecode_version();
        if (face_bc_version != last_face_bytecode_version) {
            auto bc = args.state->snapshot_face_bytecode();
            if (bc.empty()) {
                avatar.reset_face_bytecode();
            } else {
                avatar.load_face_bytecode(bc);
            }
            last_face_bytecode_version = face_bc_version;
        }

        const int expr = args.state->expression.load(std::memory_order_relaxed);
        if (expr != last_expression) {
            avatar.set_expression(static_cast<avatar::Expression>(expr));
            last_expression = expr;
        }
        avatar.set_mouth_open(args.state->mouth_open.load(std::memory_order_relaxed));

        const std::uint32_t balloon_version = args.state->balloon_version();
        if (balloon_version != last_balloon_version) {
            if (args.state->balloon_visible()) {
                std::uint32_t hold_ms = 0;
                args.state->snapshot_balloon(balloon_scratch, hold_ms);
                avatar.set_balloon_text(balloon_scratch, hold_ms);
                balloon_pending = true;
            } else {
                avatar.clear_balloon();
                balloon_pending = false;
            }
            last_balloon_version = balloon_version;
        }

        // avatar.tick() opens the frame (begin_frame) and draws the face;
        // overlays compose into the same frame; end_frame() presents.
        avatar.tick(now_ms, canvas);

        // Battery gauge overlay. Live from SharedState.
        if (state->battery_gauge_enabled.load(std::memory_order_relaxed) && !ui::skin().draws_battery()) {
            const int pct = state->battery_pct.load(std::memory_order_relaxed);
            if (pct >= 0) {
                draw_battery_gauge(canvas, pct);
            }
        }

        // Ambient assistant HUD (status chip / clock / boot hint) — same
        // frame as the face, after the gauge so the chip wins any overlap.
        hud::draw(canvas, *state, now_ms);

        canvas.end_frame();

        if (balloon_pending && avatar.is_balloon_done()) {
            balloon_pending = false;
            args.state->notify_balloon_complete();
        }

        // Use vTaskDelay (not vTaskDelayUntil) so the IDLE task on this core
        // always gets at least one tick, even if a frame ran long.
        vTaskDelay(kPeriodTicks);
    }
}

} // namespace

bool capture_screenshot(std::vector<std::uint16_t>& out, int& width, int& height, std::uint32_t timeout_ms)
{
    static std::mutex one_at_a_time;
    std::lock_guard lock{one_at_a_time};
    if (g_snap_done == nullptr) return false;
    out.clear();
    g_snap_w = g_snap_h = 0;
    g_snap_out = &out;
    xSemaphoreTake(g_snap_done, 0); // drop a stale give
    g_snap_req = true;
    const bool ok = xSemaphoreTake(g_snap_done, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
    g_snap_req = false;
    g_snap_out = nullptr;
    width = g_snap_w;
    height = g_snap_h;
    return ok && !out.empty();
}

void start_render_task(RenderTaskArgs& args)
{
    g_snap_done = xSemaphoreCreateBinary();
    // Internal-RAM stack: the frame loop is hot and PSRAM stacks cost video
    // frames (2-3 drops per 12 s measured). Uses ~2.9 KB.
    // 7 KiB: themed screens nest deeper (screen -> skin -> widgets -> lgfx
    // text and anti-aliased lines; ~3.1 KB measured), so 2 KB more than before.
    xTaskCreatePinnedToCore(render_task_entry, "render", 7168, &args, 5, nullptr, 1);
}

} // namespace stackchan::app
