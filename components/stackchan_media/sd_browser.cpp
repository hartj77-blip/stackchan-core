// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// The Music app: the card's /sd/music folders and songs, drawn with the
// theme's list rows.
//
//   [<]  Music                       [Shuffle] [X]
//   > Now playing    Song - Artist                  (while something plays)
//     Jump to a letter                               (more than 12 entries)
//   [art] Abbey Road                            >    a folder (its cover)
//         01 Come Together                           a song
//
// A folder adds "Play all" on top. Swipe up / down scrolls three rows.

#include "sd_music.hpp"
#include "ui_theme/theme.hpp"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <string>
#include <vector>

#include <esp_timer.h>

#include "player_screen.hpp"
#include "screens.hpp"
#include "sd_card.hpp"
#include "sd_internal.hpp"
#include "sd_tags.hpp"
#include "worker.hpp"

namespace stackchan::app::sd_music {

namespace {

using screens::kH;
using screens::kW;

std::string stem(const std::string& name)
{
    const std::size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

// '#' for anything that doesn't start with a letter.
char letter_of(const std::string& name)
{
    for (const char ch : name) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalpha(c)) return static_cast<char>(std::toupper(c));
        if (std::isdigit(c) || c >= 0x80) return '#';
    }
    return '#';
}

class BrowserScreen final : public screens::Screen {
public:
    void enter(const std::string& path, const std::string& title)
    {
        std::lock_guard lock{mutex_};
        levels_.push_back(Level{.path = path, .title = title});
        load_locked();
        mark_dirty();
    }
    void reset()
    {
        std::lock_guard lock{mutex_};
        levels_.clear();
    }

    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        // The now-playing row tracks the song; refresh it every second.
        const bool playing = media::active();
        if (!take_dirty() && !(playing && now - last_ms_ > 1000)) return false;
        last_ms_ = now;
        std::lock_guard lock{mutex_};
        const ui::Skin& sk = ui::skin();
        sk.background(cv);
        if (levels_.empty()) return true;
        Level& lv = levels_.back();

        screens::Header hdr;
        hdr.title = lv.title.c_str();
        hdr.back = levels_.size() > 1 || screens::has_below(*this);
        hdr.icon = "media";
        if (!lv.songs_or_folders.empty() && !videos_locked()) hdr.action = "Shuffle";
        screens::draw_header(cv, hdr);

        if (jump_) {
            draw_letters(cv, lv);
            sk.finish(cv);
            return true;
        }
        rows_ = rows_locked(lv, playing);
        if (rows_.empty()) {
            sk.message(cv, !lv.error.empty() ? lv.error.c_str()
                           : lv.loading      ? "Loading..."
                           : levels_.size() > 1  ? "Empty"
                           : videos_locked()     ? "No videos yet: copy them with tools/sd_push.py"
                                                 : "No songs yet: put them in the music folder on the SD card");
            sk.finish(cv);
            return true;
        }
        lv.scroll = std::clamp(lv.scroll, 0, std::max(0, static_cast<int>(rows_.size()) - kVisible));
        for (int r = 0; r < kVisible; ++r) {
            const std::size_t i = static_cast<std::size_t>(lv.scroll + r);
            if (i >= rows_.size()) break;
            draw_row(cv, rows_[i], list_y() + r * kRowH, static_cast<int>(i));
        }
        if (static_cast<int>(rows_.size()) > kVisible) { // scroll hint
            const int track = kH - list_y() - 4;
            const int n = static_cast<int>(rows_.size());
            const int th = std::max(12, track * kVisible / n);
            const int ty = list_y() + (track - th) * lv.scroll / std::max(1, n - kVisible);
            cv.fillRect(kW - 3, ty, 2, th, ui::c565(cv, sk.ink(ui::Ink::Dim)));
        }
        sk.finish(cv);
        return true;
    }

    // Back: out of the letter jump, up a folder, else off the stack.
    bool on_back() override
    {
        std::lock_guard lock{mutex_};
        if (jump_) {
            jump_ = false;
            return true;
        }
        if (levels_.size() > 1) {
            levels_.pop_back();
            return true;
        }
        levels_.clear();
        return false;
    }

    void on_tap(int x, int y) override
    {
        std::unique_lock lock{mutex_};
        if (levels_.empty()) return;
        if (screens::hit_close(x, y)) {
            levels_.clear();
            jump_ = false;
            lock.unlock();
            screens::close_all();
            return;
        }
        if (screens::hit_back(x, y)) {
            lock.unlock();
            screens::back();
            return;
        }
        Level& lv = levels_.back();
        if (!lv.songs_or_folders.empty() && !videos_locked() && screens::hit_header_action(x, y)) {
            const std::string path = lv.path;
            lock.unlock();
            start(ref_for(path), true);
            return;
        }
        if (jump_) {
            tap_letter(lv, x, y);
            return;
        }
        if (y < list_y()) return;
        const std::size_t i = static_cast<std::size_t>(lv.scroll + (y - list_y()) / kRowH);
        if (i >= rows_.size()) return;
        const Row row = rows_[i];
        switch (row.kind) {
        case Kind::NowPlaying:
            lock.unlock();
            media_ui::open_player();
            return;
        case Kind::Jump:
            jump_ = true;
            mark_dirty();
            return;
        case Kind::PlayAll: {
            const std::string path = lv.path;
            lock.unlock();
            start(ref_for(path), false);
            return;
        }
        case Kind::Folder:
            levels_.push_back(Level{.path = lv.path + "/" + row.name, .title = row.name});
            load_locked();
            mark_dirty();
            return;
        case Kind::Song: {
            // This song and the ones after it in this folder: the list is
            // already here, so no card I/O (and no wait behind covers).
            std::vector<media::QueueItem> q;
            bool on = false;
            for (const auto& e : lv.songs_or_folders) {
                if (e.dir) continue;
                if (e.name == row.name) on = true;
                if (on && q.size() < 500) q.push_back({ref_for(lv.path + "/" + e.name), stem(e.name)});
            }
            const std::string src = lv.path, title = lv.title;
            const bool folder = levels_.size() > 1;
            lock.unlock();
            media::play(std::move(q), 0, -1, true);
            if (folder) media::set_source(ref_for(src), title);
            media_ui::open_player();
            return;
        }
        }
    }

    void on_swipe(int dx, int dy) override
    {
        const int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        std::lock_guard lock{mutex_};
        if (levels_.empty() || jump_ || ady <= adx) return;
        levels_.back().scroll += dy < 0 ? 3 : -3;
        mark_dirty();
    }

private:
    static constexpr int kRowH = 49, kThumb = 44, kVisible = 4;
    static int list_y() { return screens::content_y() - 2; }

    enum class Kind { NowPlaying, Jump, PlayAll, Folder, Song };
    struct Row {
        Kind kind;
        std::string name; // folder / file name
    };
    struct Entry {
        std::string name;
        bool dir;
    };
    struct Level {
        std::string path, title;
        std::vector<Entry> songs_or_folders{}; // folders first, then songs; sorted
        std::size_t songs = 0;
        int scroll = 0;
        bool loading = false;
        std::string error{};
    };

    void load_locked()
    {
        Level& lv = levels_.back();
        lv.loading = true;
        const std::string path = lv.path;
        const std::size_t depth = levels_.size();
        worker::submit([this, path, depth] {
            std::vector<Entry> out;
            std::size_t songs = 0;
            std::string error;
            if (!sd::mounted() && !sd::mount()) {
                error = "No SD card";
            } else if (auto l = sd::list(path)) {
                std::vector<Entry> dirs, files;
                for (const auto& e : *l) {
                    if (e.name.empty() || e.name[0] == '.') continue;
                    if (e.dir) dirs.push_back({e.name, true});
                    else if (tags::is_audio(e.name)) files.push_back({e.name, false});
                }
                auto by_name = [](const Entry& a, const Entry& b) { return detail::natural_less(a.name, b.name); };
                std::sort(dirs.begin(), dirs.end(), by_name);
                std::sort(files.begin(), files.end(), by_name);
                songs = files.size();
                out = std::move(dirs);
                out.insert(out.end(), files.begin(), files.end());
            } else {
                error = sd::describe(l.error());
            }
            std::lock_guard lock{mutex_};
            if (levels_.size() != depth || levels_.back().path != path) return; // navigated away
            Level& lv = levels_.back();
            lv.loading = false;
            lv.error = error;
            lv.songs_or_folders = std::move(out);
            lv.songs = songs;
            mark_dirty();
        });
    }

    std::vector<Row> rows_locked(const Level& lv, bool playing) const
    {
        std::vector<Row> rows;
        const bool root = levels_.size() == 1;
        if (root && playing) rows.push_back({Kind::NowPlaying, {}});
        if (lv.songs_or_folders.size() > 12) rows.push_back({Kind::Jump, {}});
        if (!root && !lv.songs_or_folders.empty()) rows.push_back({Kind::PlayAll, {}});
        for (const auto& e : lv.songs_or_folders) rows.push_back({e.dir ? Kind::Folder : Kind::Song, e.name});
        return rows;
    }

    void draw_row(avatar::RichCanvas& cv, const Row& row, int y, int index)
    {
        const ui::Skin& sk = ui::skin();
        ui::ListRowSpec r;
        r.index = index;
        switch (row.kind) {
        case Kind::NowPlaying: {
            const media::Status st = media::status();
            r.title = st.state == media::State::Paused ? "Paused" : "Now playing";
            r.sub = st.artist.empty() ? st.title : st.title + " - " + st.artist;
            r.chevron = true;
            break;
        }
        case Kind::Jump:
            r.title = "Jump to a letter";
            r.sub = "A - Z";
            r.chevron = true;
            break;
        case Kind::PlayAll:
            r.title = "Play all";
            r.sub = std::to_string(levels_.back().songs) + (videos_locked() ? " video" : " song") +
                    (levels_.back().songs == 1 ? "" : "s") +
                    (levels_.back().songs < levels_.back().songs_or_folders.size() ? " and folders" : "");
            break;
        case Kind::Folder:
            r.title = row.name;
            r.chevron = true;
            r.thumb = kThumb;
            break;
        case Kind::Song: r.title = stem(row.name); break;
        }
        sk.list_row(cv, ui::Rect{0, y, kW, kRowH}, r);
        if (row.kind != Kind::Folder) return;
        const std::string ref = ref_for(levels_.back().path + "/" + row.name);
        if (const auto* jpg = media::cover(ref, kThumb, [this] { mark_dirty(); })) {
            cv.setClipRect(6, y + 3, kThumb, kThumb);
            cv.drawJpg(jpg->data(), jpg->size(), 6, y + 3);
            cv.clearClipRect();
            sk.picture(cv, ui::Rect{6, y + 3, kThumb, kThumb});
        } else {
            cv.fillRect(6, y + 3, kThumb, kThumb, ui::c565(cv, sk.ink(ui::Ink::Surface2)));
        }
    }

    // ---- A - Z: 7 x 4 big letters; ones with nothing under them are dim ----
    static constexpr int kCols = 7, kRowsL = 4;
    static constexpr const char* kLetters = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    static int cell_w() { return (kW - 8) / kCols; }
    static int cell_h() { return (kH - screens::content_y() - 4) / kRowsL; }

    void draw_letters(avatar::RichCanvas& cv, const Level& lv)
    {
        const ui::Skin& sk = ui::skin();
        for (int i = 0; i < 27; ++i) {
            const char l = kLetters[i];
            const bool has = std::any_of(lv.songs_or_folders.begin(), lv.songs_or_folders.end(),
                                         [&](const Entry& e) { return letter_of(e.name) == l; });
            const int x = 4 + (i % kCols) * cell_w(), y = screens::content_y() + (i / kCols) * cell_h();
            const char label[2] = {l, 0};
            ui::TileSpec t;
            t.label = label;
            t.enabled = has;
            sk.tile(cv, ui::Rect{x + 1, y + 1, cell_w() - 2, cell_h() - 2}, t);
        }
    }

    void tap_letter(Level& lv, int x, int y)
    {
        if (y < screens::content_y()) return;
        const int col = std::clamp((x - 4) / cell_w(), 0, kCols - 1);
        const int row = (y - screens::content_y()) / cell_h();
        const int i = row * kCols + col;
        if (row >= kRowsL || i >= 27) return;
        const char l = kLetters[i];
        const bool playing = media::active();
        const auto rows = rows_locked(lv, playing);
        for (std::size_t k = 0; k < rows.size(); ++k) {
            if ((rows[k].kind == Kind::Folder || rows[k].kind == Kind::Song) && letter_of(rows[k].name) == l) {
                lv.scroll = static_cast<int>(k);
                jump_ = false;
                mark_dirty();
                return;
            }
        }
    }

    static void start(const std::string& ref, bool shuffle)
    {
        // Card I/O off the touch task; the player opens when it's queued.
        worker::submit([ref, shuffle] {
            std::string why;
            (void)play(ref, shuffle, why);
        });
    }

    // The Videos app (rooted at /sd/videos): no Shuffle, "videos" for "songs".
    bool videos_locked() const { return !levels_.empty() && levels_.front().path == sd::kVideos; }

    std::mutex mutex_;
    std::vector<Level> levels_;
    std::vector<Row> rows_; // as last drawn (taps read them)
    bool jump_ = false;
    std::uint32_t last_ms_ = 0;
};

BrowserScreen g_browser;

} // namespace

void open()
{
    g_browser.reset();
    g_browser.enter(sd::kMusic, "Music");
    screens::push(g_browser);
}

void open_videos()
{
    g_browser.reset();
    g_browser.enter(sd::kVideos, "Videos");
    screens::push(g_browser);
}

} // namespace stackchan::app::sd_music
