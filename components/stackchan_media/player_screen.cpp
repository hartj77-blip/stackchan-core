// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "player_screen.hpp"
#include "ui_theme/theme.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <esp_timer.h>

#include "media_player.hpp"
#include "reading.hpp"
#include "screens.hpp"
#include "settings_screen.hpp"

namespace stackchan::app::media_ui {

namespace {

using screens::hit;
using screens::kBarH;
using screens::kH;
using screens::kW;

// Width/height from a baseline JPEG's SOF0 marker.
bool jpeg_size(const std::vector<std::uint8_t>& j, int& w, int& h)
{
    for (std::size_t i = 2; i + 8 < j.size();) {
        if (j[i] != 0xFF) return false;
        const std::uint8_t m = j[i + 1];
        const std::size_t len = (j[i + 2] << 8) | j[i + 3];
        if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
            h = (j[i + 5] << 8) | j[i + 6];
            w = (j[i + 7] << 8) | j[i + 8];
            return true;
        }
        i += 2 + len;
    }
    return false;
}

// Draw text word-wrapped into at most max_lines lines, centred, each line on
// a black box (readable over video). Returns the top y used.
void draw_wrapped_boxed(avatar::RichCanvas& cv, const std::string& text, int bottom_y, int max_lines)
{
    std::vector<std::string> lines;
    std::string cur;
    std::size_t i = 0;
    while (i <= text.size()) {
        std::size_t sp = text.find(' ', i);
        if (sp == std::string::npos) sp = text.size();
        const std::string word = text.substr(i, sp - i);
        const std::string trial = cur.empty() ? word : cur + " " + word;
        if (cv.textWidth(trial.c_str()) > kW - 16 && !cur.empty()) {
            lines.push_back(cur);
            cur = word;
        } else {
            cur = trial;
        }
        i = sp + 1;
    }
    if (!cur.empty()) lines.push_back(cur);
    if (static_cast<int>(lines.size()) > max_lines) lines.erase(lines.begin(), lines.end() - max_lines);
    const int lh = 20;
    int y = bottom_y - static_cast<int>(lines.size()) * lh;
    cv.setTextDatum(lgfx::textdatum_t::middle_center);
    for (const auto& l : lines) {
        const int w = cv.textWidth(l.c_str()) + 10;
        cv.fillRect((kW - w) / 2, y, w, lh, cv.color565(0, 0, 0)); // subtitles: white on black, any theme
        cv.setTextColor(cv.color565(255, 255, 255));
        cv.drawString(l.c_str(), kW / 2, y + lh / 2);
        y += lh;
    }
}

// ---- icons ----------------------------------------------------------------------
// Drawn from primitives: the bitmap fonts have no transport glyphs, and "|<" /
// ">|" in text read poorly at arm's length in the dark.

enum class Icon { Play, Pause, Prev, Next, Rewind, Forward, Back15, VolDown, VolUp, Speaker, Sun, Stop };

// A heart centred on (cx, cy), r = half its width. Not filled = an outline.
void draw_heart(avatar::RichCanvas& cv, int cx, int cy, int r, bool filled, std::uint16_t bg)
{
    const auto shape = [&](int rr, std::uint16_t c) {
        const int lobe = rr / 2 + 1;
        cv.fillCircle(cx - rr / 2, cy - rr / 4, lobe, c);
        cv.fillCircle(cx + rr / 2, cy - rr / 4, lobe, c);
        cv.fillTriangle(cx - rr, cy - rr / 8, cx + rr, cy - rr / 8, cx, cy + rr, c);
    };
    if (filled) {
        shape(r, cv.color565(235, 60, 90));
    } else {
        shape(r, cv.color565(170, 175, 190));
        shape(r - 3, bg);
    }
}

void draw_icon(avatar::RichCanvas& cv, Icon icon, int cx, int cy, std::uint16_t c)
{
    switch (icon) {
    case Icon::Play:
        cv.fillTriangle(cx - 8, cy - 13, cx - 8, cy + 13, cx + 13, cy, c);
        break;
    case Icon::Pause:
        cv.fillRect(cx - 10, cy - 12, 7, 24, c);
        cv.fillRect(cx + 3, cy - 12, 7, 24, c);
        break;
    case Icon::Prev:
        cv.fillRect(cx - 12, cy - 10, 4, 20, c);
        cv.fillTriangle(cx + 11, cy - 10, cx + 11, cy + 10, cx - 7, cy, c);
        break;
    case Icon::Next:
        cv.fillRect(cx + 8, cy - 10, 4, 20, c);
        cv.fillTriangle(cx - 11, cy - 10, cx - 11, cy + 10, cx + 7, cy, c);
        break;
    case Icon::Rewind:
    case Icon::Back15:
    case Icon::Forward: {
        // Double chevron over the seconds it skips.
        const int d = icon == Icon::Forward ? 1 : -1;
        for (int k = 0; k < 2; ++k) {
            const int tip = cx + d * (k == 0 ? 2 : 13), base = tip - d * 11;
            cv.fillTriangle(base, cy - 15, base, cy + 1, tip, cy - 7, c);
        }
        cv.setFont(screens::tf(ui::Font::Body, &fonts::Font2));
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.setTextColor(c);
        cv.drawString(icon == Icon::Back15 ? "15" : "30", cx, cy + 12);
        break;
    }
    case Icon::VolDown:
    case Icon::VolUp:
        // Speaker, then a minus / plus.
        cv.fillRect(cx - 15, cy - 4, 5, 9, c);
        cv.fillTriangle(cx - 12, cy, cx - 3, cy - 10, cx - 3, cy + 10, c);
        cv.fillRect(cx + 2, cy - 1, 12, 3, c);
        if (icon == Icon::VolUp) cv.fillRect(cx + 6, cy - 6, 3, 13, c);
        break;
    case Icon::Sun: // screen brightness
        for (int k = 0; k < 8; ++k) {
            static constexpr int kRx[] = {0, 8, 11, 8, 0, -8, -11, -8}, kRy[] = {-11, -8, 0, 8, 11, 8, 0, -8};
            cv.fillCircle(cx + kRx[k], cy + kRy[k], 2, c);
        }
        cv.fillCircle(cx, cy, 6, c);
        break;
    case Icon::Speaker: // speaker and two sound waves
        cv.fillRect(cx - 13, cy - 4, 6, 9, c);
        cv.fillTriangle(cx - 10, cy, cx - 1, cy - 10, cx - 1, cy + 10, c);
        cv.fillRect(cx + 3, cy - 4, 3, 9, c);
        cv.fillRect(cx + 9, cy - 8, 3, 17, c);
        break;
    case Icon::Stop:
        cv.fillRect(cx - 8, cy - 8, 16, 16, c);
        break;
    }
}

// ---- player ---------------------------------------------------------------------

std::atomic<std::uint32_t> g_head_pauses{0}, g_bar_seeks{0};
// The paused player closed so the face could show the assistant's answer:
// open it again once the conversation is over (reopen_after_assistant).
std::atomic<bool> g_reopen_player{false};

// "Text..." cut to fit `w` px in the current font.
std::string ellipsize(avatar::RichCanvas& cv, std::string s, int w)
{
    if (cv.textWidth(s.c_str()) <= w) return s;
    while (!s.empty() && cv.textWidth((s + "...").c_str()) > w) s.pop_back();
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s + "...";
}

// Sized for a 2" screen (about 8 px per mm) used from bed, in the dark,
// often mid-film. A fingertip is ~75 px here, so the main screen holds only
// what's used while listening, each target at least 56 px: play / pause, two
// skips, a seek bar you drag, volume and the track's details. The rest
// (favourite, sleep timer, previous / next, stop) is one tap away under
// "...", never beside an everyday control.
//
//   [<]  Track 3 of 12 - Sleep 14m   [...][X]   (< only with a screen below)
//   [cover]  Title, two lines
//            Artist                   [ i ]
//            Album / Paused / Loading
//   ==========O------------------------------   drag to scrub, release seeks
//   9:06                              1:02:52
//   [ skip ]  [ play ]  [ skip ]  [ vol 70 ]
//
// The skips by kind:
//   music  [ prev ][ play/pause ][ next ]
//   video  [ -30  ][ play/pause ][ +30  ]
//   spoken [ -15  ][ play/pause ][ +30  ]   chapters / episodes: swipe or "..."
// The volume button shows the level and pulls up a sheet over the controls:
// a slider with big - / + for the volume (a film adds the screen's
// brightness). "i" pulls up the details the same way. Sheets cover only part
// of the player, so what's playing stays in view; a tap outside, or leaving
// them alone, puts them away. Sliding up / down on the right / left half of
// the player sets volume / brightness without opening anything (a notched
// drum shows meanwhile).
class PlayerScreen final : public screens::Screen {
public:
    void on_show() override
    {
        view_ = View::Player;
        overlay_until_ = 0;
        level_until_ = 0;
        scrubbing_ = false;
        pressed_ = false;
        stop_confirm_ms_ = 0;
        clear_ = true;
        last_status_ms_ = 0;
        show_overlay();
    }

    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        const media::Status st = media::status();
        if (st.state == media::State::Idle) {
            screens::remove(*this); // finished or stopped elsewhere
            return false;
        }
        // More and the sheets drop back to the player when left alone.
        if (view_ != View::Player && view_ != View::Art && !pressed_ && now > view_until_) set_view(View::Player);

        const bool overlay = now < overlay_until_;
        if (overlay != overlay_was_) {
            overlay_was_ = overlay;
            clear_ = true;
        }
        const bool vol = now < level_until_;
        bool dirty = take_dirty();
        if (vol != vol_was_) {
            vol_was_ = vol;
            dirty = true;
            clear_ = true; // the level drum sits beside a narrow picture too
        }
        if (st.state != last_state_) { // paused / resumed from elsewhere (voice, remote)
            last_state_ = st.state;
            dirty = true;
        }
        // A head pat's note ("Paused. Pat again to play."), so a pause never
        // happens without a word.
        const bool toast = now < toast_until_;
        if (toast != toast_was_) {
            toast_was_ = toast;
            dirty = true;
            clear_ = true;
        }

        // Pages over the player (video keeps playing underneath, unseen).
        // The sheets are drawn over the player instead, below.
        if ((view_ == View::Art || view_ == View::More) && st.state != media::State::Error) {
            if (!dirty && now - last_status_ms_ < (view_ == View::Art ? 1000u : 500u)) return false;
            last_status_ms_ = now;
            if (view_ == View::Art) draw_art(cv, st);
            else draw_more(cv, st);
            return true;
        }
        const bool sheet = view_ == View::Levels || view_ == View::Details;

        if (st.video && st.state != media::State::Error) {
            const bool new_frame = media::take_due_frame(frame_);
            const bool tick = now - last_status_ms_ > 500;
            if (!new_frame && !dirty && !clear_ && !(overlay && tick)) return false;
            if (tick) last_status_ms_ = now;
            // Only the picture changed (no overlay, badge or subtitle, nothing
            // to wipe): push just the video rectangle.
            bool full = clear_ || overlay || dirty || vol || sheet || st.state != media::State::Playing || !sub_was_.empty();
            if (clear_) cv.fillScreen(cv.color565(0, 0, 0));
            clear_ = false;
            if (!frame_.empty()) {
                int w = st.video_w, h = st.video_h;
                if (w <= 0 || h <= 0) jpeg_size(frame_, w, h);
                vx_ = (kW - w) / 2;
                vy_ = (kH - h) / 2;
                cv.drawJpg(frame_.data(), frame_.size(), vx_, vy_);
                ui::skin().picture(cv, ui::Rect{vx_, vy_, w, h}); // Terminal's phosphor
                // Letterbox bars: wipe old subtitles / overlay remnants.
                if (vy_ > 0) {
                    // Letterbox bars are black in every theme (a film's frame).
                    cv.fillRect(0, 0, kW, vy_, cv.color565(0, 0, 0));
                    cv.fillRect(0, vy_ + h, kW, kH - vy_ - h, cv.color565(0, 0, 0));
                }
            }
            if (st.state == media::State::Buffering || st.state == media::State::Connecting) {
                badge(cv, st.state == media::State::Connecting ? "Starting..." : "Buffering...", kH / 2);
            } else if (st.state == media::State::Paused) {
                badge(cv, "Paused", kH / 2);
            }
            const std::string sub = media::current_subtitle();
            if (!sub.empty()) {
                cv.setFont(screens::tf(ui::Font::Title, &fonts::FreeSansBold9pt7b));
                cv.setTextSize(1);
                draw_wrapped_boxed(cv, sub, overlay ? hits_.panel_y - 4 : kH - 4, 2);
                full = true;
            }
            sub_was_ = sub;
            if (sheet) draw_sheet(cv, st); // the film keeps playing above it
            else if (overlay) ui::skin().player(cv, view(st, true), hits_);
            if (vol && !sheet) level_meter(cv);
            if (toast) {
                ui::skin().notice(cv, toast_);
                full = true;
            }
            if (!full && new_frame && !frame_.empty()) {
                int w = st.video_w, h = st.video_h;
                if (w <= 0 || h <= 0) jpeg_size(frame_, w, h);
                screens::set_present_rect(vx_, vy_, w, h);
            }
            return true;
        }

        // A read-along book: the reading page in the reader's own look
        // (reading.hpp), redrawn the moment the word changes. While it reads
        // on, the controls step aside after a few seconds and the page has
        // the screen; a tap brings them back, drawn over it as over a film.
        const bool words = word_mode(st);
        const bool hidden = words_hidden(st, now);
        if (hidden != hidden_was_) {
            hidden_was_ = hidden;
            dirty = true;
        }
        if (words) {
            const reading::Prefs rp = reading::prefs();
            if (rp.colors != prefs_.colors || rp.serif != prefs_.serif || rp.size != prefs_.size ||
                rp.lines != prefs_.lines) {
                prefs_ = rp;
                page_.clear();
                dirty = true;
            }
            std::string w = media::current_subtitle(kWordHoldMs);
            if (w != word_) {
                word_ = std::move(w);
                dirty = true;
            }
            if (prefs_.lines && update_page(cv, st)) dirty = true;
            if (!dirty && now - last_status_ms_ < 500) return false;
            last_status_ms_ = now;
            draw_reading_page(cv, st, hidden);
            if (!hidden) {
                ui::PlayerView v = view(st, true); // the controls only, over the page
                if (const int ch = media::chapter_at(st.position_ms); ch >= 0) {
                    v.title = media::chapter_title(static_cast<std::size_t>(ch));
                }
                ui::skin().player(cv, v, hits_);
            }
            if (sheet) draw_sheet(cv, st);
            else if (vol) level_meter(cv);
            if (toast && !sheet) ui::skin().notice(cv, toast_);
            return true;
        }
        // Audio (or an error): a static page, refreshed twice a second.
        if (!dirty && now - last_status_ms_ < 500) return false;
        last_status_ms_ = now;
        const auto* cover = st.ref.empty() ? nullptr : media::cover(st.ref, kCover, [this] { mark_dirty(); });
        ui::PlayerView v = view(st, false);
        if (cover != nullptr) {
            v.cover = cover->data();
            v.cover_len = cover->size();
        }
        ui::skin().player(cv, v, hits_);
        if (sheet) draw_sheet(cv, st);
        else if (vol) level_meter(cv);
        if (toast && !sheet) ui::skin().notice(cv, toast_);
        return true;
    }

    void on_tap(int x, int y) override
    {
        const media::Status st = media::status();
        switch (view_) {
        case View::Art: // the cover -> back to the player
            set_view(View::Player);
            return;
        case View::Details: tap_details(x, y, st); return;
        case View::More: tap_more(x, y, st); return;
        case View::Levels: tap_levels(x, y); return;
        case View::Player: break;
        }

        if (st.video && overlay_until_ <= now_ms()) { // first tap on a film: just the controls
            show_overlay();
            return;
        }
        if (words_hidden(st, now_ms())) { // the same on a read-along book
            show_overlay();
            return;
        }
        show_overlay();
        // Where the skin put things (each theme lays the player out its own way).
        const ui::PlayerHits& h = hits_;
        if (screens::has_below(*this) && h.back.hit(x, y)) {
            screens::remove(*this); // back to the browser, keeps playing
            return;
        }
        if (h.close.hit(x, y)) {
            screens::close_all(); // back to the face, keeps playing
            return;
        }
        if (h.more.hit(x, y)) {
            set_view(View::More);
            return;
        }
        if (h.details.w > 0 && h.details.hit(x, y)) {
            set_view(View::Details);
            return;
        }
        // A read-along book: the word <-> the cover and title (for the rest
        // of this session).
        if (word_mode(st) && h.word.w > 0 && h.word.hit(x, y)) {
            words_off_ = true;
            mark_dirty();
            return;
        }
        if (st.readalong && words_off_ && h.cover.w > 0 && h.cover.hit(x, y)) {
            words_off_ = false;
            mark_dirty();
            return;
        }
        if (!st.video && st.state != media::State::Error && h.cover.w > 0 && h.cover.hit(x, y)) {
            set_view(View::Art);
            return;
        }
        int ctrl = -1;
        for (int i = 0; i < 4; ++i) {
            if (h.ctrl[i].hit(x, y)) ctrl = i;
        }
        if (ctrl >= 0) {
            const int i = ctrl;
            if (i == 3) {
                set_view(View::Levels);
                return;
            }
            switch (controls(st)[i]) {
            case Act::Prev: media::previous(); break;
            case Act::Next:
                if (st.queue_index + 1 < st.queue_size) media::next();
                break;
            case Act::Back: media::seek_relative(st.spoken ? -15000 : -30000); break;
            case Act::Fwd: media::seek_relative(30000); break;
            case Act::Pause: media::toggle_pause(); break;
            }
            mark_dirty();
            return;
        }
        // A tap on the picture (or a book's page) hides the controls.
        if ((st.video || word_mode(st)) && y < hits_.panel_y && st.state == media::State::Playing) {
            overlay_until_ = 0;
            mark_dirty();
        }
    }

    // Touch the head: pause (and so hand the mic back to the assistant) or resume.
    bool wants_head_touch() const override { return true; }
    void on_head_touch() override
    {
        const std::uint32_t now = now_ms();
        if (now - last_head_ms_ < 1500) return; // one toggle per touch
        last_head_ms_ = now;
        g_head_pauses.fetch_add(1);
        // With the listen gate in use a pat means "I want to talk": pause if
        // playing, and the mic opens once the speaker is free. A pat on a
        // paused player listens rather than resuming (the screen resumes).
        const bool playing = media::status().state == media::State::Playing;
        if (settings::request_listen()) {
            if (playing) media::pause_for_talk();
            toast_ = playing ? "Paused. I'm listening." : "I'm listening.";
        } else {
            media::toggle_pause();
            toast_ = playing ? "Paused. Pat again to play." : "Playing.";
        }
        toast_until_ = now + 2500;
        mark_dirty();
    }

    // Back from More, a sheet or the cover is the player; from the player,
    // the stack's (the browser, else the face).
    bool on_back() override
    {
        if (view_ == View::Player) return false;
        set_view(View::Player);
        return true;
    }

    bool yields_to_assistant() const override { return media::status().state == media::State::Paused; }
    // Back to the face, not the browser below, and come back afterwards.
    bool yield_closes_all() const override { return true; }
    void on_yield() override { g_reopen_player.store(true); }

    // Sideways on the player: video seeks, music changes track (left = next,
    // like turning a page). Up / down is a slide (claims_drag), never a swipe.
    void on_swipe(int dx, int dy) override
    {
        const int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        if (view_ != View::Player || adx <= ady) return;
        const media::Status st = media::status();
        if (st.video) media::seek_relative(dx < 0 ? 30000 : -10000);
        else if (st.readalong && media::chapter_count() > 0) reading::step_chapter(dx < 0 ? 1 : -1); // a page turn
        else if (dx < 0) media::next();
        else media::previous();
        show_overlay();
    }

    // Live touch from the first contact: the seek bar (drag to scrub, the
    // song only jumps on release) and the volume sheet's sliders.
    bool wants_drag(int x, int y) const override
    {
        if (view_ == View::Levels) return lvl_row_at(x, y, Part::Slider) >= 0;
        return in_seek(x, y);
    }
    // Wheel up / down on the player: right half = volume, left half = screen
    // brightness. Claimed once the finger has gone kSlideClaim px more up/down
    // than sideways, so taps and sideways swipes are untouched.
    bool claims_drag(int, int, int dx, int dy) const override
    {
        const int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        return view_ == View::Player && ady >= kSlideClaim && ady > adx;
    }
    void on_press(int x, int y) override
    {
        pressed_ = true;
        if (view_ == View::Levels) { // a sheet slider: moves with the finger from where it is
            const int row = lvl_row_at(x, y, Part::Slider);
            level_light_ = row >= 0 && lvl_light(row);
            notch_from_ = notch_ = level_notch(level_light_);
            slide_x0_ = x;
            view_until_ = now_ms() + kViewIdleMs;
            return;
        }
        if (in_seek(x, y)) {
            scrubbing_ = true;
            scrub_ms_ = ms_at(x);
            show_overlay();
            return;
        }
        // The wheel: measured from where the slide starts, so the level
        // doesn't jump by the claim distance. It moves in kSteps notches,
        // one per kNotchPx of travel; a notch only clicks over once the
        // finger is kDetent past halfway, so a resting finger never flickers.
        level_light_ = x < kW / 2;
        notch_ = level_notch(level_light_);
        notch_from_ = notch_;
        wheel_pos_ = float(notch_);
        slide_y0_ = -1;
    }
    void on_drag(int x, int y) override
    {
        if (view_ == View::Levels) {
            const int track = std::max(1, sheet_in_.w - 2 * (kLvlBtnW + kLvlGap));
            const int n = std::clamp(notch_from_ + static_cast<int>(std::lround(float(x - slide_x0_) * kSteps / track)), 0, kSteps);
            if (n != notch_) {
                notch_ = n;
                apply_notch(level_light_, notch_, false);
            }
            view_until_ = now_ms() + kViewIdleMs;
            mark_dirty();
            return;
        }
        if (scrubbing_) {
            scrub_ms_ = ms_at(x);
            show_overlay();
            return;
        }
        if (slide_y0_ < 0) slide_y0_ = y;
        wheel_pos_ = std::clamp(notch_from_ + float(slide_y0_ - y) / kNotchPx, 0.0f, float(kSteps));
        const int near = static_cast<int>(std::lround(wheel_pos_));
        if (near != notch_ && std::fabs(wheel_pos_ - notch_) >= 0.5f + kDetent) {
            notch_ = near;
            apply_notch(level_light_, notch_, false); // the wheel shows it; no LED flash per step
            click_until_ = now_ms() + 120;
        }
        level_until_ = now_ms() + 1500;
        mark_dirty();
    }
    void on_release(int x, int y) override
    {
        on_drag(x, y);
        pressed_ = false;
        if (view_ == View::Levels) {
            apply_notch(level_light_, notch_, true); // save it / show it on the LED ring
            mark_dirty();
            return;
        }
        if (scrubbing_) {
            scrubbing_ = false;
            g_bar_seeks.fetch_add(1);
            media::seek_to(scrub_ms_);
            seek_hold_until_ = now_ms() + 1500; // keep the knob where it was let go
            mark_dirty();
            return;
        }
        wheel_pos_ = float(notch_); // settle on the notch
        mark_dirty();
        if (level_light_) settings::set_day_backlight(settings::day_backlight(), true); // media volume: settings::tick
    }

private:
    // Layout. Header as on every screen (kBarH); "..." sits left of close.
    static constexpr std::uint32_t kStopConfirmMs = 3000, kViewIdleMs = 8000, kDetailsIdleMs = 20000;
    static constexpr int kCover = ui::kPlayerCover;
    // More: 2 x 3 tiles.
    static constexpr int kTileW = 151, kTileH = 58, kTileGap = 6;

    // Tap the cover: full-screen art. "...": More. Volume and "i": sheets.
    enum class View { Player, Art, Details, More, Levels };
    View view_ = View::Player;

    void set_view(View v)
    {
        view_ = v;
        view_until_ = now_ms() + (v == View::Details ? kDetailsIdleMs : kViewIdleMs);
        stop_confirm_ms_ = 0;
        clear_ = true;
        if (v == View::Player) show_overlay();
        mark_dirty();
    }

    bool in_seek(int x, int y) const
    {
        if (view_ != View::Player || !hits_.seek.hit(x, y)) return false;
        const media::Status st = media::status();
        if (st.duration_ms == 0 || st.state == media::State::Error) return false;
        if (words_hidden(st, now_ms())) return false;
        return !st.video || overlay_until_ > now_ms(); // hidden controls: a tap shows them
    }
    std::uint32_t ms_at(int x) const
    {
        const std::uint32_t d = media::status().duration_ms;
        const int bw = std::max(1, hits_.bar_w);
        return static_cast<std::uint32_t>(static_cast<std::uint64_t>(std::clamp(x - hits_.bar_x, 0, bw)) * d / bw);
    }

    // Wheel: travel before a slide counts (under a swipe's 40 px, over a
    // wobbly tap), 20 notches of 5%, 12 px each, and how far past halfway a
    // notch clicks over.
    static constexpr int kSlideClaim = 20, kSteps = 20, kNotchPx = 12;
    static constexpr float kDetent = 0.15f;
    static constexpr int kMeterW = 56, kMeterY = 80, kMeterH = 128; // drum; box clears the header

    static int level_of(bool light) { return light ? settings::day_backlight() : media::volume(); }
    static int level_notch(bool light) { return static_cast<int>(std::lround(level_of(light) * float(kSteps) / 255)); }
    // commit: save the brightness / flash the volume on the LED ring (a
    // slide does that once, on release).
    static void apply_notch(bool light, int notch, bool commit)
    {
        const int v = std::clamp(notch, 0, kSteps) * 255 / kSteps;
        if (light) settings::set_day_backlight(std::max(v, 8), commit); // never fully dark
        else media::set_volume(v, commit);
    }

    enum class Act { Prev, Back, Pause, Fwd, Next };
    static std::array<Act, 3> controls(const media::Status& st)
    {
        if (st.video) return {Act::Back, Act::Pause, Act::Fwd};
        if (st.spoken) return {Act::Back, Act::Pause, Act::Fwd};
        return {Act::Prev, Act::Pause, Act::Next};
    }

    static std::uint32_t now_ms() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }

    void show_overlay()
    {
        overlay_until_ = now_ms() + 4000;
        mark_dirty();
    }

    // "Track 3 of 12 - Sleep 14m": the header's status line.
    static std::string header_line(const media::Status& st)
    {
        std::string s;
        if (st.queue_size > 1) {
            s = (st.spoken || st.video ? "" : "Track ") + std::to_string(st.queue_index + 1) + " of " +
                std::to_string(st.queue_size);
        }
        if (const int m = sleep_minutes(); m > 0) {
            s += (s.empty() ? "" : "  -  ") + std::string("Sleep ") + std::to_string(m) + "m";
        }
        return s.empty() ? "Now playing" : s;
    }

    void progress_line(avatar::RichCanvas& cv, const media::Status& st, int x, int y, int w, int h,
                       std::uint16_t track, std::uint16_t fill)
    {
        cv.fillRect(x, y, w, h, track);
        if (st.duration_ms > 0) {
            const int f = static_cast<int>(static_cast<std::uint64_t>(std::min(st.position_ms, st.duration_ms)) * w /
                                           st.duration_ms);
            cv.fillRect(x, y, f, h, fill);
        }
    }

    void draw_art(avatar::RichCanvas& cv, const media::Status& st)
    {
        const auto* art = st.ref.empty() ? nullptr : media::art(st.ref, [this] { mark_dirty(); });
        if (art != nullptr) {
            cv.drawJpg(art->data(), art->size(), 0, 0);
        } else {
            // Still coming (or none): the small cover in the middle meanwhile.
            cv.fillScreen(cv.color565(10, 11, 16));
            if (const auto* cover = st.ref.empty() ? nullptr : media::cover(st.ref, kCover, [this] { mark_dirty(); })) {
                cv.drawJpg(cover->data(), cover->size(), (kW - kCover) / 2, (kH - kCover) / 2);
            }
        }
        progress_line(cv, st, 0, kH - 3, kW, 3, cv.color565(40, 40, 48), cv.color565(235, 235, 240));
        if (st.meta.favorite) draw_heart(cv, kW - 16, 16, 8, true, 0);
    }

    // ---- Sheets: over the lower part of the player, what's playing stays in view
    // Volume, music:  one slider over the seek bar and the controls.
    //   Volume                                  x
    //   [  -  ]  Volume  70%  =======O---  [  +  ]
    // A film adds the screen's brightness (taller, over the picture's foot).
    // Details: the library's rows and the favourite heart.
    static constexpr int kLvlBtnW = 64, kLvlGap = 8, kSheetX = 4, kSheetW = kW - 8;
    static ui::Rect sheet_rect(View v, bool video)
    {
        const int h = v == View::Details ? 146 : video ? 168 : 110;
        return {kSheetX, kH - 4 - h, kSheetW, h};
    }
    // A tap on the sheet's title strip or anywhere outside it puts it away.
    bool sheet_closes(int x, int y) const
    {
        return !sheet_out_.hit(x, y) || y < sheet_in_.y - 2;
    }

    void draw_sheet(avatar::RichCanvas& cv, const media::Status& st)
    {
        const ui::Skin& sk = ui::skin();
        sheet_video_ = st.video;
        sheet_out_ = sheet_rect(view_, st.video);
        sheet_in_ = sk.sheet(cv, sheet_out_, view_ == View::Details ? "Details" : st.video ? "Volume and screen" : "Volume");
        if (view_ == View::Details) draw_details(cv, st);
        else draw_levels(cv);
        cv.setTextDatum(lgfx::textdatum_t::top_left);
    }

    // Library rows on the left; the heart (Jellyfin items) on the right.
    void draw_details(avatar::RichCanvas& cv, const media::Status& st)
    {
        const ui::Skin& sk = ui::skin();
        const ui::Rect in = sheet_in_;
        const media::Meta& m = st.meta;
        struct Row {
            const char* label;
            std::string value;
            std::string shorter = {}; // used when value doesn't fit (Format without the bit rate)
        };
        std::vector<Row> rows;
        char buf[64];
        if (!st.artist.empty()) rows.push_back({"Artist", st.artist});
        if (!m.album.empty()) rows.push_back({"Album", m.album});
        {
            std::string when;
            if (m.year > 0) when = std::to_string(m.year);
            if (m.track > 0) when += (when.empty() ? "" : "  -  ") + std::string("Track ") + std::to_string(m.track);
            if (m.disc > 1) when += "  -  Disc " + std::to_string(m.disc);
            if (!when.empty()) rows.push_back({"Year", when});
        }
        if (!m.genre.empty()) rows.push_back({"Genre", m.genre});
        if (m.known) {
            std::snprintf(buf, sizeof(buf), "%d time%s", m.plays, m.plays == 1 ? "" : "s");
            rows.push_back({"Played", buf});
        }
        if (!m.codec.empty()) {
            std::string khz;
            if (m.khz > 0) {
                std::snprintf(buf, sizeof(buf), "  %.1f kHz", static_cast<double>(m.khz));
                khz = buf;
            }
            const std::string kbps = m.kbps > 0 ? "  " + std::to_string(m.kbps) + " kbps" : "";
            rows.push_back({"Format", m.codec + kbps + khz, m.codec + khz});
        }
        if (rows.empty()) rows.push_back({"", "No library details for this one"});

        const ui::Rgb fg = sk.ink(ui::Ink::Text), dim = sk.ink(ui::Ink::Dim);
        heart_ = media::can_favorite() ? ui::Rect{in.x + in.w - kHeartW, in.y + (in.h - kHeartW) / 2, kHeartW, kHeartW} : ui::Rect{};
        const int right = heart_.w > 0 ? heart_.x - 8 : in.x + in.w;
        cv.setFont(sk.font(ui::Font::Body));
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_left);
        const int pitch = std::min(22, in.h / std::max<int>(1, int(rows.size())));
        int y = in.y + pitch / 2;
        for (const auto& r : rows) {
            if (y > in.y + in.h) break;
            cv.setTextColor(ui::c565(cv, dim));
            cv.drawString(r.label, in.x + 2, y);
            cv.setTextColor(ui::c565(cv, fg));
            const int room = right - in.x - 64;
            const std::string& v = !r.shorter.empty() && cv.textWidth(r.value.c_str()) > room ? r.shorter : r.value;
            cv.drawString(ellipsize(cv, v, room).c_str(), in.x + 64, y);
            y += pitch;
        }
        if (heart_.w > 0) {
            sk.button(cv, heart_.x, heart_.y, heart_.w, heart_.h, "", m.favorite);
            sk.glyph(cv, m.favorite ? ui::Glyph::Heart : ui::Glyph::HeartOff, heart_.x + heart_.w / 2,
                     heart_.y + heart_.h / 2, 30, m.favorite ? ui::Rgb{235, 60, 90} : fg, sk.ink(ui::Ink::Surface));
        }
    }

    void tap_details(int x, int y, const media::Status& st)
    {
        view_until_ = now_ms() + kDetailsIdleMs;
        if (sheet_closes(x, y)) {
            set_view(View::Player);
            return;
        }
        if (media::can_favorite() && heart_.w > 0 && heart_.hit(x, y, 6)) {
            media::set_favorite(!st.meta.favorite);
            mark_dirty();
        }
    }

    // ---- More: everything that isn't used every minute ----------------------
    //   [ heart  Favourite ][ moon   Sleep timer / Off ]   (when the tier / library has them)
    //   [ |<     Previous  ][ >|     Next      ]   (video / spoken: the player has skips)
    //   [ i      Details   ][ []     Stop      ]
    // Tiles fill two columns in this order; missing ones close up.
    // A read-along book has its own: Text (the page's look), Chapters, and
    // chapter skips instead of the queue's.
    enum class Tile { Favorite, Sleep, Prev, Next, Details, Stop, Text, Chapters, PrevCh, NextCh };
    static bool more_has_skips(const media::Status& st) { return controls(st)[0] != Act::Prev; }
    static bool has_sleep() { return media::hooks().sleep_minutes != nullptr && media::hooks().set_sleep != nullptr; }
    static int sleep_minutes() { return has_sleep() ? media::hooks().sleep_minutes() : 0; }
    static std::vector<Tile> more_tiles(const media::Status& st)
    {
        std::vector<Tile> t;
        if (st.readalong && !st.video) { // a book
            t.push_back(Tile::Text);
            if (media::chapter_count() > 0) {
                t.push_back(Tile::Chapters);
                t.push_back(Tile::PrevCh);
                t.push_back(Tile::NextCh);
            }
            if (has_sleep()) t.push_back(Tile::Sleep);
            t.push_back(Tile::Stop);
            return t;
        }
        const bool fav = media::can_favorite(), sleep = has_sleep();
        if (fav) t.push_back(Tile::Favorite);
        if (sleep) t.push_back(Tile::Sleep);
        if (fav != sleep) t.push_back(Tile::Details); // keep the row full
        if (more_has_skips(st)) {
            t.push_back(Tile::Prev);
            t.push_back(Tile::Next);
        }
        if (fav == sleep) t.push_back(Tile::Details);
        t.push_back(Tile::Stop);
        return t;
    }
    static int tile_x(int col) { return 6 + col * (kTileW + 6); }
    static int tile_y(int row) { return screens::content_y() + 2 + row * (kTileH + kTileGap); }

    void draw_tile(avatar::RichCanvas& cv, int col, int row, const char* label, ui::Glyph g, bool selected = false,
                   bool enabled = true, bool danger = false, const char* sub = nullptr)
    {
        ui::TileSpec t;
        t.label = label;
        t.sub = sub;
        t.glyph = g;
        t.selected = selected;
        t.enabled = enabled;
        t.danger = danger;
        ui::skin().tile(cv, ui::Rect{tile_x(col), tile_y(row), kTileW, kTileH}, t);
    }

    void draw_more(avatar::RichCanvas& cv, const media::Status& st)
    {
        ui::skin().background(cv);
        screens::Header h;
        h.title = "More";
        h.back = true;
        h.icon = "media";
        screens::draw_header(cv, h);
        if (stop_confirm_ms_ != 0 && now_ms() - stop_confirm_ms_ > kStopConfirmMs) stop_confirm_ms_ = 0;
        const auto tiles = more_tiles(st);
        for (std::size_t i = 0; i < tiles.size(); ++i) {
            const int col = static_cast<int>(i % 2), row = static_cast<int>(i / 2);
            switch (tiles[i]) {
            case Tile::Favorite:
                draw_tile(cv, col, row, st.meta.favorite ? "Favourited" : "Favourite",
                          st.meta.favorite ? ui::Glyph::Heart : ui::Glyph::HeartOff, st.meta.favorite);
                break;
            case Tile::Sleep: { // a tap steps Off -> 15 -> 30 -> 60 -> Off
                // What it is, then its state: "Sleep off" read like a command.
                const int m = sleep_minutes();
                const std::string sub = m > 0 ? std::to_string(m) + " min left" : "Off";
                draw_tile(cv, col, row, "Sleep timer", ui::Glyph::Moon, m > 0, true, false, sub.c_str());
                break;
            }
            case Tile::Prev: draw_tile(cv, col, row, "Previous", ui::Glyph::Prev); break;
            case Tile::Next:
                draw_tile(cv, col, row, "Next", ui::Glyph::Next, false, st.queue_index + 1 < st.queue_size);
                break;
            case Tile::Details: draw_tile(cv, col, row, "Details", ui::Glyph::Info); break;
            case Tile::Text: {
                static const char* const kSize[] = {"S", "M", "L", "XL"};
                static const char* const kCol[] = {"Theme", "Night", "Candle", "Paper", "Red"};
                const reading::Prefs p = reading::prefs();
                const std::string sub = std::string(kSize[p.size]) + " - " + kCol[static_cast<int>(p.colors)] +
                                        (p.lines ? " - Lines" : "");
                draw_tile(cv, col, row, "Text", ui::Glyph::None, false, true, false, sub.c_str());
                break;
            }
            case Tile::Chapters: {
                const int ch = media::chapter_at(st.position_ms);
                const std::string sub = std::to_string(std::max(ch, 0) + 1) + " of " +
                                        std::to_string(media::chapter_count());
                draw_tile(cv, col, row, "Chapters", ui::Glyph::Folder, false, true, false, sub.c_str());
                break;
            }
            case Tile::PrevCh: draw_tile(cv, col, row, "Chapter", ui::Glyph::Prev, false, true, false, "Previous"); break;
            case Tile::NextCh: {
                const bool more = media::chapter_at(st.position_ms) + 1 < static_cast<int>(media::chapter_count());
                draw_tile(cv, col, row, "Chapter", ui::Glyph::Next, false, more, false, "Next");
                break;
            }
            case Tile::Stop: // the one thing here that ends playback asks twice
                draw_tile(cv, col, row, stop_confirm_ms_ != 0 ? "Tap again" : "Stop", ui::Glyph::Stop, false, true, true);
                break;
            }
        }
        ui::skin().finish(cv);
    }

    void tap_more(int x, int y, const media::Status& st)
    {
        view_until_ = now_ms() + kViewIdleMs;
        if (screens::hit_back(x, y)) {
            set_view(View::Player);
            return;
        }
        if (screens::hit_close(x, y)) {
            screens::close_all();
            return;
        }
        if (y < tile_y(0) - 3) return;
        const auto tiles = more_tiles(st);
        const int rows = static_cast<int>((tiles.size() + 1) / 2);
        if (y > tile_y(rows - 1) + kTileH + kTileGap) return;
        const int col = x < kW / 2 ? 0 : 1;
        const int row = std::clamp((y - tile_y(0) + kTileGap / 2) / (kTileH + kTileGap), 0, rows - 1);
        const std::size_t i = static_cast<std::size_t>(row * 2 + col);
        if (i >= tiles.size()) return;
        const Tile t = tiles[i];
        if (t != Tile::Stop) stop_confirm_ms_ = 0;
        switch (t) {
        case Tile::Favorite: media::set_favorite(!st.meta.favorite); break;
        case Tile::Sleep: {
            const int m = sleep_minutes();
            media::hooks().set_sleep(m == 0 ? 15 : m <= 15 ? 30 : m <= 30 ? 60 : 0);
            break;
        }
        case Tile::Prev: media::previous(); break;
        case Tile::Next:
            if (st.queue_index + 1 < st.queue_size) media::next();
            break;
        case Tile::Details: set_view(View::Details); return;
        case Tile::Text:
            set_view(View::Player); // back here from Text, to see the new look
            screens::push(reading::text_screen());
            return;
        case Tile::Chapters:
            set_view(View::Player);
            screens::push(reading::chapters_screen());
            return;
        case Tile::PrevCh: reading::step_chapter(-1); break;
        case Tile::NextCh: reading::step_chapter(1); break;
        case Tile::Stop:
            if (stop_confirm_ms_ == 0 || now_ms() - stop_confirm_ms_ > kStopConfirmMs) {
                stop_confirm_ms_ = now_ms();
            } else {
                stop_confirm_ms_ = 0;
                media::stop();
                screens::remove(*this);
                return;
            }
            break;
        }
        mark_dirty();
    }

    // ---- Volume sheet: a row per level, [-] slider [+] -------------------
    // Rows: volume, then (a film) the screen's brightness.
    int lvl_rows() const { return sheet_video_ ? 2 : 1; }
    bool lvl_light(int row) const { return row == 1; }
    enum class Part { Minus, Slider, Plus };
    ui::Rect lvl_part(int row, Part p) const
    {
        const ui::Rect in = sheet_in_;
        const int n = lvl_rows(), rh = (in.h - (n - 1) * kLvlGap) / n, y = in.y + row * (rh + kLvlGap);
        switch (p) {
        case Part::Minus: return {in.x, y, kLvlBtnW, rh};
        case Part::Plus: return {in.x + in.w - kLvlBtnW, y, kLvlBtnW, rh};
        case Part::Slider: break;
        }
        return {in.x + kLvlBtnW + kLvlGap, y, in.w - 2 * (kLvlBtnW + kLvlGap), rh};
    }
    // The row whose `p` is under (x, y), else -1. Buttons take a little extra.
    int lvl_row_at(int x, int y, Part p) const
    {
        for (int r = 0; r < lvl_rows(); ++r) {
            if (lvl_part(r, p).hit(x, y, p == Part::Slider ? 0 : 4)) return r;
        }
        return -1;
    }

    void draw_levels(avatar::RichCanvas& cv)
    {
        const ui::Skin& sk = ui::skin();
        const ui::Rgb fg = sk.ink(ui::Ink::Text);
        for (int row = 0; row < lvl_rows(); ++row) {
            const bool light = lvl_light(row);
            const int notch = pressed_ && level_light_ == light ? notch_ : level_notch(light);
            const ui::Rect mi = lvl_part(row, Part::Minus), pl = lvl_part(row, Part::Plus), sl = lvl_part(row, Part::Slider);
            sk.button(cv, mi.x, mi.y, mi.w, mi.h, "", false);
            sk.glyph(cv, ui::Glyph::Minus, mi.x + mi.w / 2, mi.y + mi.h / 2, 24, notch > 0 ? fg : sk.ink(ui::Ink::Dim));
            sk.button(cv, pl.x, pl.y, pl.w, pl.h, "", false);
            sk.glyph(cv, ui::Glyph::Plus, pl.x + pl.w / 2, pl.y + pl.h / 2, 24, notch < kSteps ? fg : sk.ink(ui::Ink::Dim));
            // "Volume  70%" over the slider.
            char label[32];
            const int pct = notch * 100 / kSteps;
            if (!light && pct == 0) std::snprintf(label, sizeof(label), "Volume  off");
            else std::snprintf(label, sizeof(label), "%s  %d%%", light ? "Screen" : "Volume", pct);
            cv.setFont(sk.font(ui::Font::Bold));
            cv.setTextSize(1);
            cv.setTextColor(ui::c565(cv, fg));
            cv.setTextDatum(lgfx::textdatum_t::middle_center);
            cv.drawString(label, sl.x + sl.w / 2, sl.y + sl.h / 2 - 13);
            sk.slider(cv, sl.x, sl.y + sl.h / 2 + 2, sl.w, std::min(26, sl.h / 2 - 4), float(notch) / kSteps, "");
        }
    }

    void tap_levels(int x, int y)
    {
        view_until_ = now_ms() + kViewIdleMs;
        if (sheet_closes(x, y)) {
            set_view(View::Player);
            return;
        }
        int row = lvl_row_at(x, y, Part::Minus), step = -1;
        if (row < 0) {
            row = lvl_row_at(x, y, Part::Plus);
            step = 1;
        }
        if (row < 0) return;
        const bool light = lvl_light(row);
        apply_notch(light, level_notch(light) + step, /*commit=*/true);
        mark_dirty();
    }

    void badge(avatar::RichCanvas& cv, const char* text, int cy)
    {
        cv.setFont(screens::tf(ui::Font::Title, &fonts::FreeSansBold9pt7b));
        cv.setTextSize(1);
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        const int w = cv.textWidth(text) + 24;
        cv.fillRoundRect((kW - w) / 2, cy - 16, w, 32, 8, cv.color565(0, 0, 0)); // over a film: black
        cv.setTextColor(cv.color565(230, 230, 235));
        cv.drawString(text, kW / 2, cy + 1);
    }

    // While sliding on the player: a tall level bar on the side being slid,
    // under its icon. A drum seen side-on: a tick per notch, longer every
    // 25%, rolling with the finger and bunching up towards the top and
    // bottom edges. Ticks up to the level are lit; the number sits in a
    // window at the middle and its frame flashes as each notch clicks over.
    void level_meter(avatar::RichCanvas& cv)
    {
        if (ui::skin().level(cv, level_light_, notch_ * 100 / kSteps)) return; // the theme's own overlay
        const int x = level_light_ ? 10 : kW - 10 - kMeterW;
        const auto lit = level_light_ ? cv.color565(240, 200, 90) : cv.color565(90, 160, 240);
        cv.fillRoundRect(x - 5, kMeterY - 34, kMeterW + 10, kMeterH + 40, 10, screens::tc(cv, ui::Ink::Bg, cv.color565(0, 0, 0)));
        draw_icon(cv, level_light_ ? Icon::Sun : Icon::Speaker, x + kMeterW / 2, kMeterY - 16,
                  cv.color565(230, 230, 235));
        cv.fillRoundRect(x, kMeterY, kMeterW, kMeterH, 8, screens::tc(cv, ui::Ink::Surface, cv.color565(34, 37, 46)));

        constexpr int kWinH = 30;
        const int cx = x + kMeterW / 2, cy = kMeterY + kMeterH / 2, r = kMeterH / 2 - 4;
        const float step = float(kNotchPx) / r; // radians per notch at the middle
        for (int i = 0; i <= kSteps; ++i) {
            const float a = (i - wheel_pos_) * step; // higher levels roll in from below
            if (a <= -1.45f || a >= 1.45f) continue;
            const int ty = cy + static_cast<int>(std::lround(r * std::sin(a)));
            if (ty > cy - kWinH / 2 - 2 && ty < cy + kWinH / 2 + 2) continue; // behind the window
            const float shade = 0.35f + 0.65f * std::cos(a);
            const bool on = i <= notch_ && notch_ > 0;
            const int rr = on ? (lit >> 11) * 255 / 31 : 120, gg = on ? ((lit >> 5) & 63) * 255 / 63 : 125,
                      bb = on ? (lit & 31) * 255 / 31 : 140;
            const auto c = cv.color565(int(rr * shade), int(gg * shade), int(bb * shade));
            const int half = i % 5 == 0 ? kMeterW / 2 - 6 : kMeterW / 4;
            cv.fillRect(cx - half, ty - 1, 2 * half, i % 5 == 0 ? 3 : 2, c);
        }

        const bool click = now_ms() < click_until_;
        cv.fillRoundRect(x + 2, cy - kWinH / 2, kMeterW - 4, kWinH, 6, screens::tc(cv, ui::Ink::Bg, cv.color565(12, 13, 18)));
        cv.drawRoundRect(x + 2, cy - kWinH / 2, kMeterW - 4, kWinH, 6, click ? cv.color565(255, 255, 255) : lit);
        char num[8];
        std::snprintf(num, sizeof(num), "%d", notch_ * 100 / kSteps);
        cv.setFont(screens::tf(ui::Font::Bold, &fonts::FreeSansBold12pt7b));
        cv.setTextSize(1);
        cv.setTextColor(screens::tc(cv, ui::Ink::Text, cv.color565(245, 245, 245)));
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        cv.drawString(num, cx, cy + 1);
        cv.setTextDatum(lgfx::textdatum_t::top_left);
    }

    // What the skin draws: the track, where it's at, the controls by kind.
    ui::PlayerView view(const media::Status& st, bool over_video) const
    {
        ui::PlayerView v;
        v.header = header_line(st);
        v.title = st.title;
        v.artist = st.artist;
        if (st.state == media::State::Error) {
            v.info = st.error.empty() ? "Can't play this" : st.error;
            v.info_level = ui::Level::Crit;
        } else if (st.state == media::State::Paused) {
            v.info = "Paused";
            v.info_level = ui::Level::Warn;
        } else if (st.state == media::State::Buffering) {
            v.info = "Buffering...";
            v.info_level = ui::Level::Unknown;
        } else if (st.state != media::State::Playing) {
            v.info = "Loading...";
            v.info_level = ui::Level::Unknown;
        } else { // the track's own album (shuffles and searches too), else the folder
            v.info = st.meta.album.empty() ? media::source().title : st.meta.album;
        }
        v.video = over_video;
        v.has_back = screens::has_below(*this);
        v.scrubbing = scrubbing_;
        const bool hold = scrubbing_ || now_ms() < seek_hold_until_;
        v.pos_ms = hold ? scrub_ms_ : st.position_ms;
        v.dur_ms = st.duration_ms;
        const bool paused = st.state == media::State::Paused;
        const auto c = controls(st);
        for (int i = 0; i < 3; ++i) {
            switch (c[i]) {
            case Act::Prev: v.controls[i] = ui::Glyph::Prev; break;
            case Act::Next: v.controls[i] = ui::Glyph::Next; break;
            case Act::Back: v.controls[i] = st.spoken ? ui::Glyph::Back15 : ui::Glyph::Rewind; break;
            case Act::Fwd: v.controls[i] = ui::Glyph::Forward; break;
            case Act::Pause: v.controls[i] = paused ? ui::Glyph::Play : ui::Glyph::Pause; break;
            }
            v.enabled[i] = c[i] != Act::Next || st.queue_index + 1 < st.queue_size;
        }
        v.volume = level_notch(false) * 100 / kSteps;
        v.favorite = st.meta.favorite;
        if (!over_video && word_mode(st)) {
            v.word_mode = true;
            v.header = st.title; // the book (the queue is just it)
            if (st.state == media::State::Playing) v.info.clear();
            // Never a blank middle while the stream starts or after a seek.
            v.word = word_.empty() && st.state != media::State::Playing ? std::string{"..."} : word_;
        }
        return v;
    }

    // The read-along view: the book's words one at a time (a tap on the word
    // shows the normal player instead).
    bool word_mode(const media::Status& st) const
    {
        return st.readalong && !words_off_ && !st.video && st.state != media::State::Error;
    }
    ui::ReadingView reading_view(const media::Status& st) const
    {
        ui::ReadingView r;
        r.colors = prefs_.colors;
        r.serif = prefs_.serif;
        r.size = prefs_.size;
        r.pos_ms = st.position_ms;
        r.dur_ms = st.duration_ms;
        return r;
    }

    // Lines: the page so far grows by each word spoken since the last one
    // shown; a word that doesn't fit turns the page. A jump (seek, chapter)
    // starts a fresh page. True if the page changed.
    bool update_page(avatar::RichCanvas& cv, const media::Status& st)
    {
        const std::uint32_t pos = st.position_ms;
        if (!page_.empty() && (pos + 1500 < page_last_ms_ || pos > page_last_ms_ + 20000)) {
            page_.clear(); // jumped back, or far ahead
        }
        const auto spoken = media::spoken_words(page_.empty() ? 0 : page_last_ms_ + 1);
        if (spoken.empty()) return false;
        ui::ReadingView r = reading_view(st);
        r.lines = true;
        for (const auto& w : spoken) {
            if (!page_.empty() && w.start_ms > page_last_ms_ + 8000) page_.clear(); // a gap: a jump
            page_.push_back(w.text);
            r.words = page_;
            if (page_.size() > 1 && !ui::reading_fits(cv, r)) page_ = {w.text};
            page_last_ms_ = w.start_ms;
        }
        // Coming in mid-history (the view just switched on): keep the page to
        // what was just said.
        return true;
    }

    void draw_reading_page(avatar::RichCanvas& cv, const media::Status& st, bool hidden)
    {
        ui::ReadingView r = reading_view(st);
        if (st.state == media::State::Paused) r.info = "Paused";
        else if (st.state == media::State::Buffering) r.info = "Buffering...";
        else if (st.state != media::State::Playing) r.info = "Loading...";
        r.info_level = ui::Level::Warn;
        r.word = word_.empty() && st.state != media::State::Playing ? std::string{"..."} : word_;
        if (hidden) {
            r.lines = prefs_.lines;
            r.words = page_;
        } else { // between the header and the controls drawn over it
            const int top = ui::skin().bar_h() + 2;
            const int bottom = hits_.panel_y > top + 40 ? hits_.panel_y : 136;
            r.area = {0, top, kW, bottom - top};
            r.progress = false;
            r.lines = false;
        }
        ui::draw_reading(cv, r);
    }

    // The word alone, controls hidden: reading on, untouched for a few
    // seconds (paused or loading keeps the controls up).
    bool words_hidden(const media::Status& st, std::uint32_t now) const
    {
        return word_mode(st) && view_ == View::Player && st.state == media::State::Playing && !scrubbing_ &&
               !pressed_ && now >= overlay_until_;
    }

    std::vector<std::uint8_t> frame_;
    ui::PlayerHits hits_; // where the skin drew the player's targets (render task writes, taps read)
    std::uint32_t overlay_until_ = 0;
    std::uint32_t view_until_ = 0;      // More / Levels: back to the player after this
    std::uint32_t stop_confirm_ms_ = 0; // first Stop tap; 0 = not armed
    std::uint32_t level_until_ = 0;     // show the volume / brightness drum until
    bool level_light_ = false;          // the level being slid is brightness (else volume)
    bool pressed_ = false;              // a finger is down on a drag
    bool scrubbing_ = false;            // the drag is on the seek bar
    std::uint32_t scrub_ms_ = 0, seek_hold_until_ = 0;
    int notch_ = 0, notch_from_ = 0, slide_y0_ = -1; // wheel: level notch, where the slide began
    int slide_x0_ = 0;                                  // volume sheet: where the slider drag began
    ui::Rect sheet_out_, sheet_in_;                     // the open sheet, and its inside (as drawn)
    bool sheet_video_ = false;                          // the sheet was drawn over a film
    ui::Rect heart_;                                    // details sheet: the favourite button
    static constexpr int kHeartW = 60;
    float wheel_pos_ = 0;                               // wheel: where the finger has rolled it (notches)
    std::uint32_t click_until_ = 0;                     // wheel: flash the window frame until
    std::uint32_t last_status_ms_ = 0;
    bool overlay_was_ = false;
    bool vol_was_ = false;
    bool clear_ = true;
    int vx_ = 0, vy_ = 0;
    std::string sub_was_;
    std::string word_;          // the read-along word on screen
    bool words_off_ = false;    // tapped away from the word view (kept until reboot)
    bool hidden_was_ = false;   // the word alone, last time drawn
    reading::Prefs prefs_;      // the reading look last drawn with
    std::vector<std::string> page_; // Lines: the words on the page now
    std::uint32_t page_last_ms_ = 0; // ... the last one's start
    static constexpr std::uint32_t kWordHoldMs = 1500;
    std::uint32_t last_head_ms_ = 0;
    const char* toast_ = "";
    std::uint32_t toast_until_ = 0;
    bool toast_was_ = false;
    media::State last_state_ = media::State::Idle;
};

PlayerScreen g_player;
} // namespace

screens::Screen& player_screen()
{
    return g_player;
}

std::uint32_t head_pauses() { return g_head_pauses.load(); }
std::uint32_t bar_seeks() { return g_bar_seeks.load(); }

void open_player()
{
    if (media::active()) screens::push(g_player);
}

void reopen_after_assistant(bool assistant_done)
{
    if (!assistant_done || !g_reopen_player.exchange(false)) return;
    // Not if the user went somewhere else meanwhile, or playback ended.
    if (media::active() && !screens::active()) open_player();
}

void talk_tick(SharedState& state, std::uint32_t now_ms)
{
    const auto st = state.conversation_status.load(std::memory_order_relaxed);
    const bool assistant_busy = st == ConvStatus::Thinking || st == ConvStatus::Speaking;
    // 1.5 s of grace after the gate shuts: the server's end-of-speech (and so
    // Thinking) can land just after the window closes.
    const bool gate_open = !state.listen_always.load() &&
                           static_cast<std::int32_t>(state.listen_until_ms.load() + 1500 - now_ms) > 0;
    const bool talk_over = !assistant_busy && !gate_open && !state.listen_request.load();
    if (talk_over) media::resume_after_talk();
    reopen_after_assistant(talk_over);
}

} // namespace stackchan::app::media_ui
