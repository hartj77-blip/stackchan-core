// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "sd_avi.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace stackchan::app::sd_music::avi {

namespace {

std::uint32_t le32(const std::uint8_t* p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint32_t le16(const std::uint8_t* p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8);
}

bool is(const std::uint8_t* p, const char* fourcc)
{
    return std::memcmp(p, fourcc, 4) == 0;
}

bool read_at(std::FILE* f, long off, std::uint8_t* dst, std::size_t n)
{
    return std::fseek(f, off, SEEK_SET) == 0 && std::fread(dst, 1, n, f) == n;
}

// "00dc" / "00db" = a frame of stream 0, "01wb" = sound of stream 1.
Chunk::Kind kind_of(const std::uint8_t* id, const Index& ix)
{
    if (id[0] < '0' || id[0] > '9' || id[1] < '0' || id[1] > '9') return Chunk::Kind::Other;
    const int stream = (id[0] - '0') * 10 + (id[1] - '0');
    if (stream == ix.video_stream && id[2] == 'd' && (id[3] == 'c' || id[3] == 'b')) return Chunk::Kind::Video;
    if (stream == ix.audio_stream && id[2] == 'w' && id[3] == 'b') return Chunk::Kind::Audio;
    return Chunk::Kind::Other;
}

struct Stream {
    bool video = false, audio = false;
    std::uint32_t scale = 0, rate = 0, length = 0;
};

// One 'strl': its 'strh' and 'strf'.
void stream_list(std::FILE* f, long pos, long end, int number, Index& out, Stream& vid)
{
    Stream st;
    std::array<std::uint8_t, 56> b{};
    while (pos + 8 <= end) {
        if (!read_at(f, pos, b.data(), 8)) return;
        const std::uint32_t size = le32(b.data() + 4);
        const long data = pos + 8;
        if (is(b.data(), "strh") && size >= 36 && read_at(f, data, b.data(), 36)) {
            st.video = is(b.data(), "vids");
            st.audio = is(b.data(), "auds");
            st.scale = le32(b.data() + 20);
            st.rate = le32(b.data() + 24);
            st.length = le32(b.data() + 32);
        } else if (is(b.data(), "strf")) {
            if (st.video && out.video_stream < 0 && size >= 20 && read_at(f, data, b.data(), 20)) {
                out.video_stream = number;
                out.mjpeg = is(b.data() + 16, "MJPG") || is(b.data() + 16, "mjpg");
                if (out.width == 0) out.width = static_cast<int>(le32(b.data() + 4));
                if (out.height == 0) out.height = static_cast<int>(le32(b.data() + 8));
                vid = st;
            } else if (st.audio && out.audio_stream < 0 && size >= 16 && read_at(f, data, b.data(), 16)) {
                out.audio_stream = number;
                out.format_tag = le16(b.data());
                out.channels = le16(b.data() + 2);
                out.rate = le32(b.data() + 4);
                out.block_align = le16(b.data() + 12);
                out.bits = le16(b.data() + 14);
            }
        }
        pos = data + static_cast<long>(size) + static_cast<long>(size & 1);
    }
}

void header_list(std::FILE* f, long pos, long end, Index& out)
{
    std::array<std::uint8_t, 40> b{};
    std::uint32_t avih_us = 0, avih_frames = 0;
    Stream vid;
    int number = 0;
    while (pos + 8 <= end) {
        if (!read_at(f, pos, b.data(), 12)) break;
        const std::uint32_t size = le32(b.data() + 4);
        const long data = pos + 8;
        if (is(b.data(), "avih") && size >= 40 && read_at(f, data, b.data(), 40)) {
            avih_us = le32(b.data());
            avih_frames = le32(b.data() + 16);
            out.width = static_cast<int>(le32(b.data() + 32));
            out.height = static_cast<int>(le32(b.data() + 36));
        } else if (is(b.data(), "LIST") && is(b.data() + 8, "strl")) {
            stream_list(f, data + 4, std::min(end, data + static_cast<long>(size)), number++, out, vid);
        }
        pos = data + static_cast<long>(size) + static_cast<long>(size & 1);
    }
    out.us_per_frame = vid.rate > 0 && vid.scale > 0
                           ? static_cast<std::uint32_t>(1000000ull * vid.scale / vid.rate)
                           : avih_us;
    out.frames = vid.length > 0 ? vid.length : avih_frames;
    out.duration_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(out.frames) * out.us_per_frame / 1000);
}

} // namespace

bool read_index(std::FILE* f, long file_size, Index& out)
{
    out = {};
    std::array<std::uint8_t, 12> b{};
    if (!read_at(f, 0, b.data(), 12) || !is(b.data(), "RIFF") || !is(b.data() + 8, "AVI ")) return false;
    long pos = 12;
    while (pos + 8 <= file_size) {
        if (!read_at(f, pos, b.data(), 8)) break;
        const std::uint32_t size = le32(b.data() + 4);
        const long data = pos + 8;
        const long end = std::min(file_size, data + static_cast<long>(size));
        if (is(b.data(), "LIST") && size >= 4 && read_at(f, data, b.data() + 8, 4)) {
            if (is(b.data() + 8, "hdrl")) {
                header_list(f, data + 4, end, out);
            } else if (is(b.data() + 8, "movi")) {
                out.movi_base = data;
                out.movi_off = data + 4;
                out.movi_end = end;
            }
        } else if (is(b.data(), "idx1")) {
            out.idx_off = data;
            out.idx_n = static_cast<std::uint32_t>((end - data) / 16);
            break; // nothing we need comes after it
        }
        pos = data + static_cast<long>(size) + static_cast<long>(size & 1);
    }
    return out.video_stream >= 0 && out.mjpeg && out.movi_off > 0 && out.us_per_frame > 0 && out.width > 0 &&
           out.height > 0;
}

bool seek_point(std::FILE* f, const Index& ix, std::uint32_t ms, SeekPoint& out)
{
    const auto target = static_cast<std::uint32_t>(static_cast<std::uint64_t>(ms) * 1000 / ix.us_per_frame);
    out = {ix.movi_off, 0, 0};
    if (target == 0) return true;
    if (ix.frames > 0 && target >= ix.frames) return false;

    if (ix.idx_n > 0) {
        // idx1, a window at a time: {id, flags, offset, size} per chunk, in file order.
        std::array<std::uint8_t, 16 * 256> win{};
        long base = -1;
        if (std::fseek(f, ix.idx_off, SEEK_SET) != 0) return false;
        for (std::uint32_t i = 0; i < ix.idx_n;) {
            const std::size_t want = std::min<std::size_t>(256, ix.idx_n - i);
            const std::size_t got = std::fread(win.data(), 16, want, f);
            if (got == 0) return false;
            for (std::size_t k = 0; k < got; ++k, ++i) {
                const std::uint8_t* e = win.data() + k * 16;
                const std::uint32_t off = le32(e + 8), size = le32(e + 12);
                // Offsets count from the 'movi' fourcc, or (some writers) from the file's start.
                if (base < 0) base = static_cast<long>(off) >= ix.movi_off ? 0 : ix.movi_base;
                switch (kind_of(e, ix)) {
                case Chunk::Kind::Video:
                    if (out.frame == target) {
                        out.off = base + static_cast<long>(off);
                        return true;
                    }
                    ++out.frame;
                    break;
                case Chunk::Kind::Audio: out.audio_bytes += size; break;
                case Chunk::Kind::Other: break;
                }
            }
        }
        return false;
    }

    // No index: hop from chunk header to chunk header.
    Reader rd{f, ix, ix.movi_off};
    Chunk c;
    while (rd.next(c)) {
        if (c.kind == Chunk::Kind::Video) {
            if (out.frame == target) {
                out.off = rd.chunk_off();
                return true;
            }
            ++out.frame;
        } else if (c.kind == Chunk::Kind::Audio) {
            out.audio_bytes += c.size;
        }
    }
    return false;
}

bool Reader::next(Chunk& out)
{
    std::array<std::uint8_t, 12> b{};
    for (;;) {
        if (next_ + 8 > ix_.movi_end) return false;
        if (at_ != next_) {
            // A short hop (the pad byte, a skipped frame's tail) is read over
            // when it's small: cheaper than a seek, which drops the buffer.
            const long gap = next_ - at_;
            if (at_ >= 0 && gap > 0 && gap <= 2) {
                if (std::fread(b.data(), 1, static_cast<std::size_t>(gap), f_) != static_cast<std::size_t>(gap)) {
                    return false;
                }
            } else if (std::fseek(f_, next_, SEEK_SET) != 0) {
                return false;
            }
            at_ = next_;
        }
        if (std::fread(b.data(), 1, 8, f_) != 8) return false;
        hdr_ = at_;
        at_ += 8;
        const std::uint32_t size = le32(b.data() + 4);
        if (is(b.data(), "LIST")) { // 'rec ' groups: their chunks follow the list's type
            if (std::fread(b.data() + 8, 1, 4, f_) != 4) return false;
            at_ += 4;
            next_ = at_;
            continue;
        }
        next_ = at_ + static_cast<long>(size) + static_cast<long>(size & 1);
        left_ = static_cast<long>(size);
        out.kind = kind_of(b.data(), ix_);
        out.size = size;
        if (at_ + left_ > ix_.movi_end) return false; // cut short
        return true;
    }
}

bool Reader::read(std::uint8_t* dst, std::size_t n)
{
    if (static_cast<long>(n) > left_) return false;
    const std::size_t got = std::fread(dst, 1, n, f_);
    at_ += static_cast<long>(got);
    left_ -= static_cast<long>(got);
    return got == n;
}

} // namespace stackchan::app::sd_music::avi
