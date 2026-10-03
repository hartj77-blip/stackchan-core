// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "head_screen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include <esp_timer.h>

#include "head.hpp"
#include "screens.hpp"
#include "ui_theme/theme.hpp"

// The Head app. The screen is on the head, so nothing here may depend on the
// screen holding still under a finger:
//   - the pad aims: dragging moves a target ring only, and the head goes
//     there when the finger lifts;
//   - the arrows nudge on a tap and keep turning while held (until release,
//     wherever the finger has slid to).
// Moving it here locks it there (head::Source::User) until moved here again;
// the mode switch along the bottom sets Off / Random / Locked. Home (header)
// saves where it's pointing now as the resting or wake-up point.
namespace stackchan::app::head_ui {

namespace {

using screens::hit;
using screens::kContentY;
using screens::kH;
using screens::kW;

SharedState* g_state = nullptr;

std::uint32_t now_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

// Home points: save where the head points now as the resting / wake-up point.
class HomeScreen final : public screens::Screen {
public:
    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        const bool flash_over = saved_ != -1 && now - saved_ms_ > 1500;
        if (flash_over) saved_ = -1;
        if (!take_dirty() && !flash_over && now - last_ms_ < 500) return false;
        last_ms_ = now;
        const bool off = head::mode() == head::Mode::Off;

        ui::skin().background(cv);
        screens::Header hdr;
        hdr.title = "Home points";
        hdr.icon = "head";
        hdr.back = true;
        screens::draw_header(cv, hdr);

        for (int i = 0; i < 2; ++i) {
            const auto which = static_cast<head::Home>(i);
            const int y = card_y(i);
            cv.fillRoundRect(4, y, kW - 8, kCardH, 10, screens::tc(cv, ui::Ink::Surface2, cv.color565(36, 40, 50)));
            cv.setTextDatum(lgfx::textdatum_t::top_left);
            cv.setFont(screens::tf(ui::Font::Title, &fonts::Font4));
            cv.setTextColor(screens::tc(cv, ui::Ink::Text, cv.color565(240, 240, 245)));
            cv.drawString(i == 0 ? "Resting" : "Wake-up", 12, y + 6);
            cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
            cv.setTextColor(screens::tc(cv, ui::Ink::Dim, cv.color565(150, 155, 170)));
            cv.drawString(i == 0 ? "At boot, and asleep" : "Alarm, and waking", 12, y + 34);
            const auto pose = head::home(which);
            cv.setTextColor(pose ? screens::tc(cv, ui::Ink::Ok, cv.color565(120, 200, 150)) : screens::tc(cv, ui::Ink::Dim, cv.color565(110, 115, 125)));
            cv.drawString(pose ? describe(*pose).c_str() : "Not set", 12, y + 56);

            const auto on = screens::tc(cv, ui::Ink::Accent, cv.color565(50, 130, 200)), dim = screens::tc(cv, ui::Ink::Surface, cv.color565(50, 54, 64));
            screens::draw_button(cv, kBtnX, y + 6, kBtnW, kBtnH, saved_ == i ? "Saved" : "Save here",
                                 off ? dim : saved_ == i ? screens::tc(cv, ui::Ink::Ok, cv.color565(60, 150, 90)) : on);
            screens::draw_button(cv, kBtnX, y + 12 + kBtnH, kBtnW, kBtnH, "Go", off || !pose ? dim : screens::tc(cv, ui::Ink::Surface2, cv.color565(55, 60, 75)));
        }
        if (off) {
            cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
            cv.setTextDatum(lgfx::textdatum_t::middle_center);
            cv.setTextColor(screens::tc(cv, ui::Ink::Warn, cv.color565(235, 200, 90)));
            cv.drawString("Head is off: choose Random or Locked", kW / 2, kH - 10);
        }
        return true;
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (screens::hit_back(x, y)) {
            screens::remove(*this);
            return;
        }
        if (head::mode() == head::Mode::Off) return;
        for (int i = 0; i < 2; ++i) {
            const auto which = static_cast<head::Home>(i);
            const int cy = card_y(i);
            if (hit(x, y, kBtnX - 4, cy + 2, kBtnW + 8, kBtnH + 6)) {
                head::set_home(which, head::Pose{head::yaw(), head::pitch()});
                saved_ = i;
                saved_ms_ = now_ms();
            } else if (hit(x, y, kBtnX - 4, cy + 8 + kBtnH, kBtnW + 8, kBtnH + 8)) {
                (void)head::go_home(which);
            } else {
                continue;
            }
            mark_dirty();
            return;
        }
    }

private:
    static constexpr int kCardH = 96, kBtnW = 112, kBtnH = 38, kBtnX = kW - 8 - kBtnW - 6;
    static int card_y(int i) { return kContentY + i * (kCardH + 2); }

    // "20° left, 15° up" as the viewer facing the robot sees it.
    static std::string describe(const head::Pose& p)
    {
        float vx = 0.5f, vy = 0.5f;
        head::pose_to_view(p.yaw, 0, vx, vy);
        const int turn = static_cast<int>(std::lround(std::fabs(p.yaw)));
        const int up = static_cast<int>(std::lround(p.pitch - static_cast<float>(head::limits().pitch_min_deg)));
        char buf[40];
        if (turn == 0) std::snprintf(buf, sizeof(buf), "Ahead, %d deg up", up);
        else std::snprintf(buf, sizeof(buf), "%d deg %s, %d deg up", turn, vx < 0.5f ? "left" : "right", up);
        return buf;
    }

    std::uint32_t last_ms_ = 0;
    int saved_ = -1; // card showing "Saved" for a moment
    std::uint32_t saved_ms_ = 0;
};

HomeScreen g_home;

class HeadScreen final : public screens::Screen {
public:
    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        // Mode, pose and the audio pause can change from elsewhere (quick
        // panel, voice, a song starting): check twice a second.
        // Held arrow: after a short pause, keep turning (~40 deg/s at the render rate).
        if (hold_ != head::Preset::Center && now - hold_since_ > kHoldDelayMs && now - last_step_ >= kStepMs) {
            last_step_ = now;
            step(kHoldStepDeg);
        }
        if (!take_dirty() && now - last_ms_ < 500) return false;
        last_ms_ = now;
        const head::Mode mode = head::mode();
        const bool off = mode == head::Mode::Off;

        ui::skin().background(cv);
        screens::Header hdr;
        hdr.title = "Head";
        hdr.icon = "head";
        hdr.back = screens::has_below(*this); // opened from Settings
        hdr.action = "Home";
        screens::draw_header(cv, hdr);

        // Pad: where the head points, as you look at the robot.
        const auto pad_bg = off ? screens::tc(cv, ui::Ink::Surface, cv.color565(30, 32, 38)) : screens::tc(cv, ui::Ink::Surface2, cv.color565(36, 42, 58));
        cv.fillRoundRect(kPadX, kPadY, kPadW, kPadH, 12, pad_bg);
        const auto grid = off ? screens::tc(cv, ui::Ink::Border, cv.color565(44, 46, 54)) : screens::tc(cv, ui::Ink::Border, cv.color565(58, 66, 88));
        cv.fillRect(kPadX + kPadW / 2, kPadY + 8, 1, kPadH - 16, grid);
        cv.fillRect(kPadX + 8, kPadY + kPadH / 2, kPadW - 16, 1, grid);
        if (off) {
            cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
            cv.setTextDatum(lgfx::textdatum_t::middle_center);
            cv.setTextColor(screens::tc(cv, ui::Ink::Dim, cv.color565(150, 155, 170)));
            cv.drawString("Head is off", kPadX + kPadW / 2, kPadY + kPadH / 2 - 10);
            cv.drawString("Choose Random or Locked", kPadX + kPadW / 2, kPadY + kPadH / 2 + 10);
        } else {
            // Solid dot: where the head is pointed. Ring: where you're aiming.
            float fx = 0.5f, fy = 0.5f;
            head::pose_to_view(head::yaw(), head::pitch(), fx, fy);
            cv.fillCircle(pad_x(fx), pad_y(fy), 11, screens::tc(cv, ui::Ink::Accent, cv.color565(90, 160, 240)));
            cv.fillCircle(pad_x(fx), pad_y(fy), 4, screens::tc(cv, ui::Ink::Text, cv.color565(240, 245, 250)));
            if (aiming_) {
                const int ax = pad_x(aim_x_), ay = pad_y(aim_y_);
                cv.fillCircle(ax, ay, 16, screens::tc(cv, ui::Ink::Warn, cv.color565(250, 200, 90)));
                cv.fillCircle(ax, ay, 12, pad_bg);
                cv.fillRect(ax - 1, ay - 20, 3, 8, screens::tc(cv, ui::Ink::Warn, cv.color565(250, 200, 90)));
                cv.fillRect(ax - 1, ay + 13, 3, 8, screens::tc(cv, ui::Ink::Warn, cv.color565(250, 200, 90)));
                cv.fillRect(ax - 20, ay - 1, 8, 3, screens::tc(cv, ui::Ink::Warn, cv.color565(250, 200, 90)));
                cv.fillRect(ax + 13, ay - 1, 8, 3, screens::tc(cv, ui::Ink::Warn, cv.color565(250, 200, 90)));
            }
        }

        // Direction pad.
        const auto btn = off ? screens::tc(cv, ui::Ink::Surface, cv.color565(38, 40, 48)) : screens::tc(cv, ui::Ink::Surface2, cv.color565(55, 60, 75));
        const auto fg = off ? screens::tc(cv, ui::Ink::Dim, cv.color565(100, 104, 115)) : screens::tc(cv, ui::Ink::Text, cv.color565(240, 240, 245));
        for (const auto& b : kButtons) {
            cv.fillRoundRect(b.x, b.y, b.w, b.h, 10, btn);
            if (b.preset == head::Preset::Center) {
                cv.fillCircle(b.x + b.w / 2, b.y + b.h / 2, 7, fg);
            } else {
                const int cx = b.x + b.w / 2, cy = b.y + b.h / 2;
                switch (b.preset) {
                case head::Preset::Up: cv.fillTriangle(cx, cy - 8, cx - 10, cy + 6, cx + 10, cy + 6, fg); break;
                case head::Preset::Down: cv.fillTriangle(cx, cy + 8, cx - 10, cy - 6, cx + 10, cy - 6, fg); break;
                case head::Preset::Left: cv.fillTriangle(cx - 8, cy, cx + 6, cy - 10, cx + 6, cy + 10, fg); break;
                case head::Preset::Right: cv.fillTriangle(cx + 8, cy, cx - 6, cy - 10, cx - 6, cy + 10, fg); break;
                default: break;
                }
            }
        }

        // One status line under the pad buttons.
        const char* status = off                          ? "Servos off"
                             : !head::ready()             ? "Waking up..."
                             : head::paused_for_audio()   ? "Waits for sound"
                             : aiming_                    ? "Lift to go there"
                             : mode == head::Mode::Locked ? "Stays put"
                                                          : "Looks around";
        cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(head::paused_for_audio() && !off ? screens::tc(cv, ui::Ink::Warn, cv.color565(235, 200, 90)) : screens::tc(cv, ui::Ink::Dim, cv.color565(150, 155, 170)));
        cv.setClipRect(kPadX + kPadW + 4, kStatusY - 10, kW - kPadX - kPadW - 6, 20);
        cv.drawString(status, (kPadX + kPadW + kW) / 2, kStatusY);
        cv.clearClipRect();

        static const char* const kModes[] = {"Off", "Random", "Locked"};
        screens::draw_segmented(cv, kSegX, kSegY, kSegW, kSegH, kModes, 3, static_cast<int>(mode),
                                screens::tc(cv, ui::Ink::Accent, cv.color565(50, 120, 200)));
        return true;
    }

    // Touches that follow the finger: aiming on the pad, holding an arrow.
    bool wants_drag(int x, int y) const override
    {
        if (head::mode() == head::Mode::Off) return false;
        return hit(x, y, kPadX, kPadY, kPadW, kPadH) || button_at(x, y) != nullptr;
    }
    void on_press(int x, int y) override
    {
        if (const Btn* b = button_at(x, y); b != nullptr) {
            if (b->preset == head::Preset::Center) {
                (void)head::look(head::Preset::Center, head::Source::User);
                mark_dirty();
                return;
            }
            hold_ = b->preset;
            hold_since_ = now_ms();
            last_step_ = hold_since_;
            g_state->servo_speed_override.store(500); // keep up with the steps
            step(kTapStepDeg);                        // a tap is one nudge
            return;
        }
        aiming_ = true;
        on_drag(x, y);
    }
    void on_drag(int x, int y) override
    {
        if (!aiming_) return; // a held arrow ignores where the finger slides
        aim_x_ = std::clamp(static_cast<float>(x - kPadX - kInset) / (kPadW - 2 * kInset), 0.0f, 1.0f);
        aim_y_ = std::clamp(static_cast<float>(y - kPadY - kInset) / (kPadH - 2 * kInset), 0.0f, 1.0f);
        mark_dirty();
    }
    void on_release(int, int) override
    {
        if (aiming_) {
            aiming_ = false;
            float yaw = 0, pitch = 0;
            head::view_to_pose(aim_x_, aim_y_, yaw, pitch);
            (void)head::set_pose(yaw, pitch, head::Source::User);
        }
        if (hold_ != head::Preset::Center) {
            hold_ = head::Preset::Center;
            g_state->servo_speed_override.store(0);
        }
        mark_dirty();
    }

    void on_tap(int x, int y) override
    {
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (screens::has_below(*this) && screens::hit_back(x, y)) {
            screens::remove(*this);
            return;
        }
        if (screens::hit_header_action(x, y)) {
            screens::push(g_home);
            return;
        }
        if (const int m = screens::hit_segment(x, y, kSegX, kSegY, kSegW, kSegH, 3); m >= 0) {
            head::set_mode(static_cast<head::Mode>(m));
            mark_dirty();
            return;
        }
    }

private:
    static constexpr int kPadX = 6, kPadY = kContentY, kPadW = 170, kPadH = 146;
    static constexpr int kSegX = 6, kSegY = kPadY + kPadH + 6, kSegW = kW - 12, kSegH = kH - 4 - kSegY;
    // D-pad in the right column: up / left centre right / down.
    static constexpr int kBtn = 38, kGap = 4;
    static constexpr int kColX = kPadX + kPadW + 8, kColW = kW - 6 - kColX; // 130
    static constexpr int kMidX = kColX + (kColW - kBtn) / 2;
    static constexpr int kStatusY = kPadY + 3 * (kBtn + kGap) + 10;
    struct Btn {
        int x, y, w, h;
        head::Preset preset;
    };
    static constexpr Btn kButtons[] = {
        {kMidX, kPadY, kBtn, kBtn, head::Preset::Up},
        {kMidX - kBtn - kGap, kPadY + kBtn + kGap, kBtn, kBtn, head::Preset::Left},
        {kMidX, kPadY + kBtn + kGap, kBtn, kBtn, head::Preset::Center},
        {kMidX + kBtn + kGap, kPadY + kBtn + kGap, kBtn, kBtn, head::Preset::Right},
        {kMidX, kPadY + 2 * (kBtn + kGap), kBtn, kBtn, head::Preset::Down},
    };

    static constexpr int kInset = 12;
    static constexpr float kTapStepDeg = 5.0f, kHoldStepDeg = 3.0f;
    static constexpr std::uint32_t kHoldDelayMs = 350, kStepMs = 40;

    static int pad_x(float f) { return kPadX + kInset + static_cast<int>(f * (kPadW - 2 * kInset)); }
    static int pad_y(float f) { return kPadY + kInset + static_cast<int>(f * (kPadH - 2 * kInset)); }

    static const Btn* button_at(int x, int y)
    {
        for (const auto& b : kButtons) {
            if (hit(x, y, b.x - 2, b.y - 2, b.w + 4, b.h + 4)) return &b;
        }
        return nullptr;
    }

    // Move the head `deg` in the held direction, as the viewer sees it.
    void step(float deg)
    {
        float x = 0.5f, y = 0.5f;
        head::pose_to_view(head::yaw(), head::pitch(), x, y);
        float yaw = 0, pitch = 0;
        head::view_to_pose(x, y, yaw, pitch); // current pose, clamped to the range
        const ServoLimits l = head::limits();
        // Degrees -> view units along each axis, so steps are even everywhere.
        const float dx = deg / std::max(1, l.yaw_max_deg - l.yaw_min_deg);
        const float dy = deg / std::max(1, l.pitch_max_deg - l.pitch_min_deg);
        switch (hold_) {
        case head::Preset::Left: x -= dx; break;
        case head::Preset::Right: x += dx; break;
        case head::Preset::Up: y -= dy; break;
        case head::Preset::Down: y += dy; break;
        default: return;
        }
        head::view_to_pose(std::clamp(x, 0.0f, 1.0f), std::clamp(y, 0.0f, 1.0f), yaw, pitch);
        (void)head::set_pose(yaw, pitch, head::Source::User);
        mark_dirty();
    }

    std::uint32_t last_ms_ = 0;
    bool aiming_ = false;
    float aim_x_ = 0.5f, aim_y_ = 0.5f;
    head::Preset hold_ = head::Preset::Center; // Center = nothing held
    std::uint32_t hold_since_ = 0, last_step_ = 0;
};

HeadScreen g_screen;

} // namespace

void init(SharedState& state)
{
    g_state = &state;
}

void open()
{
    screens::push(g_screen);
}

} // namespace stackchan::app::head_ui
