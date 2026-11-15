// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// SD music's wiring: the provider, the Music app and the assistant's
// play_media / media_control tools.

#include "sd_music.hpp"

#include <algorithm>
#include <random>

#include <cJSON.h>
#include <esp_log.h>
#include <esp_random.h>

#include "app_launcher.hpp"
#include "media_remote.hpp"
#include "media_tools.hpp"
#include "player_screen.hpp"
#include "sd_card.hpp"
#include "sd_internal.hpp"
#include "tools.hpp"

namespace stackchan::app::sd_music {

namespace {

constexpr const char* kTag = "sd-music";

namespace conv = conversation;
using tools::result;
using tools::str_arg;
using tools::tool;

std::uint16_t rgb(std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    return static_cast<std::uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

std::vector<conv::ToolDefinition> definitions()
{
    return {
        tool("play_media",
             "Play music or a video from your microSD card: a song, album, artist, folder or video by name. Albums "
             "and artists are folders and play in order. Say shuffle for a random order; to shuffle everything "
             "give query \"everything\".",
             R"({"type":"object","properties":{)"
             R"("query":{"type":"string","description":"song, album, artist, folder or video name, or everything"},)"
             R"("shuffle":{"type":"boolean"}},"required":["query"]})"),
        media_tools::control_definition(),
    };
}

std::optional<std::string> dispatch(const std::string& name, const std::string& args_json,
                                    std::function<void()>& after_reply)
{
    if (name != "play_media" && name != "media_control") return std::nullopt;
    cJSON* args = cJSON_Parse(args_json.c_str());
    std::string out;
    if (name == "media_control") {
        out = media_tools::control(args, after_reply);
    } else {
        const std::string query = str_arg(args, "query");
        const bool shuffle = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args, "shuffle"));
        const std::string q = tools::lower(query);
        std::vector<media::QueueItem> queue;
        std::string title, why;
        if (q.empty() || q == "everything" || q == "all" || q == "music" || q == "anything") {
            queue = folder_queue(sd::kMusic);
            title = "everything on the card";
            if (queue.empty()) why = "there are no songs on the SD card yet";
        } else {
            queue = search(query, title, why);
        }
        if (queue.empty()) {
            out = result(false, why);
        } else {
            if (shuffle) std::shuffle(queue.begin(), queue.end(), std::mt19937{esp_random()});
            const std::string first = queue.front().title;
            ESP_LOGI(kTag, "play_media '%s' -> %s (%u queued)", query.c_str(), first.c_str(),
                     static_cast<unsigned>(queue.size()));
            after_reply = [queue = std::move(queue)]() mutable {
                media::play(std::move(queue), 0, -1, true);
                media_ui::open_player();
            };
            std::string msg = (shuffle ? "shuffling \"" : "starting \"") + first + "\"";
            if (first != title) msg += " from \"" + title + "\"";
            out = result(true, msg);
        }
    }
    cJSON_Delete(args);
    return out;
}

} // namespace

void init(SharedState&, const Options& options)
{
    detail::register_provider();
    media::remote_init(); // POST play / control, "media" in status
    if (!options.tools && !options.app) return;
    if (options.tools) {
        tools::add({.instructions = " You can play music and videos from your microSD card with play_media (albums "
                                "and artists are folders; videos show on your screen); media_control pauses, "
                                "skips and changes the volume.",
                .definitions = definitions,
                .dispatch = dispatch});
    }
    if (!options.app) return;
    launcher::register_app({"Music", "SD card", rgb(90, 110, 220), [] { open(); },
                            [] {
                                using media::State;
                                const State st = media::status().state;
                                return std::string{st == State::Idle     ? ""
                                                   : st == State::Paused ? "Paused"
                                                                         : "Playing"};
                            },
                            "media"});
    launcher::register_app({"Videos", "SD card", rgb(200, 80, 110), [] { open_videos(); }, [] { return std::string{}; },
                            "videos", "videos"});
    // Next to them, not at the end of the list: what's on, and the way back to it.
    launcher::register_app({"Now Playing", "nothing yet", rgb(150, 100, 220), [] { media_ui::open_player(); },
                            [] {
                                const media::Status st = media::status();
                                return st.state == media::State::Idle ? std::string{} : st.title;
                            },
                            "player", "player"});
}

} // namespace stackchan::app::sd_music
