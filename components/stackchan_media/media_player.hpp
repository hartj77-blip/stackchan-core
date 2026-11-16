// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "shared_state.hpp"

// The media player's engine, shared by every tier: PCM audio through the
// speaker as the master clock, MJPEG frames handed to the player screen,
// subtitle cues. The sound comes from sources (media_source.hpp): the
// microSD card in the core, Roombot's PC hub on top. While anything is
// playing the conversation is paused (audio_owner) and the head is held
// still (servo_masked).
namespace stackchan::app::media {

struct QueueItem {
    std::string ref;
    std::string title;
};

// What a tier adds to playback (all optional).
struct Hooks {
    // The sleep timer (the More page's Sleep tile): minutes left, 0 = off.
    // Without them the tile isn't shown.
    int (*sleep_minutes)() = nullptr;
    void (*set_sleep)(int minutes) = nullptr;
};

// Starts the engine (the PCM ring in PSRAM, the media-net and media-audio
// tasks). Playback borrows the conversation's internal-RAM speaker buffers
// (app::speaker_buffers()).
void init(SharedState& state, const Hooks& hooks = {});
const Hooks& hooks();

// Start `queue[index]`, then continue through the queue. start_ms = -1
// resumes where the source says it was left.
void play(std::vector<QueueItem> queue, std::size_t index, std::int32_t start_ms = -1, bool video = true);
void stop();
void toggle_pause();
// Pause for an interruption (an alarm ringing): true if it was playing. Waits
// until the speaker is free. resume_after_interrupt() carries on, unless the
// user has since resumed, stopped or started something else.
bool pause_for_interrupt();
void resume_after_interrupt();
// A pat on the head while playing: pause for the assistant, and pick up
// again once the conversation is over (unless playback was touched since).
void pause_for_talk();
void resume_after_talk();
void seek_to(std::uint32_t ms);
void seek_relative(std::int32_t delta_ms);
void next();
void previous();
// 0..255. `show` flashes the level on the back LED ring (off for the boot
// restore of the saved volume).
void set_volume(int v, bool show = true);
int volume();
// Loudness of the audio being heard right now, 0..1 (0 when nothing plays).
// Lock-free: for the LED ring's beat reaction.
float current_level();

enum class State { Idle, Connecting, Buffering, Playing, Paused, Error };

// Library details of what's playing (from the source's Info).
struct Meta {
    std::string album, album_artist, genre, codec;
    int year = 0, track = 0, disc = 0, plays = 0, kbps = 0;
    float khz = 0;
    bool favorite = false;
    bool known = false; // a library item (play count, favourite): Jellyfin via the hub
};

struct Status {
    State state = State::Idle;
    std::string title;
    std::string artist; // songs; empty for video / unknown
    Meta meta;
    std::string ref;
    std::string error;
    bool video = false;
    int video_w = 0, video_h = 0;
    bool spoken = false; // audiobook / podcast: skip -15 / +30 instead of -30 / +30
    bool readalong = false; // a read-along book: the player shows the spoken word
    std::uint32_t position_ms = 0;
    std::uint32_t duration_ms = 0;
    std::size_t queue_index = 0, queue_size = 0;
    std::uint32_t frames_shown = 0, frames_dropped = 0; // this session, for diagnostics
    std::uint32_t frames_overflow = 0, frames_queued = 0;
};
Status status();
// Mark / unmark what's playing as a favourite (its provider's library):
// shows at once, the call runs on the worker (reverted if it fails).
void set_favorite(bool on);
bool can_favorite(); // what's playing is a library item its provider can favourite
bool active();  // anything but Idle
bool playing(); // sound is coming out (not paused / buffering)

// For the player screen (render task): the newest frame due at the current
// position (older ones are dropped). Returns false if nothing new.
bool take_due_frame(std::vector<std::uint8_t>& jpg_out);
// Where the current queue came from: an album / folder ref, set by the
// browser after play() (which clears it). Empty ref = a single item or a
// search / shuffle. Used to save "what's playing" to an NFC card.
struct Source {
    std::string ref, title;
};
void set_source(std::string ref, std::string title);
Source source();

// An item's cover / full-screen art from its provider (media_source.hpp):
// null while it's being fetched (ready() is called when it lands) or if
// there's none.
const std::vector<std::uint8_t>* cover(const std::string& ref, int size, std::function<void()> ready);
const std::vector<std::uint8_t>* art(const std::string& ref, std::function<void()> ready);

// Subtitle text to show right now (empty = none). hold_ms keeps a cue that
// just ended until the next one starts, up to that long (read-along words
// stay up through the pause between sentences).
std::string current_subtitle(std::uint32_t hold_ms = 0);

// Read-along: the words spoken so far that started at or after from_ms,
// oldest first (the last ~32 and those queued up to now).
struct Word {
    std::uint32_t start_ms;
    std::string text;
};
std::vector<Word> spoken_words(std::uint32_t from_ms);

// A read-along book's chapters (none for anything else). chapter_at = the
// one playing at `ms`, -1 before the first.
std::size_t chapter_count();
std::uint32_t chapter_start(std::size_t i);
std::string chapter_title(std::size_t i);
int chapter_at(std::uint32_t ms);

} // namespace stackchan::app::media
