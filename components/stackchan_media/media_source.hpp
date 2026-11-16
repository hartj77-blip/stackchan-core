// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "media_player.hpp"

// Where the player's sound (and pictures) come from. A provider turns one queue
// item (its ref) into PCM, video frames and subtitle cues, pushed into the
// engine through a Sink. The core has the microSD card ("sd:/sd/music/...",
// sd_music.hpp); Roombot adds its PC hub's stream as the default source.
//
// play() runs on the engine's media-net task (PSRAM stack, core 0) and blocks
// until the item ends, the engine moves on (Sink::alive() turns false: seek,
// pause, stop, next), or it fails. It may block in Sink::audio(): that's the
// back-pressure while the ring is full.
namespace stackchan::app::media {

// A read-along book's chapter: where it starts and what the player lists.
struct Chapter {
    std::uint32_t start_ms = 0;
    std::string title;
};

// What a source knows about the item, sent once before its first sample.
struct Info {
    std::string title;  // empty = keep the queue item's title
    std::string artist;
    Meta meta;
    std::uint32_t duration_ms = 0; // 0 = unknown (no seek bar)
    std::uint32_t rate = 24000;    // PCM sample rate, mono; at most kMaxRate
    int video_w = 0, video_h = 0;  // frames' size, 0 = no video
    bool spoken = false;           // audiobook / podcast: -15 / +30 skips
    bool readalong = false;        // subtitle cues are single words, shown big
    std::vector<Chapter> chapters; // a book's chapters, in order (none = no chapter list)
};

// The highest PCM rate a source may send: sources resample above it (the
// CoreS3's speaker gains nothing past 12 kHz of bandwidth, and the speaker
// buffers are sized for 100 ms at this rate).
inline constexpr std::uint32_t kMaxRate = 24000;

class Sink {
public:
    virtual ~Sink() = default;
    // False once the engine has moved on: return from play() soon.
    virtual bool alive() const = 0;
    // pts = where the stream starts (the start_ms asked for, or where it
    // really starts after a coarse seek).
    virtual void info(const Info& info, std::uint32_t pts_ms) = 0;
    // Mono PCM at Info::rate, in order, starting at pts_ms. Blocks while the
    // ring is full; returns early if !alive().
    virtual void audio(const std::int16_t* samples, std::size_t n, std::uint32_t pts_ms) = 0;
    // One baseline JPEG to show at pts_ms (sources with video only).
    virtual void video(std::uint32_t pts_ms, std::vector<std::uint8_t>&& jpg) = 0;
    virtual void subtitle(std::uint32_t start_ms, std::uint32_t end_ms, std::string text) = 0;
};

enum class End {
    Eof,     // played to the end: the engine drains the audio and moves on
    Aborted, // the sink went dead (seek / pause / stop / next) or the link dropped
    Error,   // couldn't play it: `error` says why, for the player
};

class Provider {
public:
    virtual ~Provider() = default;
    // start_ms = -1: from where it was left (a source that remembers), else 0.
    virtual End play(const std::string& ref, std::int32_t start_ms, bool video, Sink& sink, std::string& error) = 0;
    // Pausing keeps the item open and just stops the speaker (a local file),
    // instead of closing it and reopening at the position on resume (a
    // network stream, which would time out).
    virtual bool pause_in_place() const { return false; }
    // Where an item is at: every 30 s while playing, and when it's left
    // (paused, stopped, skipped, ended). Resume points (Jellyfin, the SD
    // card's .resume). Called with the engine's lock held: post it, don't block.
    virtual void progress(const std::string& ref, std::uint32_t pos_ms, std::uint32_t dur_ms)
    {
        (void)ref, (void)pos_ms, (void)dur_ms;
    }
    // Library favourites (the player's heart): only shown when true and the
    // item's Info had meta.known.
    virtual bool can_favorite() const { return false; }
    // Runs on the worker; returns the item's favourite state afterwards.
    virtual bool favorite(const std::string& ref, bool on)
    {
        (void)ref;
        return !on;
    }
    // The item's cover as a baseline JPEG about size x size px, or null and
    // fetch it in the background, calling ready() when it lands (the screen
    // redraws then). The pointer stays good until the next call.
    virtual const std::vector<std::uint8_t>* cover(const std::string& ref, int size, std::function<void()> ready)
    {
        (void)ref, (void)size, (void)ready;
        return nullptr;
    }
    // The cover for the whole 320 x 240 screen (tap the small one); null = none.
    virtual const std::vector<std::uint8_t>* art(const std::string& ref, std::function<void()> ready)
    {
        (void)ref, (void)ready;
        return nullptr;
    }
};

// `prefix` = the start of the refs it plays ("sd:"); "" = everything else
// (the default source). Register at init, before anything plays.
void register_provider(const char* prefix, Provider* provider);

} // namespace stackchan::app::media
