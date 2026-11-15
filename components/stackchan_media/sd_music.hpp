// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <string>
#include <vector>

#include "media_player.hpp"
#include "shared_state.hpp"

// Music from the microSD card: songs anywhere under /sd/music (MP3, M4A /
// AAC, FLAC, WAV, Ogg Vorbis / Opus), played on the robot with no PC. Copy
// them with a card reader, or over Wi-Fi with core tools/sd_push.py.
// Videos too: an .avi anywhere under /sd/videos (or /sd/music), MJPEG at most
// 320 x 240 with PCM sound (sd_avi.hpp); sd_push.py converts any video to that.
//
// Refs are "sd:" + the path: "sd:/sd/music/Album/01 Song.mp3" (a song) or
// "sd:/sd/music/Album" (a folder: its songs in order).
namespace stackchan::app::sd_music {

inline constexpr const char* kPrefix = "sd:";

struct Options {
    // The Music app and its Now Playing place. A tier with its own media app
    // (Roombot) leaves them out and opens sd_music::open() from it.
    bool app = true;
    // The play_media / media_control tools. A tier with its own play_media
    // (Roombot: the hub's library) leaves them out.
    bool tools = true;
};

// Registers the "sd:" provider, the remote's play / control routes and, by
// `options`, the Music app and the tools. Call from the tier's init, after
// media::init and photo::init (the card).
void init(SharedState& state, const Options& options = {});

void open();        // the browser at /sd/music
void open_videos(); // the same at /sd/videos

// A song's or folder's ref, and back.
std::string ref_for(const std::string& path);
std::string path_of(const std::string& ref);

// The songs of a folder in order (subfolders included, up to `max`), for
// play(); empty if none / no card.
std::vector<media::QueueItem> folder_queue(const std::string& dir, std::size_t max = 500);
// A file -> it and the songs after it in its folder; a folder -> folder_queue.
std::vector<media::QueueItem> queue_for(const std::string& ref);

// Finds a folder or song by name for the assistant / an NFC card ("abbey
// road", "the beatles"): a folder matching every word plays whole, else the
// best song and what follows it. Blocks (walks the card): call it on the
// worker. Empty queue + `why` if nothing matches.
std::vector<media::QueueItem> search(const std::string& query, std::string& title, std::string& why);

// Play a ref (song or folder), optionally shuffled, and open the player.
// Blocks on the card: worker. False + `why` if there's nothing to play.
bool play(const std::string& ref, bool shuffle, std::string& why);
// Everything on the card, shuffled.
bool shuffle_all(std::string& why);

} // namespace stackchan::app::sd_music
