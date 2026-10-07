// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <cstdio>
#include <vector>

// An M4A / M4B's audio track, read straight from its sample tables, so a
// seek (or resuming an audiobook hours in) jumps to the right frame instead
// of decoding everything before it. The tables stay on the card: they're
// read in small windows (a 20-hour book has a million frames).
namespace stackchan::app::sd_music::m4a {

struct Index {
    std::uint32_t timescale = 0;
    std::uint64_t duration = 0; // in timescale units
    std::uint32_t rate = 0, channels = 0;
    bool aac = false;           // 'mp4a' (else ALAC or something else: not for this reader)
    // From the AudioSpecificConfig (esds), for the ADTS header each frame gets.
    std::uint8_t object_type = 2, sr_index = 4, ch_config = 2;

    long stts_off = 0; // where each table's entries start
    std::uint32_t stts_n = 0;
    long stsc_off = 0;
    std::uint32_t stsc_n = 0;
    long stsz_off = 0;
    std::uint32_t stsz_const = 0, stsz_n = 0;
    long stco_off = 0;
    std::uint32_t stco_n = 0;
    bool co64 = false;
};

// The first audio track's tables. False if there's none we can read.
bool read_index(std::FILE* f, long file_size, Index& out);

// Walks the frames from any one on: where each sits in the file and how big.
class Reader {
public:
    Reader(std::FILE* tables, const Index& index) : f_(tables), ix_(index) {}
    // Position on `sample` (0-based). False if past the end.
    bool seek(std::uint32_t sample);
    // The next frame; false at the end (or on a read error).
    bool next(long& offset, std::uint32_t& size);

    // stts: the frame playing at `t` (timescale units), and when one starts.
    std::uint32_t sample_at(std::uint64_t t);
    std::uint64_t time_of(std::uint32_t sample);

private:
    std::uint32_t u32_at(long off);
    std::uint32_t sample_size(std::uint32_t sample);
    long chunk_offset(std::uint32_t chunk); // 1-based
    void stsc_entry(std::uint32_t i, std::uint32_t& first_chunk, std::uint32_t& per_chunk);

    std::FILE* f_;
    const Index& ix_;
    std::uint32_t sample_ = 0;      // the next one next() returns
    std::uint32_t chunk_ = 0;       // 1-based, the chunk it's in
    std::uint32_t in_chunk_ = 0;    // its index inside the chunk
    std::uint32_t per_chunk_ = 0;   // frames in this chunk
    std::uint32_t stsc_i_ = 0;      // the stsc entry for this chunk
    std::uint32_t next_first_ = 0;  // the next stsc entry's first chunk (0 = none)
    long offset_ = 0;               // of the next frame
    // stsz window: frame sizes [win_first, win_first + win.size()).
    std::vector<std::uint32_t> win_;
    std::uint32_t win_first_ = 0;
};

// The 7-byte ADTS header for a raw AAC frame of `size` bytes.
void adts_header(const Index& ix, std::uint32_t size, std::uint8_t out[7]);

} // namespace stackchan::app::sd_music::m4a
