// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// The NFC cards app: pick what a card should do, then write it onto the card
// (or link the card, where the tier can), and hold the card to the robot.
//
//   Main     [What's playing][Music...        ]   2 x 4 big buttons; "..." opens
//            [Videos...     ][Moves & faces...]   a list (lists page with "More >")
//            [Lights...     ][Say...          ]
//            [Ask...        ][More...         ]   More: apps, volume, pause, stop,
//                                                 My cards (made on the web page),
//                                                 the tier's own entries
//   Confirm  what it does; [Write to card] [Link card]; [Try it now] [+ Add a step]
//            (Add a step goes back to Main: the card then does both, a combo)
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
#include "sd_tags.hpp"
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
// Ask...: what the assistant is asked each time the card is tapped.
struct Ask {
    const char* label;
    const char* request;
};
constexpr Ask kAsks[] = {
    {"The weather", "What's the weather like today? Keep it short."},
    {"A joke", "Tell me a short, kid-friendly joke."},
    {"A short story", "Tell me a very short bedtime story, about a minute long."},
    {"Date and time", "What's the date and the time right now?"},
    {"A fun fact", "Tell me one surprising fun fact."},
    {"Cheer me up", "Say something kind and encouraging to me."},
};
struct Colour {
    const char* label;
    const char* hex;
};
constexpr Colour kColours[] = {{"Red", "FF2020"},    {"Orange", "FF7A00"}, {"Yellow", "FFD000"}, {"Green", "20D040"},
                               {"Blue", "2060FF"},   {"Purple", "9040FF"}, {"Pink", "FF50A0"},   {"White", "FFFFFF"}};
constexpr const char* kNextPage = "\x01next"; // a list cell: the next page of the same list
constexpr std::size_t kMaxSteps = 4;          // of a combo card

std::string with(const char* kind, const char* key, const char* value)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "a", kind);
    cJSON_AddStringToObject(o, key, value);
    return nfc::json_of(o);
}

std::string with(const char* kind, const char* key, int value)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "a", kind);
    cJSON_AddNumberToObject(o, key, value);
    return nfc::json_of(o);
}

std::string light(const char* effect, const char* hex)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "a", "led");
    cJSON_AddStringToObject(o, "e", effect);
    if (hex != nullptr) cJSON_AddStringToObject(o, "c", hex);
    return nfc::json_of(o);
}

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
        steps_ = {action};
        adding_ = false;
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
            adding_ = false;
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
        if (screens::hit_back(x, y) && (page_ != Page::Main || adding_ || screens::has_below(*this))) {
            if (on_back()) return;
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
        if (page_ == Page::Main && !adding_) return false;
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

    // Back goes where you came from: List -> its parent list or Main,
    // Confirm -> List or Main, Wait -> Confirm (cancelling the card). While
    // adding a step, Main goes back to the card being made.
    void back()
    {
        if (page_ == Page::Wait) {
            nfc::cancel();
            page_ = Page::Confirm;
        } else if (page_ == Page::Confirm) {
            if (steps_.size() > 1) { // drop the last step, keep the rest
                steps_.pop_back();
                action_ = nfc::combine(steps_);
            } else {
                page_ = from_list_ ? Page::List : Page::Main;
            }
        } else if (page_ == Page::List && !parent_id_.empty()) {
            const std::string id = parent_id_, title = parent_title_;
            open_list(id, title);
            return;
        } else if (page_ == Page::Main && adding_) {
            adding_ = false;
            page_ = Page::Confirm;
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
        h.back = page_ != Page::Main || adding_ || screens::has_below(*this);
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
        return {
            {"What's playing", now_playing_action(), ""},
            {"Music...", "", "music"},
            {"Videos...", "", "videos"},
            {"Moves & faces...", "", "moves"},
            {"Lights...", "", "lights"},
            {"Say...", "", "phrases"},
            {"Ask...", "", "ask"},
            {"More...", "", "more"},
        };
    }

    // ---- main -----------------------------------------------------------------------

    void draw_main(avatar::RichCanvas& cv)
    {
        header(cv, adding_ ? "Add a step" : "NFC cards");
        buttons(cv, main_choices());
        const nfc::Status ns = nfc::status();
        footer(cv, adding_               ? "Pick what the card does next"
                   : !ns.ready           ? "NFC reader not found"
                   : ns.last_uid.empty() ? "Pick what a card should do"
                                         : "Last card: " + ns.last_result);
    }

    void tap_main(int x, int y)
    {
        const auto choices = main_choices();
        const int i = cell_at(x, y, choices.size());
        if (i < 0) return;
        const Choice& c = choices[static_cast<std::size_t>(i)];
        parent_id_.clear();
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
            list_page_ = 0;
            if (id == "phrases") {
                for (const char* p : kPhrases) list_.push_back({p, with("say", "s", p), ""});
            } else if (id == "ask") {
                for (const Ask& a : kAsks) list_.push_back({a.label, with("ask", "s", a.request), ""});
            } else if (id == "moves") {
                list_.push_back({"Dance", simple("dance"), ""});
                list_.push_back({"Wave & greet", simple("wave"), ""});
                for (int f = 0; f < 6; ++f) list_.push_back({std::string{"Face: "} + kFaces[f], with("face", "n", f), ""});
            } else if (id == "lights") {
                list_.push_back({"Lights off", light("off", nullptr), ""});
                list_.push_back({"Alive (its mood)", light("alive", nullptr), ""});
                list_.push_back({"Rainbow", light("rainbow", nullptr), ""});
                for (const Colour& c : kColours) list_.push_back({c.label, light("solid", c.hex), ""});
            } else if (id == "volume") {
                list_.push_back({"Quiet", with("vol", "v", 25), ""});
                list_.push_back({"Medium", with("vol", "v", 55), ""});
                list_.push_back({"Loud", with("vol", "v", 90), ""});
            } else if (id == "my") {
                for (const auto& m : nfc::saved()) list_.push_back({m.label, with("my", "i", m.id), ""});
                if (list_.empty()) list_status_ = "None yet: make them on the robot's web page";
            } else if (id == "more") {
                list_.push_back({"Open an app...", "", "apps"});
                list_.push_back({"Volume...", "", "volume"});
                list_.push_back({"Pause / resume", with("media", "c", "pause"), ""});
                list_.push_back({"Stop playing", with("media", "c", "stop"), ""});
                list_.push_back({"My cards...", "", "my"});
                if (nfc::hooks().choices != nullptr) {
                    for (auto& x : nfc::hooks().choices()) list_.push_back(std::move(x));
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
            }
        } else if (id == "videos") {
            if (!sd::mounted() && !sd::mount()) {
                status = "No SD card";
            } else if (auto l = sd::list(sd::kVideos)) {
                for (const auto& e : *l) {
                    if (e.name.empty() || e.name[0] == '.') continue;
                    if (!e.dir && !sd_music::tags::is_audio(e.name)) continue;
                    const std::string name = e.dir ? e.name : e.name.substr(0, e.name.rfind('.'));
                    out.push_back({name, play_action(sd_music::ref_for(std::string{sd::kVideos} + "/" + e.name), name), ""});
                }
                if (out.empty()) status = "No videos yet: copy them with tools/sd_push.py";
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

    // What the list page shows: all of a short list, else seven of it and
    // "More >" (which comes round to the start again).
    std::vector<Choice> visible_locked() const
    {
        if (list_.size() <= kCells) return list_;
        const std::size_t per = kCells - 1;
        const std::size_t from = std::min(list_page_ * per, list_.size() - 1);
        std::vector<Choice> out(list_.begin() + static_cast<std::ptrdiff_t>(from),
                                list_.begin() + static_cast<std::ptrdiff_t>(std::min(from + per, list_.size())));
        out.resize(per); // empty cells keep "More >" in the last place
        out.push_back({"More >", "", kNextPage});
        return out;
    }

    void draw_list(avatar::RichCanvas& cv)
    {
        std::lock_guard lock{list_mutex_};
        header(cv, list_title_.c_str());
        const ui::Skin& sk = ui::skin();
        const auto cells = visible_locked();
        for (int i = 0; i < static_cast<int>(cells.size()) && i < kCells; ++i) {
            if (cells[static_cast<std::size_t>(i)].label.empty()) continue;
            int x, y;
            grid(i, x, y);
            sk.button(cv, x, y, kBtnW, kBtnH, cells[static_cast<std::size_t>(i)].label.c_str(), false);
        }
        const std::size_t pages = list_.size() <= kCells ? 1 : (list_.size() + kCells - 2) / (kCells - 1);
        footer(cv, !list_status_.empty() ? list_status_
                   : pages > 1           ? "Page " + std::to_string(list_page_ + 1) + " of " + std::to_string(pages)
                                         : std::string{adding_ ? "Pick what the card does next" : "Pick what a card should do"});
    }

    void tap_list(int x, int y)
    {
        Choice c;
        std::string id, title;
        {
            std::lock_guard lock{list_mutex_};
            const auto cells = visible_locked();
            const int i = cell_at(x, y, cells.size());
            if (i < 0 || cells[static_cast<std::size_t>(i)].label.empty()) return;
            c = cells[static_cast<std::size_t>(i)];
            if (c.list == kNextPage) {
                const std::size_t pages = (list_.size() + kCells - 2) / (kCells - 1);
                list_page_ = (list_page_ + 1) % pages;
                mark_dirty();
                return;
            }
            id = list_id_;
            title = list_title_;
        }
        if (!c.list.empty()) { // a list inside a list (More > Volume): Back returns here
            parent_id_ = id;
            parent_title_ = title;
            open_list(c.list, c.label);
            return;
        }
        if (c.action.empty()) return;
        from_list_ = true;
        choose(c.action);
    }

    // ---- confirm: write or link --------------------------------------------------------

    // The card does this; while adding a step, this as well as what it had.
    void choose(const std::string& action)
    {
        if (adding_) steps_.push_back(action);
        else steps_ = {action};
        adding_ = false;
        action_ = nfc::combine(steps_);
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
        sk.button(cv, 6, kTryY, kBtnW, 42, "Try it now", false);
        if (steps_.size() < kMaxSteps) sk.button(cv, 6 + kBtnW + kGap, kTryY, kBtnW, 42, "+ Add a step", false);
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
        } else if (hit(x, y, 6, kTryY - 4, kBtnW, 46)) {
            screens::remove(*this); // show the face while it runs
            nfc::run_action(action_);
        } else if (steps_.size() < kMaxSteps && hit(x, y, 6 + kBtnW + kGap, kTryY - 4, kBtnW, 46)) {
            adding_ = true; // back to the grid: the next pick joins this card
            parent_id_.clear();
            page_ = Page::Main;
            mark_dirty();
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
            adding_ = false;
            mark_dirty();
        }
    }

    Page page_ = Page::Main;
    std::mutex list_mutex_;
    std::string list_id_, list_title_, list_status_;
    std::vector<Choice> list_;
    std::size_t list_page_ = 0;               // list_mutex_
    std::string parent_id_, parent_title_;    // the list this one was opened from, if any
    bool from_list_ = false;
    std::string action_;                      // what the card will do: steps_ combined
    std::vector<std::string> steps_;          // a combo's steps, in order
    bool adding_ = false;                     // picking another step for the card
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
