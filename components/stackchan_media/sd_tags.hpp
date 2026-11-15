// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

// What's in a song file on the SD card, read from its headers without
// decoding: the format, tags (ID3v2/v1, FLAC and Ogg Vorbis comments, MP4
// ilst, WAV LIST/INFO), length, rate, where the audio starts, an embedded
// cover and (MP3) the Xing seek table.
namespace stackchan::app::sd_music::tags {

enum class Format { Unknown, Mp3, Aac, M4a, Flac, Wav, Ogg, Avi };

// By the file name's extension.
Format format_of(const std::string& path);
bool is_audio(const std::string& name); // anything the player plays: a song, or a video (AVI)
const char* codec_name(Format f);

struct Probe {
    Format format = Format::Unknown;
    std::string title, artist, album, album_artist, genre;
    int year = 0, track = 0, disc = 0;

    std::uint32_t rate = 0;     // source sample rate, Hz
    std::uint32_t channels = 0;
    std::uint32_t bits = 16;    // WAV / FLAC sample size
    std::uint32_t kbps = 0;
    std::uint32_t duration_ms = 0; // 0 = unknown
    bool opus = false;          // Ogg Opus (else Vorbis)
    std::uint32_t preskip = 0;  // Opus: samples at 48 kHz to drop at the start

    long file_size = 0;
    long audio_start = 0; // first byte of audio (after ID3v2 / FLAC metadata / WAV header)
    long audio_end = 0;   // one past the last (before ID3v1; WAV: end of data)

    // An embedded cover (APIC, FLAC PICTURE, MP4 covr): where its bytes are.
    long cover_offset = 0;
    std::uint32_t cover_len = 0;

    // MP3: a Xing / Info table of contents (100 points of the byte position by %).
    bool has_toc = false;
    std::array<std::uint8_t, 100> toc{};

    // M4A: the index ('moov') comes after the audio ('mdat'): the decoder
    // can't stream that.
    bool moov_after_mdat = false;

    // WAV: bytes per sample frame (all channels).
    std::uint32_t block_align = 0;
};

// Reads the headers of an open file. False = not a file of `format_of(path)`'s kind.
bool probe(std::FILE* f, const std::string& path, Probe& out);

// MP3: the byte to start decoding at for `ms` (Xing TOC, else proportional).
long mp3_offset_for(const Probe& p, std::uint32_t ms);

} // namespace stackchan::app::sd_music::tags
