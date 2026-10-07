// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "sd_m4a.hpp"

#include <algorithm>
#include <cstring>

namespace stackchan::app::sd_music::m4a {

namespace {

constexpr std::uint32_t kWindow = 2048; // stsz entries read at a time (8 KB)

std::uint32_t be16(const std::uint8_t* p) { return (p[0] << 8) | p[1]; }
std::uint32_t be32(const std::uint8_t* p)
{
    return (static_cast<std::uint32_t>(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}
std::uint64_t be64(const std::uint8_t* p) { return (static_cast<std::uint64_t>(be32(p)) << 32) | be32(p + 4); }

bool read_at(std::FILE* f, long off, std::uint8_t* dst, std::size_t n)
{
    return off >= 0 && std::fseek(f, off, SEEK_SET) == 0 && std::fread(dst, 1, n, f) == n;
}

// An MPEG-4 descriptor's length (1-4 bytes, 7 bits each).
std::uint32_t desc_len(const std::uint8_t*& p, const std::uint8_t* end)
{
    std::uint32_t n = 0;
    for (int i = 0; i < 4 && p < end; ++i) {
        const std::uint8_t b = *p++;
        n = (n << 7) | (b & 0x7F);
        if (!(b & 0x80)) break;
    }
    return n;
}

// esds: ES_Descriptor (3) > DecoderConfigDescriptor (4) > DecoderSpecificInfo (5) = AudioSpecificConfig.
void parse_esds(const std::uint8_t* p, const std::uint8_t* end, Index& ix)
{
    p += 4; // version / flags
    while (p + 2 <= end) {
        const std::uint8_t tag = *p++;
        const std::uint32_t len = desc_len(p, end);
        if (tag == 0x03) {
            if (p + 3 > end) return;
            const std::uint8_t flags = p[2];
            p += 3;
            if (flags & 0x80) p += 2;               // depends on ES_ID
            if (flags & 0x40) p += 1 + (p < end ? *p : 0); // URL
            if (flags & 0x20) p += 2;               // OCR ES_ID
            continue;                               // its children follow
        }
        if (tag == 0x04) {
            p += 13; // object type, stream type, buffer, bitrates
            continue;
        }
        if (tag == 0x05 && len >= 2 && p + 2 <= end) {
            const std::uint32_t bits = be16(p);
            std::uint8_t ot = static_cast<std::uint8_t>(bits >> 11);
            const std::uint8_t sr = static_cast<std::uint8_t>((bits >> 7) & 0x0F);
            const std::uint8_t ch = static_cast<std::uint8_t>((bits >> 3) & 0x0F);
            if (ot == 5 || ot == 29) ot = 2; // HE-AAC: the core is LC; the decoder finds the SBR
            if (ot >= 1 && ot <= 4) ix.object_type = ot;
            if (sr < 13) ix.sr_index = sr;
            if (ch >= 1 && ch <= 7) ix.ch_config = ch;
            return;
        }
        p += len;
    }
}

std::uint8_t sr_index_for(std::uint32_t rate)
{
    static constexpr std::uint32_t kRates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                               22050, 16000, 12000, 11025, 8000,  7350};
    for (std::uint8_t i = 0; i < 13; ++i) {
        if (kRates[i] == rate) return i;
    }
    return 4;
}

struct Walk {
    Index& ix;
    bool in_audio = false; // inside a trak whose handler is 'soun'
    bool done = false;     // took the first audio track's tables
    Index trak{};          // the trak being read
};

void walk(std::FILE* f, Walk& w, long pos, long end, int depth)
{
    std::uint8_t h[16];
    while (!w.done && pos + 8 <= end && depth < 10) {
        if (!read_at(f, pos, h, 8)) return;
        std::uint64_t size = be32(h);
        long hdr = 8;
        if (size == 1) {
            if (!read_at(f, pos + 8, h + 8, 8)) return;
            size = be64(h + 8);
            hdr = 16;
        } else if (size == 0) {
            size = static_cast<std::uint64_t>(end - pos);
        }
        if (size < static_cast<std::uint64_t>(hdr) || pos + static_cast<long>(size) > end) return;
        const char* type = reinterpret_cast<const char*>(h + 4);
        const long body = pos + hdr, stop = pos + static_cast<long>(size);
        auto is = [&](const char* t) { return std::memcmp(type, t, 4) == 0; };
        std::uint8_t b[64];
        if (is("trak")) {
            w.trak = Index{};
            w.in_audio = false;
            walk(f, w, body, stop, depth + 1);
            if (w.in_audio && w.trak.stsz_n > 0 && w.trak.stco_n > 0 && w.trak.timescale > 0) {
                w.ix = w.trak;
                w.done = true;
            }
        } else if (is("moov") || is("mdia") || is("minf") || is("stbl")) {
            walk(f, w, body, stop, depth + 1);
        } else if (is("hdlr")) {
            if (read_at(f, body, b, 12)) w.in_audio = std::memcmp(b + 8, "soun", 4) == 0;
        } else if (is("mdhd")) {
            if (read_at(f, body, b, 32)) {
                const bool v1 = b[0] == 1;
                w.trak.timescale = v1 ? be32(b + 20) : be32(b + 12);
                w.trak.duration = v1 ? be64(b + 24) : be32(b + 16);
            }
        } else if (is("stsd")) {
            // version/flags, count, entry: size, format, 6 reserved, ref,
            // version, revision, vendor, channels, size, comp, packet, rate.
            if (read_at(f, body, b, 44)) {
                w.trak.aac = std::memcmp(b + 12, "mp4a", 4) == 0;
                w.trak.channels = be16(b + 32);
                w.trak.rate = be16(b + 40);
                w.trak.sr_index = sr_index_for(w.trak.rate);
                w.trak.ch_config = static_cast<std::uint8_t>(std::clamp<std::uint32_t>(w.trak.channels, 1, 7));
                // The entry's children (esds) follow its 36-byte header.
                const long entry = body + 8, entry_end = entry + static_cast<long>(be32(b + 8));
                long cp = entry + 36;
                while (w.trak.aac && cp + 8 <= std::min(entry_end, stop)) {
                    std::uint8_t ch[8];
                    if (!read_at(f, cp, ch, 8)) break;
                    const std::uint32_t cs = be32(ch);
                    if (cs < 8) break;
                    if (std::memcmp(ch + 4, "esds", 4) == 0 && cs <= 256) {
                        std::uint8_t e[256];
                        if (read_at(f, cp + 8, e, cs - 8)) parse_esds(e, e + (cs - 8), w.trak);
                        break;
                    }
                    cp += cs;
                }
            }
        } else if (is("stts") || is("stsc") || is("stco") || is("co64")) {
            if (read_at(f, body, b, 8)) {
                const std::uint32_t n = be32(b + 4);
                if (is("stts")) w.trak.stts_off = body + 8, w.trak.stts_n = n;
                else if (is("stsc")) w.trak.stsc_off = body + 8, w.trak.stsc_n = n;
                else w.trak.stco_off = body + 8, w.trak.stco_n = n, w.trak.co64 = is("co64");
            }
        } else if (is("stsz")) {
            if (read_at(f, body, b, 12)) {
                w.trak.stsz_const = be32(b + 4);
                w.trak.stsz_n = be32(b + 8);
                w.trak.stsz_off = body + 12;
            }
        }
        pos = stop;
    }
}

} // namespace

bool read_index(std::FILE* f, long file_size, Index& out)
{
    out = Index{};
    Walk w{out};
    walk(f, w, 0, file_size, 0);
    return w.done && out.stsc_n > 0 && out.stts_n > 0;
}

std::uint32_t Reader::u32_at(long off)
{
    std::uint8_t b[4];
    return read_at(f_, off, b, 4) ? be32(b) : 0;
}

void Reader::stsc_entry(std::uint32_t i, std::uint32_t& first_chunk, std::uint32_t& per_chunk)
{
    std::uint8_t b[12];
    if (i < ix_.stsc_n && read_at(f_, ix_.stsc_off + static_cast<long>(i) * 12, b, 12)) {
        first_chunk = be32(b);
        per_chunk = be32(b + 4);
    } else {
        first_chunk = 0;
        per_chunk = 0;
    }
}

long Reader::chunk_offset(std::uint32_t chunk)
{
    if (chunk == 0 || chunk > ix_.stco_n) return -1;
    if (!ix_.co64) return static_cast<long>(u32_at(ix_.stco_off + static_cast<long>(chunk - 1) * 4));
    std::uint8_t b[8];
    return read_at(f_, ix_.stco_off + static_cast<long>(chunk - 1) * 8, b, 8) ? static_cast<long>(be64(b)) : -1;
}

std::uint32_t Reader::sample_size(std::uint32_t sample)
{
    if (ix_.stsz_const != 0) return ix_.stsz_const;
    if (sample < win_first_ || sample >= win_first_ + win_.size()) {
        win_first_ = sample;
        const std::uint32_t n = std::min(kWindow, ix_.stsz_n - sample);
        std::vector<std::uint8_t> raw(static_cast<std::size_t>(n) * 4);
        win_.clear();
        if (!read_at(f_, ix_.stsz_off + static_cast<long>(sample) * 4, raw.data(), raw.size())) return 0;
        win_.resize(n);
        for (std::uint32_t i = 0; i < n; ++i) win_[i] = be32(&raw[i * 4]);
    }
    return win_[sample - win_first_];
}

bool Reader::seek(std::uint32_t sample)
{
    if (sample >= ix_.stsz_n) return false;
    // Which chunk holds it: runs of chunks with the same frames per chunk.
    std::uint32_t before = 0; // frames in the runs passed
    for (std::uint32_t i = 0; i < ix_.stsc_n; ++i) {
        std::uint32_t first = 0, per = 0, next_first = 0, ignore = 0;
        stsc_entry(i, first, per);
        if (i + 1 < ix_.stsc_n) stsc_entry(i + 1, next_first, ignore);
        const std::uint32_t chunks = (next_first != 0 ? next_first : ix_.stco_n + 1) - first;
        if (per == 0 || first == 0) return false;
        const std::uint64_t run = static_cast<std::uint64_t>(chunks) * per;
        if (sample < before + run) {
            const std::uint32_t k = sample - before;
            chunk_ = first + k / per;
            in_chunk_ = k % per;
            per_chunk_ = per;
            stsc_i_ = i;
            next_first_ = next_first;
            long off = chunk_offset(chunk_);
            if (off < 0) return false;
            for (std::uint32_t s = sample - in_chunk_; s < sample; ++s) off += sample_size(s);
            offset_ = off;
            sample_ = sample;
            return true;
        }
        before += static_cast<std::uint32_t>(run);
    }
    return false;
}

bool Reader::next(long& offset, std::uint32_t& size)
{
    if (sample_ >= ix_.stsz_n) return false;
    if (in_chunk_ >= per_chunk_) { // into the next chunk
        ++chunk_;
        in_chunk_ = 0;
        if (next_first_ != 0 && chunk_ >= next_first_) {
            ++stsc_i_;
            std::uint32_t first = 0, ignore = 0;
            stsc_entry(stsc_i_, first, per_chunk_);
            next_first_ = 0;
            if (stsc_i_ + 1 < ix_.stsc_n) stsc_entry(stsc_i_ + 1, next_first_, ignore);
            if (per_chunk_ == 0) return false;
        }
        offset_ = chunk_offset(chunk_);
        if (offset_ < 0) return false;
    }
    size = sample_size(sample_);
    offset = offset_;
    offset_ += size;
    ++in_chunk_;
    ++sample_;
    return size > 0;
}

std::uint32_t Reader::sample_at(std::uint64_t t)
{
    std::uint64_t time = 0;
    std::uint32_t sample = 0;
    std::uint8_t b[8];
    for (std::uint32_t i = 0; i < ix_.stts_n; ++i) {
        if (!read_at(f_, ix_.stts_off + static_cast<long>(i) * 8, b, 8)) break;
        const std::uint32_t count = be32(b), delta = be32(b + 4);
        const std::uint64_t span = static_cast<std::uint64_t>(count) * delta;
        if (delta > 0 && t < time + span) return sample + static_cast<std::uint32_t>((t - time) / delta);
        time += span;
        sample += count;
    }
    return sample;
}

std::uint64_t Reader::time_of(std::uint32_t target)
{
    std::uint64_t time = 0;
    std::uint32_t sample = 0;
    std::uint8_t b[8];
    for (std::uint32_t i = 0; i < ix_.stts_n; ++i) {
        if (!read_at(f_, ix_.stts_off + static_cast<long>(i) * 8, b, 8)) break;
        const std::uint32_t count = be32(b), delta = be32(b + 4);
        if (target < sample + count) return time + static_cast<std::uint64_t>(target - sample) * delta;
        time += static_cast<std::uint64_t>(count) * delta;
        sample += count;
    }
    return time;
}

void adts_header(const Index& ix, std::uint32_t size, std::uint8_t out[7])
{
    const std::uint32_t len = size + 7;
    const std::uint8_t profile = static_cast<std::uint8_t>(ix.object_type - 1);
    out[0] = 0xFF;
    out[1] = 0xF1; // MPEG-4, layer 0, no CRC
    out[2] = static_cast<std::uint8_t>(((profile & 3) << 6) | ((ix.sr_index & 0x0F) << 2) | ((ix.ch_config >> 2) & 1));
    out[3] = static_cast<std::uint8_t>(((ix.ch_config & 3) << 6) | ((len >> 11) & 3));
    out[4] = static_cast<std::uint8_t>((len >> 3) & 0xFF);
    out[5] = static_cast<std::uint8_t>(((len & 7) << 5) | 0x1F);
    out[6] = 0xFC;
}

} // namespace stackchan::app::sd_music::m4a
