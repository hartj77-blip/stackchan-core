// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

// A video on the SD card: an AVI of Motion-JPEG frames (at most the screen's
// 320 x 240, baseline) interleaved with PCM sound, which is what core
// tools/sd_push.py turns any video into. Read chunk by chunk, in file order:
// the frames go to the player as they are, the sound to the speaker, whose
// back-pressure paces the reading. No decoder, no index in memory.
namespace stackchan::app::sd_music::avi {

struct Index {
    int width = 0, height = 0;
    std::uint32_t us_per_frame = 0;
    std::uint32_t frames = 0;
    std::uint32_t duration_ms = 0;
    bool mjpeg = false;
    int video_stream = -1, audio_stream = -1;

    // The sound track (WAVEFORMATEX). format_tag 1 = PCM, the only one played.
    std::uint32_t format_tag = 0, rate = 0, channels = 0, bits = 0, block_align = 0;

    long movi_base = 0; // the 'movi' fourcc: what the idx1 offsets count from
    long movi_off = 0;  // the first chunk
    long movi_end = 0;
    long idx_off = 0;   // idx1's entries (16 bytes each), 0 = none
    std::uint32_t idx_n = 0;

    bool pcm() const
    {
        return audio_stream >= 0 && format_tag == 1 && rate > 0 && channels > 0 && block_align > 0 &&
               (bits == 8 || bits == 16);
    }
};

// Reads the headers. False if it isn't an AVI with an MJPEG picture.
bool read_index(std::FILE* f, long file_size, Index& out);

// Where to start reading for `ms`: the chunk of that frame, its number and
// the sound bytes before it.
struct SeekPoint {
    long off = 0;
    std::uint32_t frame = 0;
    std::uint64_t audio_bytes = 0;
};
// Walks idx1 on the card (or, without one, the chunk headers). False = past the end.
bool seek_point(std::FILE* f, const Index& ix, std::uint32_t ms, SeekPoint& out);

struct Chunk {
    enum class Kind { Video, Audio, Other };
    Kind kind = Kind::Other;
    std::uint32_t size = 0;
};

// The chunks of 'movi' from `off` on. After next(), read() the chunk's bytes
// (all, some or none of them); next() steps over the rest.
class Reader {
public:
    Reader(std::FILE* f, const Index& ix, long off) : f_(f), ix_(ix), next_(off) {}
    bool next(Chunk& out);
    bool read(std::uint8_t* dst, std::size_t n);
    long chunk_off() const { return hdr_; } // the current chunk's header

private:
    std::FILE* f_;
    const Index& ix_;
    long next_;      // the next chunk's header
    long at_ = -1;   // where the file is now (-1 = unknown)
    long left_ = 0;  // unread bytes of the current chunk
    long hdr_ = 0;
};

} // namespace stackchan::app::sd_music::avi
