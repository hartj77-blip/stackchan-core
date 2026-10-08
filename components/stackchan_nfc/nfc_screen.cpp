// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// The NFC cards app: pick what a card should do, then write it onto the card
// (or link the card, where the tier can), and hold the card to the robot.
//
//   Main     [What's playing][Play music...]   2 x 4 big buttons
//            [Dance        ][Wave & greet  ]   (a tier's own entries follow
//            [Face: Happy  ][Say a phrase...]   Face; "..." opens a list)
//            [Open an app...]
//   Confirm  what it does; [Write to card] [Link card]; [Try it now]
//   Wait     "Hold card" with pulsing waves, then Done! / Didn't work

#include "nfc_screen.hpp"
#include "ui_theme/theme.hpp"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#include <esp_timer.h>

#include "app_launcher.hpp"
#include "media_player.hpp"
#include "nfc_cards.hpp"
#include "screens.hpp"
#include "sd_card.hpp"
#include "sd_music.hpp"
#include "worker.hpp"

namespace stackchan::app::nfc_ui {

namespace {

using nfc::Choice;
using screens::hit;
using screens::kW;

SharedState* g_state = nullptr;

constexpr const char* kFaces[] = {"Neutral", "Happy", "Sad", "Angry", "Doubt", "Sleepy"};
constexpr const char* kPhrases[] = {"Good morning!", "Good night, sleep well", "I love you",
                                    "Time for bed",  "Welcome home!",          "Happy birthday!"};

std::string simple(const char* kind)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "a", kind);
    return nfc::json_of(o);
}

// "What's playing": the album / folder it came from if any, else the item.
std::string now_playing_action()
{
    const media::Status st = media::status();
    if (st.state == media::State::Idle) return {};
    const media::Source src = media::source();
    const std::string ref = src.ref.empty() ? st.ref : src.ref;
    std::string title = src.ref.empty() ? st.title : src.title;
    if (ref.empty()) return {};
    if (title.size() > 40) title.resize(40); // keeps it small enough for an NTAG213
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "a", "play");
    cJSON_AddStringToObject(o, "r", ref.c_str());
    cJSON_AddStringToObject(o, "t", title.c_str());
    if (st.video) cJSON_AddNumberToObject(o, "v", 1);
    return nfc::json_of(o);
}

std::string play_action(const std::string& ref, const std::string& title)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "a", "play");
    cJSON_AddStringToObject(o, "r", ref.c_str());
    cJSON_AddStringToObject(o, "t", title.substr(0, 40).c_str());
    return nfc::json_of(o);
}

class NfcScreen final : public screens::Screen {
public:
    // Straight to "Hold card" for `action` (the assistant's card tool).
    void start_card(const std::string& action, bool write)
    {
        action_ = action;
        write_ = write;
        from_list_ = false;
        nfc::arm(action_, nfc::describe(action_), write_);
        last_done_ = false;
        page_ = Page::Wait;
        mark_dirty();
    }

    void on_show() override
    {
        if (page_ == Page::Wait && resume_wait_) {
            // Left while waiting (on_hide cancelled the reader): wait for real
            // again rather than show "Hold card" with nothing armed.
            nfc::arm(action_, nfc::describe(action_), write_);
            last_done_ = false;
        } else {
            page_ = Page::Main; // a finished result isn't worth coming back to
        }
        resume_wait_ = false;
        mark_dirty();
    }

    void on_hide() override
    {
        resume_wait_ = page_ == Page::Wait && !nfc::arm_state().done;
        nfc::cancel();
    }

    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        bool tick = false;
        if (page_ == Page::Wait) {
            const nfc::ArmState a = nfc::arm_state();
            if (a.done != last_done_) {
                last_done_ = a.done;
                mark_dirty();
            }
            tick = !a.done && now - last_ms_ > 500; // the waiting pulse
        }
        if (notice_until_ != 0 && now > notice_until_) {
            notice_until_ = 0;
            mark_dirty();
        }
        if (!take_dirty() && !tick) return false;
        last_ms_ = now;
        now_ = now;
        ui::skin().background(cv);
        switch (page_) {
        case Page::Main: draw_main(cv); break;
        case Page::List: draw_list(cv); break;
        case Page::Confirm: draw_confirm(cv); break;
        case Page::Wait: draw_wait(cv); break;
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
        if (screens::hit_back(x, y) && (page_ != Page::Main || screens::has_below(*this))) {
            screens::back();
            return;
        }
        switch (page_) {
        case Page::Main: tap_main(x, y); break;
        case Page::List: tap_list(x, y); break;
        case Page::Confirm: tap_confirm(x, y); break;
        case Page::Wait: tap_wait(x, y); break;
        }
    }

    // Back (the header, an edge swipe): a sub-page goes back to the main one.
    bool on_back() override
    {
        if (page_ == Page::Main) return false;
        back();
        return true;
    }

private:
    enum class Page { Main, List, Confirm, Wait };

    static constexpr int kBtnW = 152, kBtnH = 40, kGap = 4, kCells = 8;
    static int grid_y() { return screens::content_y(); }
    static int foot_y() { return grid_y() + 4 * (kBtnH + kGap) + 10; } // one line under the grid

    static void grid(int i, int& x, int& y)
    {
        x = 6 + (i % 2) * (kBtnW + kGap);
        y = grid_y() + (i / 2) * (kBtnH + kGap);
    }

    // Back goes where you came from: List -> Main, Confirm -> List or Main,
    // Wait -> Confirm (cancelling the card).
    void back()
    {
        if (page_ == Page::Wait) {
            nfc::cancel();
            page_ = Page::Confirm;
        } else if (page_ == Page::Confirm) {
            page_ = from_list_ ? Page::List : Page::Main;
        } else {
            page_ = Page::Main;
        }
        mark_dirty();
    }

    void notice(const char* text)
    {
        notice_ = text;
        notice_until_ = static_cast<std::uint32_t>(esp_timer_get_time() / 1000) + 2500;
        mark_dirty();
    }

    void header(avatar::RichCanvas& cv, const char* title)
    {
        screens::Header h;
        h.title = title;
        h.icon = "nfc";
        h.back = page_ != Page::Main || screens::has_below(*this);
        screens::draw_header(cv, h);
    }

    static void text(avatar::RichCanvas& cv, const std::string& s, int cx, int cy, int max_w, ui::Font font,
                     ui::Ink ink, std::size_t lines = 1, int line_h = 20)
    {
        const ui::Skin& sk = ui::skin();
        cv.setFont(sk.font(font));
        cv.setTextSize(1);
        cv.setTextColor(ui::c565(cv, sk.ink(ink)));
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        const auto wrapped = screens::wrap(cv, s, max_w, lines);
        int y = cy - static_cast<int>(wrapped.size() - 1) * line_h / 2;
        for (const auto& l : wrapped) {
            cv.drawString(l.c_str(), cx, y);
            y += line_h;
        }
    }

    // The footer line: a notice (warning colour) wins over the status (dim).
    void footer(avatar::RichCanvas& cv, const std::string& status)
    {
        const bool note = notice_until_ != 0;
        const std::string s = note ? notice_ : status;
        if (!s.empty()) text(cv, s, kW / 2, foot_y(), kW - 16, ui::Font::Body, note ? ui::Ink::Warn : ui::Ink::Dim);
    }

    void buttons(avatar::RichCanvas& cv, const std::vector<Choice>& choices)
    {
        const ui::Skin& sk = ui::skin();
        for (int i = 0; i < static_cast<int>(choices.size()) && i < kCells; ++i) {
            int x, y;
            grid(i, x, y);
            sk.button(cv, x, y, kBtnW, kBtnH, choices[i].label.c_str(), false);
        }
    }

    int cell_at(int x, int y, std::size_t n) const
    {
        for (int i = 0; i < static_cast<int>(n) && i < kCells; ++i) {
            int bx, by;
            grid(i, bx, by);
            if (hit(x, y, bx, by, kBtnW, kBtnH)) return i;
        }
        return -1;
    }

    std::vector<Choice> main_choices() const
    {
        const int face = std::clamp(g_state->expression.load(), 0, 5);
        cJSON* f = cJSON_CreateObject();
        cJSON_AddStringToObject(f, "a", "face");
        cJSON_AddNumberToObject(f, "n", face);
        std::vector<Choice> c = {
            {"What's playing", now_playing_action(), ""},
            {"Play music...", "", "music"},
            {"Dance", simple("dance"), ""},
            {"Wave & greet", simple("wave"), ""},
            {std::string{"Face: "} + kFaces[face], nfc::json_of(f), ""},
        };
        if (nfc::hooks().choices != nullptr) {
            for (auto& x : nfc::hooks().choices()) c.push_back(std::move(x));
        }
        c.push_back({"Say a phrase...", "", "phrases"});
        c.push_back({"Open an app...", "", "apps"});
        if (c.size() > kCells) c.resize(kCells);
        return c;
    }

    // ---- main -----------------------------------------------------------------------

    void draw_main(avatar::RichCanvas& cv)
    {
        header(cv, "NFC cards");
        buttons(cv, main_choices());
        const nfc::Status ns = nfc::status();
        footer(cv, !ns.ready              ? "NFC reader not found"
                   : ns.last_uid.empty() ? "Pick what a card should do"
                                         : "Last card: " + ns.last_result);
    }

    void tap_main(int x, int y)
    {
        const auto choices = main_choices();
        const int i = cell_at(x, y, choices.size());
        if (i < 0) return;
        const Choice& c = choices[static_cast<std::size_t>(i)];
        if (!c.list.empty()) return open_list(c.list, c.label);
        if (c.action.empty()) return notice("Play something first, then make its card");
        from_list_ = false;
        choose(c.action);
    }

    // ---- sub-lists ----------------------------------------------------------------------

    void open_list(const std::string& id, const std::string& label)
    {
        {
            std::lock_guard lock{list_mutex_};
            list_id_ = id;
            list_title_ = label;
            while (!list_title_.empty() && list_title_.back() == '.') list_title_.pop_back();
            list_.clear();
            list_status_.clear();
            if (id == "phrases") {
                for (const char* p : kPhrases) {
                    cJSON* o = cJSON_CreateObject();
                    cJSON_AddStringToObject(o, "a", "say");
                    cJSON_AddStringToObject(o, "s", p);
                    list_.push_back({p, nfc::json_of(o), ""});
                }
            } else if (id == "apps") {
                for (const auto& a : launcher::apps()) {
                    cJSON* o = cJSON_CreateObject();
                    cJSON_AddStringToObject(o, "a", "app");
                    cJSON_AddStringToObject(o, "n", a.id.c_str());
                    list_.push_back({a.label, nfc::json_of(o), ""});
                }
            } else {
                list_status_ = "Loading...";
                worker::submit([this, id] { load_list(id); });
            }
        }
        page_ = Page::List;
        mark_dirty();
    }

    // On the worker: the card's music folders, or a tier's list.
    void load_list(const std::string& id)
    {
        std::vector<Choice> out;
        std::string status;
        if (id == "music") {
            if (!sd::mounted() && !sd::mount()) {
                status = "No SD card";
            } else if (auto l = sd::list(sd::kMusic)) {
                if (nfc::hooks().load_list != nullptr) {
                    std::string ignore;
                    (void)nfc::hooks().load_list("music", out, ignore);
                }
                cJSON* all = cJSON_CreateObject();
                cJSON_AddStringToObject(all, "a", "play");
                cJSON_AddStringToObject(all, "r", sd_music::ref_for(sd::kMusic).c_str());
                cJSON_AddStringToObject(all, "t", "the SD card");
                cJSON_AddNumberToObject(all, "x", 1);
                out.push_back({"Shuffle the SD card", nfc::json_of(all), ""});
                for (const auto& e : *l) {
                    if (!e.dir || e.name.empty() || e.name[0] == '.') continue;
                    out.push_back({e.name, play_action(sd_music::ref_for(std::string{sd::kMusic} + "/" + e.name), e.name), ""});
                }
                if (out.empty() || out.back().label == "Shuffle the SD card") status = "No folders in music/ yet";
                else if (out.size() > kCells) status = "Albums deeper down: play one, then What's playing";
            }
        } else if (nfc::hooks().load_list != nullptr) {
            if (!nfc::hooks().load_list(id, out, status) && status.empty()) status = "Couldn't load that";
        }
        std::lock_guard lock{list_mutex_};
        if (list_id_ != id) return; // gone elsewhere
        list_ = std::move(out);
        list_status_ = status;
        mark_dirty();
    }

    void draw_list(avatar::RichCanvas& cv)
    {
        std::lock_guard lock{list_mutex_};
        header(cv, list_title_.c_str());
        buttons(cv, list_);
        footer(cv, list_status_.empty() ? "Pick what a card should do" : list_status_);
    }

    void tap_list(int x, int y)
    {
        std::string action;
        {
            std::lock_guard lock{list_mutex_};
            const int i = cell_at(x, y, list_.size());
            if (i >= 0) action = list_[static_cast<std::size_t>(i)].action;
        }
        if (action.empty()) return;
        from_list_ = true;
        choose(action);
    }

    // ---- confirm: write or link --------------------------------------------------------

    void choose(const std::string& action)
    {
        action_ = action;
        page_ = Page::Confirm;
        mark_dirty();
    }

    static bool can_link() { return nfc::hooks().link != nullptr; }
    static int choice_y() { return screens::content_y() + 46; }
    static constexpr int kChoiceH = 62, kTryY = 192;
    // Write fills the row when the tier can't link cards.
    static int write_w() { return can_link() ? kBtnW : kW - 12; }

    void draw_confirm(avatar::RichCanvas& cv)
    {
        const ui::Skin& sk = ui::skin();
        header(cv, "New card");
        text(cv, nfc::describe(action_), kW / 2, screens::content_y() + 20, kW - 16, ui::Font::Title, ui::Ink::Text, 2);
        sk.button(cv, 6, choice_y(), write_w(), kChoiceH, "Write to card", true);
        text(cv, "the card keeps it", 6 + write_w() / 2, choice_y() + kChoiceH + 10, write_w(), ui::Font::Body, ui::Ink::Dim);
        if (can_link()) {
            sk.button(cv, 6 + kBtnW + kGap, choice_y(), kBtnW, kChoiceH, "Link card", false);
            text(cv, nfc::hooks().link_hint, 6 + kBtnW + kGap + kBtnW / 2, choice_y() + kChoiceH + 10, kBtnW,
                 ui::Font::Body, ui::Ink::Dim);
        }
        sk.button(cv, 6, kTryY, kW - 12, 42, "Try it now", false);
    }

    void tap_confirm(int x, int y)
    {
        const bool write = hit(x, y, 6, choice_y(), write_w(), kChoiceH);
        const bool link = can_link() && hit(x, y, 6 + kBtnW + kGap, choice_y(), kBtnW, kChoiceH);
        if (write || link) {
            write_ = write;
            nfc::arm(action_, nfc::describe(action_), write_);
            last_done_ = false;
            page_ = Page::Wait;
            mark_dirty();
        } else if (hit(x, y, 6, kTryY - 4, kW - 12, 46)) {
            screens::remove(*this); // show the face while it runs
            nfc::run_action(action_);
        }
    }

    // ---- waiting for the card ----------------------------------------------------------

    void draw_wait(avatar::RichCanvas& cv)
    {
        const ui::Skin& sk = ui::skin();
        const nfc::ArmState a = nfc::arm_state();
        header(cv, !a.done ? "Hold card" : a.ok ? "Card ready" : "Try again");
        if (!a.done) {
            // A card with waves that pulse: this page is waiting on you.
            const bool beat = (now_ / 500) % 2 == 0;
            const int cx = kW / 2, cy = screens::content_y() + 46;
            cv.fillRoundRect(cx - 26, cy - 18, 52, 36, 6, ui::c565(cv, sk.ink(ui::Ink::Surface2)));
            cv.drawRoundRect(cx - 26, cy - 18, 52, 36, 6, ui::c565(cv, sk.ink(ui::Ink::Border)));
            cv.fillRoundRect(cx - 18, cy - 8, 14, 10, 2, cv.color565(200, 170, 80)); // the chip
            const auto wave = ui::c565(cv, sk.ink(beat ? ui::Ink::Accent : ui::Ink::Dim));
            for (int k = 0; k < 3; ++k) cv.fillRoundRect(cx + 34 + k * 9, cy - 10 - k * 4, 4, 20 + k * 8, 2, wave);
            text(cv, write_ ? "Hold a card to the robot" : "Hold any card to the robot", kW / 2, cy + 46, kW - 16,
                 ui::Font::Title, ui::Ink::Text);
            text(cv, nfc::describe(action_), kW / 2, cy + 70, kW - 16, ui::Font::Body, ui::Ink::Dim);
            sk.button(cv, 6, 190, kW - 12, 46, "Cancel", false);
            return;
        }
        text(cv, a.ok ? "Done!" : "Didn't work", kW / 2, screens::content_y() + 18, kW - 16, ui::Font::Title,
             a.ok ? ui::Ink::Ok : ui::Ink::Crit);
        text(cv, a.message, kW / 2, screens::content_y() + 76, kW - 20, ui::Font::Body, ui::Ink::Text, 4);
        sk.button(cv, 6, 190, kBtnW, 46, a.ok ? "Another card" : "Try again", false);
        sk.button(cv, 6 + kBtnW + kGap, 190, kBtnW, 46, "Done", true);
    }

    void tap_wait(int x, int y)
    {
        const nfc::ArmState a = nfc::arm_state();
        if (!a.done) {
            if (hit(x, y, 6, 186, kW - 12, 54)) back();
            return;
        }
        if (hit(x, y, 6, 186, kBtnW, 54)) { // same action on another card / retry
            nfc::arm(action_, nfc::describe(action_), write_);
            last_done_ = false;
            mark_dirty();
        } else if (hit(x, y, 6 + kBtnW + kGap, 186, kBtnW, 54)) {
            page_ = Page::Main;
            mark_dirty();
        }
    }

    Page page_ = Page::Main;
    std::mutex list_mutex_;
    std::string list_id_, list_title_, list_status_;
    std::vector<Choice> list_;
    bool from_list_ = false;
    std::string action_;
    bool write_ = true;
    bool last_done_ = false;
    bool resume_wait_ = false; // hidden mid-wait: re-arm on show
    std::string notice_;
    std::uint32_t notice_until_ = 0, last_ms_ = 0, now_ = 0;
};

NfcScreen g_screen;

} // namespace

void init(SharedState& state)
{
    g_state = &state;
}

void open()
{
    g_screen.mark_dirty();
    screens::push(g_screen);
}

void start_card(const std::string& action, bool write)
{
    screens::push(g_screen); // on_show first (it resets the page), then arm
    g_screen.start_card(action, write);
}

std::string playing_action()
{
    return now_playing_action();
}

} // namespace stackchan::app::nfc_ui
