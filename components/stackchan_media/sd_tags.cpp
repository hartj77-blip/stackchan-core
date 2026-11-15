// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "sd_tags.hpp"
#include "sd_avi.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <strings.h>

namespace stackchan::app::sd_music::tags {

namespace {

using Bytes = std::vector<std::uint8_t>;

// ---- file and byte helpers ------------------------------------------------------

Bytes read_at(std::FILE* f, long off, std::size_t n)
{
    Bytes b;
    if (off < 0 || std::fseek(f, off, SEEK_SET) != 0) return b;
    b.resize(n);
    b.resize(std::fread(b.data(), 1, n, f));
    return b;
}

std::uint32_t be16(const std::uint8_t* p) { return (p[0] << 8) | p[1]; }
std::uint32_t be24(const std::uint8_t* p) { return (p[0] << 16) | (p[1] << 8) | p[2]; }
std::uint32_t be32(const std::uint8_t* p)
{
    return (static_cast<std::uint32_t>(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}
std::uint64_t be64(const std::uint8_t* p) { return (static_cast<std::uint64_t>(be32(p)) << 32) | be32(p + 4); }
std::uint32_t le16(const std::uint8_t* p) { return p[0] | (p[1] << 8); }
std::uint32_t le32(const std::uint8_t* p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
std::uint64_t le64(const std::uint8_t* p) { return le32(p) | (static_cast<std::uint64_t>(le32(p + 4)) << 32); }
std::uint32_t syncsafe(const std::uint8_t* p)
{
    return ((p[0] & 0x7F) << 21) | ((p[1] & 0x7F) << 14) | ((p[2] & 0x7F) << 7) | (p[3] & 0x7F);
}

void put_utf8(std::string& s, std::uint32_t c)
{
    if (c < 0x80) {
        s.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        s.push_back(static_cast<char>(0xC0 | (c >> 6)));
        s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        s.push_back(static_cast<char>(0xE0 | (c >> 12)));
        s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        s.push_back(static_cast<char>(0xF0 | (c >> 18)));
        s.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

std::string trim(std::string s)
{
    while (!s.empty() && (s.back() == ' ' || s.back() == '\0' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && s[i] == ' ') ++i;
    return s.substr(i);
}

// ID3 text: encoding byte, then the first string (Latin-1, UTF-16 with BOM,
// UTF-16BE or UTF-8), as UTF-8.
std::string id3_text(const std::uint8_t* p, std::size_t n)
{
    if (n == 0) return {};
    const std::uint8_t enc = p[0];
    ++p;
    --n;
    std::string s;
    if (enc == 0 || enc == 3) {
        for (std::size_t i = 0; i < n && p[i] != 0; ++i) {
            if (enc == 3) s.push_back(static_cast<char>(p[i]));
            else put_utf8(s, p[i]);
        }
        return trim(s);
    }
    bool big = enc == 2;
    std::size_t i = 0;
    if (enc == 1 && n >= 2) {
        if (p[0] == 0xFE && p[1] == 0xFF) big = true;
        i = 2;
    }
    for (; i + 1 < n; i += 2) {
        std::uint32_t c = big ? be16(p + i) : le16(p + i);
        if (c == 0) break;
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
            const std::uint32_t lo = big ? be16(p + i + 2) : le16(p + i + 2);
            c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
            i += 2;
        }
        put_utf8(s, c);
    }
    return trim(s);
}

// Length of a NUL-terminated string in an ID3 encoding (incl. the terminator).
std::size_t id3_strlen(const std::uint8_t* p, std::size_t n, std::uint8_t enc)
{
    if (enc == 1 || enc == 2) {
        for (std::size_t i = 0; i + 1 < n; i += 2) {
            if (p[i] == 0 && p[i + 1] == 0) return i + 2;
        }
        return n;
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (p[i] == 0) return i + 1;
    }
    return n;
}

int leading_int(const std::string& s)
{
    return std::atoi(s.c_str());
}

// "KEY=value" (Vorbis comments, FLAC and Ogg).
void vorbis_field(Probe& out, const std::string& kv)
{
    const std::size_t eq = kv.find('=');
    if (eq == std::string::npos) return;
    const std::string k = kv.substr(0, eq), v = trim(kv.substr(eq + 1));
    if (v.empty()) return;
    if (strcasecmp(k.c_str(), "TITLE") == 0) out.title = v;
    else if (strcasecmp(k.c_str(), "ARTIST") == 0 && out.artist.empty()) out.artist = v;
    else if (strcasecmp(k.c_str(), "ALBUM") == 0) out.album = v;
    else if (strcasecmp(k.c_str(), "ALBUMARTIST") == 0) out.album_artist = v;
    else if (strcasecmp(k.c_str(), "GENRE") == 0) out.genre = v;
    else if (strcasecmp(k.c_str(), "DATE") == 0 || strcasecmp(k.c_str(), "YEAR") == 0) out.year = leading_int(v);
    else if (strcasecmp(k.c_str(), "TRACKNUMBER") == 0) out.track = leading_int(v);
    else if (strcasecmp(k.c_str(), "DISCNUMBER") == 0) out.disc = leading_int(v);
}

// A Vorbis comment block (little-endian lengths), bounds-checked: a block cut
// off by an Ogg page boundary just stops early.
void vorbis_comments(Probe& out, const std::uint8_t* p, std::size_t n)
{
    if (n < 8) return;
    std::size_t i = 4 + le32(p);
    if (i + 4 > n) return;
    const std::uint32_t count = le32(p + i);
    i += 4;
    for (std::uint32_t c = 0; c < count && i + 4 <= n; ++c) {
        const std::uint32_t len = le32(p + i);
        i += 4;
        if (len > n - i) break;
        vorbis_field(out, std::string(reinterpret_cast<const char*>(p + i), len));
        i += len;
    }
}

// ---- MP3 -------------------------------------------------------------------------------

void id3v2(std::FILE* f, Probe& out)
{
    const Bytes h = read_at(f, 0, 10);
    if (h.size() < 10 || std::memcmp(h.data(), "ID3", 3) != 0) return;
    const int ver = h[3];
    const std::uint32_t size = syncsafe(&h[6]);
    const long end = 10 + static_cast<long>(size) + ((h[5] & 0x10) ? 10 : 0);
    out.audio_start = end;
    long pos = 10;
    if (h[5] & 0x40) { // extended header
        const Bytes e = read_at(f, 10, 4);
        if (e.size() == 4) pos += ver >= 4 ? syncsafe(e.data()) : be32(e.data()) + 4;
    }
    const int hdr = ver == 2 ? 6 : 10;
    while (pos + hdr < end) {
        const Bytes fh = read_at(f, pos, hdr);
        if (static_cast<int>(fh.size()) < hdr || fh[0] == 0) break; // padding
        std::string id(reinterpret_cast<const char*>(fh.data()), ver == 2 ? 3 : 4);
        const std::uint32_t len = ver == 2 ? be24(&fh[3]) : ver >= 4 ? syncsafe(&fh[4]) : be32(&fh[4]);
        const long body = pos + hdr;
        if (len == 0 || body + static_cast<long>(len) > end) break;
        if (ver == 2) { // v2.2's three-letter ids
            static const char* const kMap[][2] = {{"TT2", "TIT2"}, {"TP1", "TPE1"}, {"TP2", "TPE2"}, {"TAL", "TALB"},
                                                  {"TRK", "TRCK"}, {"TPA", "TPOS"}, {"TYE", "TYER"}, {"TCO", "TCON"},
                                                  {"PIC", "APIC"}};
            for (const auto& m : kMap) {
                if (id == m[0]) id = m[1];
            }
        }
        if (id[0] == 'T' && len < 1024) {
            const Bytes b = read_at(f, body, len);
            const std::string v = id3_text(b.data(), b.size());
            if (id == "TIT2") out.title = v;
            else if (id == "TPE1") out.artist = v;
            else if (id == "TPE2") out.album_artist = v;
            else if (id == "TALB") out.album = v;
            else if (id == "TCON") out.genre = v[0] == '(' ? std::string{} : v;
            else if (id == "TRCK") out.track = leading_int(v);
            else if (id == "TPOS") out.disc = leading_int(v);
            else if (id == "TYER" || id == "TDRC") out.year = leading_int(v);
        } else if (id == "APIC" && out.cover_len == 0) {
            // enc, mime\0 (v2.2: 3-char format), type, description\0, data.
            const Bytes b = read_at(f, body, std::min<std::uint32_t>(len, 300));
            if (b.size() < 4) break;
            const std::uint8_t enc = b[0];
            std::size_t i = 1;
            if (ver == 2) {
                i += 3;
            } else {
                while (i < b.size() && b[i] != 0) ++i;
                ++i;
            }
            ++i; // picture type
            if (i < b.size()) i += id3_strlen(&b[i], b.size() - i, enc);
            if (i < len) {
                out.cover_offset = body + static_cast<long>(i);
                out.cover_len = len - static_cast<std::uint32_t>(i);
            }
        }
        pos = body + static_cast<long>(len);
    }
}

void id3v1(std::FILE* f, Probe& out)
{
    if (out.file_size < 128) return;
    const Bytes t = read_at(f, out.file_size - 128, 128);
    if (t.size() < 128 || std::memcmp(t.data(), "TAG", 3) != 0) return;
    out.audio_end = out.file_size - 128;
    auto field = [&](std::size_t off, std::size_t n) {
        std::string s;
        for (std::size_t i = 0; i < n && t[off + i] != 0; ++i) put_utf8(s, t[off + i]);
        return trim(s);
    };
    if (out.title.empty()) out.title = field(3, 30);
    if (out.artist.empty()) out.artist = field(33, 30);
    if (out.album.empty()) out.album = field(63, 30);
    if (out.year == 0) out.year = leading_int(field(93, 4));
    if (out.track == 0 && t[125] == 0 && t[126] != 0) out.track = t[126];
}

bool mp3_frame(std::FILE* f, Probe& out)
{
    static constexpr int kRate1[] = {44100, 48000, 32000}, kRate2[] = {22050, 24000, 16000}, kRate25[] = {11025, 12000, 8000};
    static constexpr int kBr1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static constexpr int kBr2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    const Bytes b = read_at(f, out.audio_start, 64 * 1024);
    for (std::size_t i = 0; i + 4 <= b.size(); ++i) {
        if (b[i] != 0xFF || (b[i + 1] & 0xE0) != 0xE0) continue;
        const int ver = (b[i + 1] >> 3) & 3, layer = (b[i + 1] >> 1) & 3;
        const int bri = b[i + 2] >> 4, sri = (b[i + 2] >> 2) & 3;
        if (ver == 1 || layer != 1 || bri == 0 || bri == 15 || sri == 3) continue; // Layer III only
        const bool v1 = ver == 3;
        const int rate = v1 ? kRate1[sri] : ver == 2 ? kRate2[sri] : kRate25[sri];
        const int kbps = v1 ? kBr1[bri] : kBr2[bri];
        const bool mono = (b[i + 3] >> 6) == 3;
        out.audio_start += static_cast<long>(i);
        out.rate = static_cast<std::uint32_t>(rate);
        out.channels = mono ? 1 : 2;
        out.kbps = static_cast<std::uint32_t>(kbps);
        const std::uint32_t spf = v1 ? 1152 : 576;
        const long audio_bytes = std::max(1L, out.audio_end - out.audio_start);

        // A VBR header in the first frame: Xing / Info after the side info, or VBRI at +36.
        const std::size_t side = v1 ? (mono ? 17 : 32) : (mono ? 9 : 17);
        const std::size_t x = i + 4 + side;
        std::uint32_t frames = 0;
        if (x + 8 <= b.size() && (std::memcmp(&b[x], "Xing", 4) == 0 || std::memcmp(&b[x], "Info", 4) == 0)) {
            const std::uint32_t flags = be32(&b[x + 4]);
            std::size_t k = x + 8;
            if ((flags & 1) && k + 4 <= b.size()) {
                frames = be32(&b[k]);
                k += 4;
            }
            if (flags & 2) k += 4;
            if ((flags & 4) && k + 100 <= b.size()) {
                std::memcpy(out.toc.data(), &b[k], 100);
                out.has_toc = true;
            }
        } else if (i + 36 + 18 <= b.size() && std::memcmp(&b[i + 36], "VBRI", 4) == 0) {
            frames = be32(&b[i + 36 + 14]);
        }
        if (frames > 0) {
            out.duration_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(frames) * spf * 1000 / rate);
            if (out.duration_ms > 0) {
                out.kbps = static_cast<std::uint32_t>(static_cast<std::uint64_t>(audio_bytes) * 8 / out.duration_ms);
            }
        } else {
            out.duration_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(audio_bytes) * 8 / kbps);
        }
        return true;
    }
    return false;
}

// ---- FLAC --------------------------------------------------------------------------------

bool flac(std::FILE* f, Probe& out)
{
    long pos = out.audio_start; // after an ID3v2 tag, if any
    Bytes m = read_at(f, pos, 4);
    if (m.size() < 4 || std::memcmp(m.data(), "fLaC", 4) != 0) return false;
    pos += 4;
    for (int guard = 0; guard < 64; ++guard) {
        const Bytes h = read_at(f, pos, 4);
        if (h.size() < 4) return false;
        const bool last = h[0] & 0x80;
        const int type = h[0] & 0x7F;
        const std::uint32_t len = be24(&h[1]);
        const long body = pos + 4;
        if (type == 0 && len >= 18) { // STREAMINFO
            const Bytes s = read_at(f, body, 18);
            if (s.size() < 18) return false;
            out.rate = (s[10] << 12) | (s[11] << 4) | (s[12] >> 4);
            out.channels = ((s[12] >> 1) & 7) + 1;
            out.bits = (((s[12] & 1) << 4) | (s[13] >> 4)) + 1;
            const std::uint64_t total = (static_cast<std::uint64_t>(s[13] & 0x0F) << 32) | be32(&s[14]);
            if (out.rate > 0) out.duration_ms = static_cast<std::uint32_t>(total * 1000 / out.rate);
        } else if (type == 4 && len < 64 * 1024) { // VORBIS_COMMENT
            const Bytes c = read_at(f, body, len);
            vorbis_comments(out, c.data(), c.size());
        } else if (type == 6 && out.cover_len == 0) { // PICTURE
            const Bytes p = read_at(f, body, std::min<std::uint32_t>(len, 1024));
            std::size_t i = 4;
            if (i + 4 <= p.size()) i += 4 + be32(&p[i]); // mime
            if (i + 4 <= p.size()) i += 4 + be32(&p[i]); // description
            i += 16;                                     // w, h, depth, colours
            if (i + 4 <= p.size()) {
                out.cover_len = be32(&p[i]);
                out.cover_offset = body + static_cast<long>(i) + 4;
            }
        }
        pos = body + static_cast<long>(len);
        if (last) break;
    }
    out.audio_start = pos;
    if (out.duration_ms > 0) {
        out.kbps = static_cast<std::uint32_t>(static_cast<std::uint64_t>(out.audio_end - out.audio_start) * 8 /
                                              out.duration_ms);
    }
    return out.rate > 0;
}

// ---- WAV ---------------------------------------------------------------------------------

bool wav(std::FILE* f, Probe& out)
{
    const Bytes h = read_at(f, 0, 12);
    if (h.size() < 12 || std::memcmp(h.data(), "RIFF", 4) != 0 || std::memcmp(&h[8], "WAVE", 4) != 0) return false;
    long pos = 12;
    bool fmt = false;
    while (pos + 8 <= out.file_size) {
        const Bytes c = read_at(f, pos, 8);
        if (c.size() < 8) break;
        const std::uint32_t len = le32(&c[4]);
        const long body = pos + 8;
        if (std::memcmp(c.data(), "fmt ", 4) == 0 && len >= 16) {
            const Bytes b = read_at(f, body, 16);
            if (b.size() < 16) return false;
            const std::uint32_t tag = le16(&b[0]);
            if (tag != 1 && tag != 0xFFFE) return false; // PCM only
            out.channels = le16(&b[2]);
            out.rate = le32(&b[4]);
            out.block_align = le16(&b[12]);
            out.bits = le16(&b[14]);
            fmt = true;
        } else if (std::memcmp(c.data(), "data", 4) == 0) {
            out.audio_start = body;
            out.audio_end = std::min(out.file_size, body + static_cast<long>(len));
            break;
        } else if (std::memcmp(c.data(), "LIST", 4) == 0 && len > 4 && len < 16 * 1024) {
            const Bytes l = read_at(f, body, len);
            if (l.size() >= 4 && std::memcmp(l.data(), "INFO", 4) == 0) {
                for (std::size_t i = 4; i + 8 <= l.size();) {
                    const std::uint32_t n = le32(&l[i + 4]);
                    if (i + 8 + n > l.size()) break;
                    const std::string v = trim(std::string(reinterpret_cast<const char*>(&l[i + 8]), n));
                    if (std::memcmp(&l[i], "INAM", 4) == 0) out.title = v;
                    else if (std::memcmp(&l[i], "IART", 4) == 0) out.artist = v;
                    else if (std::memcmp(&l[i], "IPRD", 4) == 0) out.album = v;
                    else if (std::memcmp(&l[i], "IGNR", 4) == 0) out.genre = v;
                    else if (std::memcmp(&l[i], "ICRD", 4) == 0) out.year = leading_int(v);
                    else if (std::memcmp(&l[i], "ITRK", 4) == 0) out.track = leading_int(v);
                    i += 8 + n + (n & 1);
                }
            }
        }
        pos = body + static_cast<long>(len) + (len & 1);
    }
    if (!fmt || out.audio_start == 0 || out.rate == 0 || out.block_align == 0) return false;
    if (out.bits != 8 && out.bits != 16 && out.bits != 24 && out.bits != 32) return false;
    const std::uint64_t frames = static_cast<std::uint64_t>(out.audio_end - out.audio_start) / out.block_align;
    out.duration_ms = static_cast<std::uint32_t>(frames * 1000 / out.rate);
    out.kbps = out.rate * out.block_align * 8 / 1000;
    return true;
}

// ---- MP4 / M4A ---------------------------------------------------------------------------

struct Mp4 {
    std::uint32_t timescale = 0;
    std::uint64_t duration = 0;
    bool audio_mdhd = false;
};

void mp4_ilst_item(std::FILE* f, Probe& out, const std::uint8_t* type, long body, long end)
{
    // The item holds a 'data' atom: size, "data", type(4), locale(4), payload.
    const Bytes d = read_at(f, body, 16);
    if (d.size() < 16 || std::memcmp(&d[4], "data", 4) != 0) return;
    const std::uint32_t dsize = be32(d.data());
    const long payload = body + 16;
    const long plen = std::min<long>(static_cast<long>(dsize) - 16, end - payload);
    if (plen <= 0) return;
    if (std::memcmp(type, "covr", 4) == 0) {
        if (out.cover_len == 0) {
            out.cover_offset = payload;
            out.cover_len = static_cast<std::uint32_t>(plen);
        }
        return;
    }
    if (std::memcmp(type, "trkn", 4) == 0 || std::memcmp(type, "disk", 4) == 0) {
        const Bytes v = read_at(f, payload, 4);
        if (v.size() == 4) (type[0] == 't' ? out.track : out.disc) = static_cast<int>(be16(&v[2]));
        return;
    }
    if (plen > 1024) return;
    const Bytes v = read_at(f, payload, static_cast<std::size_t>(plen));
    const std::string s = trim(std::string(reinterpret_cast<const char*>(v.data()), v.size()));
    if (std::memcmp(type, "\xA9nam", 4) == 0) out.title = s;
    else if (std::memcmp(type, "\xA9" "ART", 4) == 0) out.artist = s;
    else if (std::memcmp(type, "aART", 4) == 0) out.album_artist = s;
    else if (std::memcmp(type, "\xA9" "alb", 4) == 0) out.album = s;
    else if (std::memcmp(type, "\xA9" "gen", 4) == 0) out.genre = s;
    else if (std::memcmp(type, "\xA9" "day", 4) == 0) out.year = leading_int(s);
}

void mp4_walk(std::FILE* f, Probe& out, Mp4& m, long pos, long end, int depth, bool in_ilst)
{
    while (pos + 8 <= end && depth < 10) {
        const Bytes h = read_at(f, pos, 16);
        if (h.size() < 8) return;
        std::uint64_t size = be32(h.data());
        long hdr = 8;
        if (size == 1 && h.size() >= 16) {
            size = be64(&h[8]);
            hdr = 16;
        } else if (size == 0) {
            size = static_cast<std::uint64_t>(end - pos);
        }
        if (size < static_cast<std::uint64_t>(hdr) || pos + static_cast<long>(size) > end) return;
        const std::uint8_t* type = &h[4];
        const long body = pos + hdr, stop = pos + static_cast<long>(size);
        if (in_ilst) {
            mp4_ilst_item(f, out, type, body, stop);
        } else if (std::memcmp(type, "moov", 4) == 0 || std::memcmp(type, "trak", 4) == 0 ||
                   std::memcmp(type, "mdia", 4) == 0 || std::memcmp(type, "minf", 4) == 0 ||
                   std::memcmp(type, "stbl", 4) == 0 || std::memcmp(type, "udta", 4) == 0) {
            mp4_walk(f, out, m, body, stop, depth + 1, false);
        } else if (std::memcmp(type, "meta", 4) == 0) {
            mp4_walk(f, out, m, body + 4, stop, depth + 1, false); // version + flags first
        } else if (std::memcmp(type, "ilst", 4) == 0) {
            mp4_walk(f, out, m, body, stop, depth + 1, true);
        } else if (std::memcmp(type, "mvhd", 4) == 0 || std::memcmp(type, "mdhd", 4) == 0) {
            const Bytes b = read_at(f, body, 32);
            if (b.size() < 24) return;
            const bool v1 = b[0] == 1;
            const std::uint32_t ts = v1 ? be32(&b[20]) : be32(&b[12]);
            const std::uint64_t dur = v1 && b.size() >= 32 ? be64(&b[24]) : be32(&b[16]);
            const bool mdhd = type[1] == 'd';
            if (ts > 0 && (mdhd || !m.audio_mdhd)) {
                m.timescale = ts;
                m.duration = dur;
                m.audio_mdhd = m.audio_mdhd || mdhd;
            }
        } else if (std::memcmp(type, "stsd", 4) == 0) {
            // version/flags, count, then the first entry: size, format,
            // 6 reserved, data ref, version, revision, vendor, channels,
            // sample size, compression id, packet size, rate (16.16).
            const Bytes b = read_at(f, body, 8 + 36);
            if (b.size() >= 44 && (std::memcmp(&b[12], "mp4a", 4) == 0 || std::memcmp(&b[12], "alac", 4) == 0)) {
                out.channels = be16(&b[8 + 24]);
                out.rate = be16(&b[8 + 32]);
            }
        }
        pos = stop;
    }
}

bool m4a(std::FILE* f, Probe& out)
{
    const Bytes h = read_at(f, 4, 4);
    if (h.size() < 4 || std::memcmp(h.data(), "ftyp", 4) != 0) return false;
    // Top level: where are the index and the audio?
    long pos = 0, moov = -1, mdat = -1;
    while (pos + 8 <= out.file_size) {
        const Bytes a = read_at(f, pos, 16);
        if (a.size() < 8) break;
        std::uint64_t size = be32(a.data());
        if (size == 1 && a.size() >= 16) size = be64(&a[8]);
        else if (size == 0) size = static_cast<std::uint64_t>(out.file_size - pos);
        if (size < 8) break;
        if (std::memcmp(&a[4], "moov", 4) == 0) moov = pos;
        if (std::memcmp(&a[4], "mdat", 4) == 0) mdat = pos;
        pos += static_cast<long>(size);
    }
    if (moov < 0) return false;
    out.moov_after_mdat = mdat >= 0 && mdat < moov;
    Mp4 m;
    mp4_walk(f, out, m, 0, out.file_size, 0, false);
    if (m.timescale > 0) out.duration_ms = static_cast<std::uint32_t>(m.duration * 1000 / m.timescale);
    if (out.duration_ms > 0) {
        out.kbps = static_cast<std::uint32_t>(static_cast<std::uint64_t>(out.file_size) * 8 / out.duration_ms);
    }
    return true;
}

// ---- Ogg ---------------------------------------------------------------------------------

const std::uint8_t* find(const Bytes& b, const char* what, std::size_t n, std::size_t from = 0)
{
    if (b.size() < n) return nullptr;
    for (std::size_t i = from; i + n <= b.size(); ++i) {
        if (std::memcmp(&b[i], what, n) == 0) return &b[i];
    }
    return nullptr;
}

bool ogg(std::FILE* f, Probe& out)
{
    const Bytes b = read_at(f, 0, 64 * 1024);
    if (b.size() < 64 || std::memcmp(b.data(), "OggS", 4) != 0) return false;
    std::uint32_t preskip = 0;
    if (const auto* v = find(b, "\x01vorbis", 7); v != nullptr && v + 16 <= b.data() + b.size()) {
        out.channels = v[11];
        out.rate = le32(v + 12);
        if (const auto* c = find(b, "\x03vorbis", 7)) {
            vorbis_comments(out, c + 7, static_cast<std::size_t>(b.data() + b.size() - (c + 7)));
        }
    } else if (const auto* o = find(b, "OpusHead", 8); o != nullptr && o + 16 <= b.data() + b.size()) {
        out.opus = true;
        out.channels = o[9];
        preskip = le16(o + 10);
        out.preskip = preskip;
        out.rate = 48000; // Opus always decodes at 48 kHz
        if (const auto* c = find(b, "OpusTags", 8)) {
            vorbis_comments(out, c + 8, static_cast<std::size_t>(b.data() + b.size() - (c + 8)));
        }
    } else {
        return false;
    }
    // The length: the last page's granule position.
    const long tail = std::max(0L, out.file_size - 64 * 1024);
    const Bytes t = read_at(f, tail, static_cast<std::size_t>(out.file_size - tail));
    const std::uint8_t* last = nullptr;
    for (const std::uint8_t* p = find(t, "OggS", 4); p != nullptr;
         p = find(t, "OggS", 4, static_cast<std::size_t>(p - t.data()) + 4)) {
        last = p;
    }
    if (last != nullptr && last + 14 <= t.data() + t.size() && out.rate > 0) {
        const std::uint64_t granule = le64(last + 6);
        if (granule > preskip && granule != ~0ULL) {
            out.duration_ms = static_cast<std::uint32_t>((granule - preskip) * 1000 / out.rate);
        }
    }
    if (out.duration_ms > 0) {
        out.kbps = static_cast<std::uint32_t>(static_cast<std::uint64_t>(out.file_size) * 8 / out.duration_ms);
    }
    return true;
}

bool ends_with(const std::string& s, const char* ext)
{
    const std::size_t n = std::strlen(ext);
    return s.size() > n && strcasecmp(s.c_str() + s.size() - n, ext) == 0;
}

} // namespace

Format format_of(const std::string& path)
{
    if (ends_with(path, ".mp3")) return Format::Mp3;
    if (ends_with(path, ".m4a") || ends_with(path, ".m4b") || ends_with(path, ".mp4")) return Format::M4a;
    if (ends_with(path, ".aac")) return Format::Aac;
    if (ends_with(path, ".flac")) return Format::Flac;
    if (ends_with(path, ".wav")) return Format::Wav;
    if (ends_with(path, ".ogg") || ends_with(path, ".oga") || ends_with(path, ".opus")) return Format::Ogg;
    if (ends_with(path, ".avi")) return Format::Avi;
    return Format::Unknown;
}

bool is_audio(const std::string& name)
{
    return !name.empty() && name[0] != '.' && format_of(name) != Format::Unknown;
}

const char* codec_name(Format f)
{
    switch (f) {
    case Format::Mp3: return "MP3";
    case Format::Aac: return "AAC";
    case Format::M4a: return "AAC (M4A)";
    case Format::Flac: return "FLAC";
    case Format::Wav: return "WAV";
    case Format::Ogg: return "Ogg";
    case Format::Avi: return "Video (MJPEG)";
    case Format::Unknown: break;
    }
    return "";
}

bool probe(std::FILE* f, const std::string& path, Probe& out)
{
    out = {};
    out.format = format_of(path);
    if (std::fseek(f, 0, SEEK_END) != 0) return false;
    out.file_size = std::ftell(f);
    out.audio_end = out.file_size;
    bool ok = false;
    switch (out.format) {
    case Format::Mp3:
        id3v2(f, out);
        id3v1(f, out);
        ok = mp3_frame(f, out);
        break;
    case Format::Aac: // ADTS: no index, no tags we read; the decoder finds the rest
        id3v2(f, out);
        ok = true;
        break;
    case Format::Flac:
        id3v2(f, out);
        ok = flac(f, out);
        break;
    case Format::Wav: ok = wav(f, out); break;
    case Format::M4a: ok = m4a(f, out); break;
    case Format::Ogg:
        ok = ogg(f, out);
        if (out.opus) out.bits = 16;
        break;
    case Format::Avi: {
        avi::Index ix;
        ok = avi::read_index(f, out.file_size, ix);
        out.duration_ms = ix.duration_ms;
        out.rate = ix.rate;
        out.channels = ix.channels;
        out.bits = ix.bits;
        out.block_align = ix.block_align;
        if (ix.duration_ms > 0) {
            out.kbps = static_cast<std::uint32_t>(static_cast<std::uint64_t>(out.file_size) * 8 / ix.duration_ms);
        }
        break;
    }
    case Format::Unknown: break;
    }
    std::fseek(f, 0, SEEK_SET);
    return ok;
}

long mp3_offset_for(const Probe& p, std::uint32_t ms)
{
    const long bytes = p.audio_end - p.audio_start;
    if (p.duration_ms == 0 || bytes <= 0) return p.audio_start;
    const float pct = std::clamp(100.0f * static_cast<float>(ms) / static_cast<float>(p.duration_ms), 0.0f, 99.9f);
    float frac;
    if (p.has_toc) {
        const int i = static_cast<int>(pct);
        const float a = p.toc[static_cast<std::size_t>(i)];
        const float b = i < 99 ? p.toc[static_cast<std::size_t>(i) + 1] : 256.0f;
        frac = (a + (b - a) * (pct - static_cast<float>(i))) / 256.0f;
    } else {
        frac = pct / 100.0f;
    }
    return p.audio_start + static_cast<long>(frac * static_cast<float>(bytes));
}

} // namespace stackchan::app::sd_music::tags
