// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// The "sd:" provider: decodes songs on the microSD card for the media engine
// (esp_audio_codec's simple decoder; WAV read directly), plus their covers
// and the card's music library (folders, search).

#include "sd_music.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <list>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <span>

#include <sys/stat.h>

#include <M5Unified.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <img_converters.h>
#include <jpeg_decoder.h>
#include <strings.h>

#include "esp_audio_dec.h"
#include "esp_audio_dec_default.h"
#include "esp_audio_simple_dec.h"
#include "esp_audio_simple_dec_default.h"
#include "impl/esp_m4a_dec.h"
#include "esp_aac_dec.h"

#include "media_source.hpp"
#include "player_screen.hpp"
#include "sd_avi.hpp"
#include "sd_card.hpp"
#include "sd_internal.hpp"
#include "sd_m4a.hpp"
#include "sd_tags.hpp"
#include "screens.hpp"
#include "worker.hpp"

namespace stackchan::app::sd_music {

namespace {

constexpr const char* kTag = "sd-music";
constexpr std::size_t kReadChunk = 16 * 1024;
constexpr std::uint32_t kMaxFrameBytes = 96 * 1024; // one video frame; sd_push.py makes them ~6 KB
// Longer than this: an audiobook / podcast / mix. It resumes where it was
// left and skips -15 / +30 like spoken word.
constexpr std::uint32_t kLongMs = 20 * 60 * 1000;
constexpr const char* kResumeFile = "/sd/music/.resume";

using tags::Format;
using tags::Probe;

std::string lower(std::string s)
{
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string stem(const std::string& name)
{
    const std::size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

std::string base_name(const std::string& path)
{
    const std::size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string dir_of(const std::string& path)
{
    const std::size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string{} : path.substr(0, slash);
}

bool card()
{
    return sd::mounted() || sd::mount().has_value();
}

bool is_dir(const std::string& path)
{
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// ---- PCM out: any channels / sample size -> mono, then down to <= 24 kHz ---------

// A half-band low-pass then every other sample: 48 -> 24 kHz, 44.1 -> 22.05.
// Taps (-1, 0, 9, 16, 9, 0, -1) / 32: cheap, and the CoreS3's speaker hears
// nothing of what it lets through near the new Nyquist.
class Halver {
public:
    void reset() { hist_.fill(0), phase_ = 0; }
    // Appends the output for `n` input samples to `out`.
    void run(const std::int16_t* in, std::size_t n, std::vector<std::int16_t>& out)
    {
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t k = hist_.size() - 1; k > 0; --k) hist_[k] = hist_[k - 1];
            hist_[0] = in[i];
            phase_ ^= 1;
            if (phase_ != 0) continue;
            const std::int32_t acc = -hist_[0] + 9 * hist_[2] + 16 * hist_[3] + 9 * hist_[4] - hist_[6];
            out.push_back(static_cast<std::int16_t>(std::clamp<std::int32_t>(acc / 32, -32768, 32767)));
        }
    }

private:
    std::array<std::int32_t, 7> hist_{};
    int phase_ = 0;
};

class Pcm {
public:
    // in_rate: the decoder's; out rate = in_rate halved until <= kMaxRate.
    void setup(std::uint32_t in_rate, std::uint32_t channels, std::uint32_t bits, std::uint32_t pts_ms,
               std::uint64_t skip_frames)
    {
        in_rate_ = in_rate;
        channels_ = std::max<std::uint32_t>(1, channels);
        bits_ = bits;
        halvings_ = 0;
        out_rate_ = in_rate;
        while (out_rate_ > media::kMaxRate && halvings_ < 3) {
            out_rate_ /= 2;
            ++halvings_;
        }
        for (auto& h : halver_) h.reset();
        pts_ = pts_ms;
        out_samples_ = 0;
        skip_ = skip_frames;
    }
    std::uint32_t out_rate() const { return out_rate_; }
    std::uint32_t pts_now() const
    {
        return pts_ + static_cast<std::uint32_t>(out_samples_ * 1000 / std::max<std::uint32_t>(1, out_rate_));
    }
    bool skipping() const { return skip_ > 0; }

    // Interleaved samples of bits_ (8 unsigned, 16 / 24 / 32 signed LE).
    void push(const std::uint8_t* data, std::size_t bytes, media::Sink& sink)
    {
        const std::size_t width = bits_ / 8;
        const std::size_t frame = width * channels_;
        std::size_t frames = frame > 0 ? bytes / frame : 0;
        if (skip_ > 0) { // dropping up to a seek point
            const std::size_t drop = static_cast<std::size_t>(std::min<std::uint64_t>(skip_, frames));
            skip_ -= drop;
            data += drop * frame;
            frames -= drop;
        }
        if (frames == 0) return;
        mono_.resize(frames);
        for (std::size_t i = 0; i < frames; ++i) {
            std::int32_t sum = 0;
            for (std::size_t c = 0; c < channels_; ++c) {
                const std::uint8_t* s = data + i * frame + c * width;
                std::int32_t v;
                switch (width) {
                case 1: v = (static_cast<std::int32_t>(s[0]) - 128) << 8; break;
                case 2: v = static_cast<std::int16_t>(s[0] | (s[1] << 8)); break;
                case 3: v = static_cast<std::int16_t>(s[1] | (s[2] << 8)); break; // top 16 bits
                default: v = static_cast<std::int16_t>(s[2] | (s[3] << 8)); break;
                }
                sum += v;
            }
            mono_[i] = static_cast<std::int16_t>(sum / static_cast<std::int32_t>(channels_));
        }
        const std::vector<std::int16_t>* cur = &mono_;
        for (int h = 0; h < halvings_; ++h) {
            auto& next = stage_[h & 1];
            next.clear();
            halver_[h].run(cur->data(), cur->size(), next);
            cur = &next;
        }
        if (cur->empty()) return;
        sink.audio(cur->data(), cur->size(), pts_now());
        out_samples_ += cur->size();
    }

private:
    std::uint32_t in_rate_ = 0, out_rate_ = 0, channels_ = 1, bits_ = 16;
    int halvings_ = 0;
    std::array<Halver, 3> halver_;
    std::vector<std::int16_t> mono_;
    std::array<std::vector<std::int16_t>, 2> stage_;
    std::uint32_t pts_ = 0;
    std::uint64_t out_samples_ = 0;
    std::uint64_t skip_ = 0; // input frames still to drop
};

// ---- the resume point of long files ----------------------------------------------

std::mutex g_resume_mutex;
std::string g_resume_ref;
std::uint32_t g_resume_ms = 0;
bool g_resume_loaded = false;

void load_resume_locked()
{
    if (g_resume_loaded) return;
    g_resume_loaded = true;
    if (auto b = sd::read_file(kResumeFile, 4096)) {
        const std::string s(b->begin(), b->end());
        const std::size_t nl = s.find('\n');
        if (nl != std::string::npos) {
            g_resume_ref = s.substr(0, nl);
            g_resume_ms = static_cast<std::uint32_t>(std::atol(s.c_str() + nl + 1));
        }
    }
}

void save_resume(std::string ref, std::uint32_t ms)
{
    worker::submit([ref = std::move(ref), ms] {
        const std::string s = ref + "\n" + std::to_string(ms) + "\n";
        (void)sd::write_file(kResumeFile, std::span<const std::uint8_t>(
                                              reinterpret_cast<const std::uint8_t*>(s.data()), s.size()));
    });
}

// ---- covers ---------------------------------------------------------------------------

// Width / height of a JPEG (baseline only: TJpgDec can't do progressive) or PNG.
bool image_size(const std::vector<std::uint8_t>& b, int& w, int& h, bool& png)
{
    png = b.size() > 24 && std::memcmp(b.data(), "\x89PNG", 4) == 0;
    if (png) {
        w = (b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19];
        h = (b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23];
        return w > 0 && h > 0;
    }
    if (b.size() < 4 || b[0] != 0xFF || b[1] != 0xD8) return false;
    for (std::size_t i = 2; i + 9 < b.size();) {
        if (b[i] != 0xFF) return false;
        const std::uint8_t m = b[i + 1];
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
            i += 2;
            continue;
        }
        const std::size_t len = (b[i + 2] << 8) | b[i + 3];
        if (m == 0xC0 || m == 0xC1) {
            h = (b[i + 5] << 8) | b[i + 6];
            w = (b[i + 7] << 8) | b[i + 8];
            return w > 0 && h > 0;
        }
        if (m >= 0xC2 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) return false; // progressive etc.
        i += 2 + len;
    }
    return false;
}

std::vector<std::uint8_t> read_region(const std::string& path, long off, std::uint32_t len)
{
    std::vector<std::uint8_t> b;
    if (len == 0 || len > 4 * 1024 * 1024) return b;
    if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
        if (std::fseek(f, off, SEEK_SET) == 0) {
            b.resize(len);
            b.resize(std::fread(b.data(), 1, len, f));
        }
        std::fclose(f);
    }
    return b;
}

// A video's picture: one of its own frames, a little way in (the first is
// often black).
std::vector<std::uint8_t> video_frame(const std::string& path)
{
    std::vector<std::uint8_t> jpg;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return jpg;
    avi::Index ix;
    avi::SeekPoint sp;
    if (std::fseek(f, 0, SEEK_END) == 0 && avi::read_index(f, std::ftell(f), ix) &&
        avi::seek_point(f, ix, std::min<std::uint32_t>(10000, ix.duration_ms / 3), sp)) {
        avi::Reader rd{f, ix, sp.off};
        avi::Chunk c;
        for (int tries = 0; tries < 40 && rd.next(c); ++tries) {
            if (c.kind != avi::Chunk::Kind::Video || c.size == 0 || c.size > kMaxFrameBytes) continue;
            jpg.resize(c.size);
            if (!rd.read(jpg.data(), jpg.size())) jpg.clear();
            break;
        }
    }
    std::fclose(f);
    return jpg;
}

// The picture for a song (embedded, else its folder's), a video (a frame of
// it) or a folder (a cover file, else its first song's embedded one).
std::vector<std::uint8_t> find_picture(const std::string& path)
{
    const bool dir = is_dir(path);
    if (!dir && tags::format_of(path) == Format::Avi) return video_frame(path);
    const std::string folder = dir ? path : dir_of(path);
    auto embedded = [](const std::string& file) {
        std::vector<std::uint8_t> b;
        if (std::FILE* f = std::fopen(file.c_str(), "rb")) {
            Probe p;
            const bool ok = tags::probe(f, file, p);
            std::fclose(f);
            if (ok && p.cover_len > 0) b = read_region(file, p.cover_offset, p.cover_len);
        }
        return b;
    };
    if (!dir) {
        if (auto b = embedded(path); !b.empty()) return b;
    }
    auto entries = sd::list(folder);
    if (!entries) return {};
    static const char* const kNames[] = {"cover", "folder", "front", "album", "albumart"};
    const sd::Entry* any_image = nullptr;
    const sd::Entry* first_song = nullptr;
    for (const auto& e : *entries) {
        if (e.dir) continue;
        const std::string l = lower(e.name);
        const bool image = l.ends_with(".jpg") || l.ends_with(".jpeg") || l.ends_with(".png");
        if (image) {
            for (const char* n : kNames) {
                if (lower(stem(e.name)) == n) return sd::read_file(folder + "/" + e.name, 4 * 1024 * 1024).value_or(std::vector<std::uint8_t>{});
            }
            if (any_image == nullptr) any_image = &e;
        } else if (first_song == nullptr && tags::is_audio(e.name)) {
            first_song = &e;
        }
    }
    if (any_image != nullptr) return sd::read_file(folder + "/" + any_image->name, 4 * 1024 * 1024).value_or(std::vector<std::uint8_t>{});
    if (dir && first_song != nullptr) return embedded(folder + "/" + first_song->name);
    return {};
}

// A JPEG (any subsampling: M5GFX's decoder draws 4:4:4 black) decoded by
// esp_jpeg at the biggest 1/2^n that still covers w x h, into PSRAM.
bool decode_jpeg(const std::vector<std::uint8_t>& pic, int w, int h, std::vector<std::uint16_t>& px, int& pw, int& ph)
{
    esp_jpeg_image_cfg_t cfg{};
    cfg.indata = const_cast<std::uint8_t*>(pic.data());
    cfg.indata_size = static_cast<std::uint32_t>(pic.size());
    cfg.out_format = JPEG_IMAGE_FORMAT_RGB565;
    esp_jpeg_image_output_t info{};
    if (const esp_err_t e = esp_jpeg_get_image_info(&cfg, &info); e != ESP_OK || info.width == 0 || info.height == 0) {
        ESP_LOGW(kTag, "jpeg info: %s %ux%u", esp_err_to_name(e), info.width, info.height);
        return false;
    }
    static constexpr esp_jpeg_image_scale_t kScales[] = {JPEG_IMAGE_SCALE_1_8, JPEG_IMAGE_SCALE_1_4,
                                                         JPEG_IMAGE_SCALE_1_2, JPEG_IMAGE_SCALE_0};
    static constexpr int kDiv[] = {8, 4, 2, 1};
    int k = 3;
    for (int i = 0; i < 4; ++i) {
        if (info.width / kDiv[i] >= w && info.height / kDiv[i] >= h) {
            k = i;
            break;
        }
    }
    pw = (info.width + kDiv[k] - 1) / kDiv[k];
    ph = (info.height + kDiv[k] - 1) / kDiv[k];
    px.assign(static_cast<std::size_t>(pw + 8) * (ph + 8), 0); // tjpgd writes whole MCUs
    cfg.outbuf = reinterpret_cast<std::uint8_t*>(px.data());
    cfg.outbuf_size = static_cast<std::uint32_t>(px.size() * 2);
    cfg.out_scale = kScales[k];
    cfg.flags.swap_color_bytes = 1; // big-endian, like M5GFX's sprites
    if (const esp_err_t e = esp_jpeg_decode(&cfg, &info); e != ESP_OK) {
        ESP_LOGW(kTag, "jpeg decode: %s (%dx%d at 1/%d)", esp_err_to_name(e), pw, ph, kDiv[k]);
        return false;
    }
    pw = info.width;
    ph = info.height;
    return true;
}

// Scales a picture into w x h (fitted, on a dark background) and encodes it
// as a small baseline JPEG the player's decoder can draw. Empty if it can't.
std::vector<std::uint8_t> make_thumb(const std::vector<std::uint8_t>& pic, int w, int h)
{
    int iw = 0, ih = 0;
    bool png = false;
    if (!image_size(pic, iw, ih, png)) return {};
    M5Canvas c;
    c.setColorDepth(16);
    c.setPsram(true);
    if (c.createSprite(w, h) == nullptr) return {};
    c.fillScreen(c.color565(16, 17, 22));
    if (png) {
        const float sc = std::min(static_cast<float>(w) / iw, static_cast<float>(h) / ih);
        const int dw = static_cast<int>(iw * sc), dh = static_cast<int>(ih * sc);
        c.drawPng(pic.data(), pic.size(), (w - dw) / 2, (h - dh) / 2, dw, dh, 0, 0, sc, sc);
    } else {
        std::vector<std::uint16_t> px;
        int pw = 0, ph = 0;
        if (!decode_jpeg(pic, w, h, px, pw, ph)) {
            c.deleteSprite();
            return {};
        }
        const float z = std::min(static_cast<float>(w) / pw, static_cast<float>(h) / ph);
        c.pushImageRotateZoomWithAA(w / 2.0f, h / 2.0f, pw / 2.0f, ph / 2.0f, 0, z, z, pw, ph,
                                    reinterpret_cast<const lgfx::swap565_t*>(px.data()));
    }
    std::vector<std::uint8_t> jpg;
    auto out = [](void* arg, std::size_t index, const void* data, std::size_t len) -> std::size_t {
        auto& v = *static_cast<std::vector<std::uint8_t>*>(arg);
        if (v.size() < index + len) v.resize(index + len);
        std::memcpy(v.data() + index, data, len);
        return len;
    };
    const bool ok = fmt2jpg_cb(static_cast<std::uint8_t*>(c.getBuffer()), static_cast<std::size_t>(w) * h * 2, w, h,
                               PIXFORMAT_RGB565, 85, out, &jpg);
    c.deleteSprite();
    return ok ? jpg : std::vector<std::uint8_t>{};
}

constexpr const char* kCoverCache = "/sd/music/.covers";

// The cached thumbnail's file: named by the source's path, size and date and
// the thumbnail's size, so a changed song or folder makes a new one. Empty if
// the source is gone.
std::string cache_path(const std::string& path, int w, int h)
{
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return {};
    std::uint64_t hash = 1469598103934665603ULL; // FNV-1a
    auto mix = [&](const void* p, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) {
            hash ^= static_cast<const std::uint8_t*>(p)[i];
            hash *= 1099511628211ULL;
        }
    };
    mix(path.data(), path.size());
    const std::int64_t size = st.st_size, mtime = st.st_mtime;
    mix(&size, sizeof(size));
    mix(&mtime, sizeof(mtime));
    char name[64];
    std::snprintf(name, sizeof(name), "%s/%016llx-%dx%d.jpg", kCoverCache, static_cast<unsigned long long>(hash), w, h);
    return name;
}

class Covers {
public:
    const std::vector<std::uint8_t>* get(const std::string& path, int w, int h, std::function<void()> ready)
    {
        const std::string key = path + "#" + std::to_string(w) + "x" + std::to_string(h);
        std::lock_guard lock{mutex_};
        if (auto it = cache_.find(key); it != cache_.end()) return it->second.empty() ? nullptr : &it->second;
        if (pending_.insert(key).second) {
            worker::submit([this, key, path, w, h, ready = std::move(ready)] {
                std::vector<std::uint8_t> jpg;
                const auto t0 = esp_timer_get_time();
                if (card()) {
                    // Made once, kept on the card: finding and scaling a
                    // cover takes seconds on the shared SPI bus, reading
                    // back 3 KB doesn't.
                    const std::string cached = cache_path(path, w, h);
                    if (cached.empty()) {
                        // no such file
                    } else if (auto b = sd::read_file(cached, 256 * 1024)) {
                        jpg = std::move(*b); // empty = there's no picture
                    } else {
                        const auto pic = find_picture(path);
                        if (!pic.empty()) jpg = make_thumb(pic, w, h);
                        // An empty file = looked, there's none.
                        (void)sd::make_dirs(kCoverCache);
                        (void)sd::write_file(cached, jpg);
                        ESP_LOGI(kTag, "cover %dx%d of %s: %u B in %d ms", w, h, path.c_str(),
                                 static_cast<unsigned>(jpg.size()),
                                 static_cast<int>((esp_timer_get_time() - t0) / 1000));
                    }
                }
                {
                    std::lock_guard lock{mutex_};
                    pending_.erase(key);
                    cache_[key] = std::move(jpg); // empty = no picture
                    order_.push_back(key);
                    while (order_.size() > 40) {
                        cache_.erase(order_.front());
                        order_.pop_front();
                    }
                }
                if (ready) ready();
            });
        }
        return nullptr;
    }

private:
    std::mutex mutex_;
    std::map<std::string, std::vector<std::uint8_t>> cache_;
    std::list<std::string> order_;
    std::set<std::string> pending_;
};

Covers g_covers;

// ---- Ogg pages: seeking by their granule positions --------------------------------

struct OggPage {
    long offset = -1;
    std::uint64_t granule = 0; // ~0 = no packet ends on this page
    long next = -1;            // the page after it
};

// The first page starting at or after `from`, looked for within `search`
// bytes (a page header is at most 282: at a known page start that's enough).
OggPage ogg_page_at(std::FILE* f, long from, std::size_t search = 282)
{
    OggPage pg;
    std::vector<std::uint8_t> b(search + 282);
    if (std::fseek(f, from, SEEK_SET) != 0) return pg;
    b.resize(std::fread(b.data(), 1, b.size(), f));
    for (std::size_t i = 0; i + 27 <= b.size(); ++i) {
        if (std::memcmp(&b[i], "OggS", 4) != 0 || b[i + 4] != 0) continue;
        const std::size_t nseg = b[i + 26];
        if (i + 27 + nseg > b.size()) break;
        std::size_t body = 0;
        for (std::size_t k = 0; k < nseg; ++k) body += b[i + 27 + k];
        std::uint64_t g = 0;
        for (int k = 7; k >= 0; --k) g = (g << 8) | b[i + 6 + static_cast<std::size_t>(k)];
        pg.offset = from + static_cast<long>(i);
        pg.granule = g;
        pg.next = pg.offset + 27 + static_cast<long>(nseg + body);
        return pg;
    }
    return pg;
}

// Where to carry on reading for `start_ms`: after the header pages (whose
// granule is 0), the page that follows the last one ending before the
// target. `header_end` = the first audio page; `pts_ms` = where the audio
// from `page` begins.
bool ogg_seek(std::FILE* f, const Probe& p, std::uint32_t start_ms, long& header_end, long& page, std::uint32_t& pts_ms)
{
    if (p.rate == 0) return false;
    OggPage pg = ogg_page_at(f, 0);
    for (int i = 0; i < 64 && pg.offset >= 0 && pg.granule == 0; ++i) pg = ogg_page_at(f, pg.next);
    if (pg.offset < 0) return false;
    header_end = pg.offset;
    const std::uint64_t target = static_cast<std::uint64_t>(start_ms) * p.rate / 1000 + p.preskip;
    // Bisect to within 64 KB, then walk.
    OggPage before{}; // the last page known to end before the target
    long lo = header_end, hi = p.file_size;
    while (hi - lo > 64 * 1024) {
        const long mid = lo + (hi - lo) / 2;
        OggPage m = ogg_page_at(f, mid, 16 * 1024);
        if (m.offset < 0) m = ogg_page_at(f, mid, 64 * 1024);
        if (m.offset < 0 || m.offset >= hi) {
            hi = mid;
            continue;
        }
        if (m.granule != ~0ULL && m.granule < target) {
            before = m;
            lo = m.next;
        } else {
            hi = mid;
        }
    }
    OggPage cur = before.offset >= 0 ? ogg_page_at(f, before.next) : ogg_page_at(f, header_end);
    for (int i = 0; i < 4096 && cur.offset >= 0; ++i) {
        if (cur.granule != ~0ULL && cur.granule >= target) break;
        if (cur.granule != ~0ULL) before = cur;
        cur = ogg_page_at(f, cur.next);
    }
    if (before.offset < 0) { // the target is in the first audio page
        page = header_end;
        pts_ms = 0;
        return true;
    }
    page = before.next;
    const std::uint64_t g = before.granule > p.preskip ? before.granule - p.preskip : 0;
    pts_ms = static_cast<std::uint32_t>(g * 1000 / p.rate);
    return true;
}

// ---- the provider -------------------------------------------------------------------

class SdProvider final : public media::Provider {
public:
    bool pause_in_place() const override { return true; }

    void progress(const std::string& ref, std::uint32_t pos, std::uint32_t dur) override
    {
        if (dur < kLongMs) return; // songs start from the top
        std::lock_guard lock{g_resume_mutex};
        load_resume_locked();
        const bool near_end = pos + 30000 >= dur;
        if (near_end && g_resume_ref != ref) return;
        g_resume_ref = near_end ? std::string{} : ref;
        g_resume_ms = near_end ? 0 : pos;
        save_resume(g_resume_ref, g_resume_ms);
    }

    const std::vector<std::uint8_t>* cover(const std::string& ref, int size, std::function<void()> ready) override
    {
        return g_covers.get(path_of(ref), size, size, std::move(ready));
    }

    const std::vector<std::uint8_t>* art(const std::string& ref, std::function<void()> ready) override
    {
        return g_covers.get(path_of(ref), screens::kW, screens::kH, std::move(ready));
    }

    media::End play(const std::string& ref, std::int32_t start_ms, bool video, media::Sink& sink,
                    std::string& error) override
    {
        const std::string path = path_of(ref);
        if (!card()) {
            error = "No SD card";
            return media::End::Error;
        }
        std::FILE* f = std::fopen(path.c_str(), "rb");
        if (f == nullptr) {
            error = "Can't find that song on the card";
            return media::End::Error;
        }
        std::setvbuf(f, nullptr, _IOFBF, kReadChunk);
        Probe p;
        if (!tags::probe(f, path, p)) {
            std::fclose(f);
            error = "Can't read this file";
            return media::End::Error;
        }
        if (p.format == Format::M4a && p.moov_after_mdat) {
            std::fclose(f);
            error = "Copy this M4A again with tools/sd_push.py (it needs its index first)";
            return media::End::Error;
        }
        if (start_ms < 0) {
            std::lock_guard lock{g_resume_mutex};
            load_resume_locked();
            start_ms = p.duration_ms >= kLongMs && g_resume_ref == ref ? static_cast<std::int32_t>(g_resume_ms) : 0;
        }
        const auto start = static_cast<std::uint32_t>(start_ms);

        media::Info info;
        info.title = p.title.empty() ? stem(base_name(path)) : p.title;
        info.artist = p.artist.empty() ? p.album_artist : p.artist;
        info.meta.album = p.album;
        info.meta.album_artist = p.album_artist;
        info.meta.genre = p.genre;
        info.meta.codec = tags::codec_name(p.format);
        if (p.format == Format::Ogg) info.meta.codec = p.opus ? "Opus" : "Vorbis";
        info.meta.year = p.year;
        info.meta.track = p.track;
        info.meta.disc = p.disc;
        info.meta.kbps = static_cast<int>(p.kbps);
        info.meta.khz = static_cast<float>(p.rate) / 1000.0f;
        info.duration_ms = p.duration_ms;
        info.spoken = p.duration_ms >= kLongMs;

        media::End end;
        m4a::Index ix;
        if (p.format == Format::Avi) {
            end = play_avi(f, p, start, video, info, sink, error);
        } else if (p.format == Format::Wav) {
            end = play_wav(f, p, start, info, sink, error);
        } else if (p.format == Format::M4a && m4a::read_index(f, p.file_size, ix) && ix.aac) {
            end = play_m4a(f, path, ix, start, info, sink, error);
        } else {
            end = play_coded(f, p, start, info, sink, error);
        }
        std::fclose(f);
        return end;
    }

private:
    media::End play_wav(std::FILE* f, const Probe& p, std::uint32_t start, media::Info& info, media::Sink& sink,
                        std::string&)
    {
        Pcm pcm;
        pcm.setup(p.rate, p.channels, p.bits, start, 0);
        info.rate = pcm.out_rate();
        sink.info(info, start);
        const long off = p.audio_start + static_cast<long>(static_cast<std::uint64_t>(start) * p.rate / 1000) *
                                             static_cast<long>(p.block_align);
        if (std::fseek(f, std::min(off, p.audio_end), SEEK_SET) != 0) return media::End::Eof;
        std::vector<std::uint8_t> buf(kReadChunk / p.block_align * p.block_align);
        long left = p.audio_end - std::min(off, p.audio_end);
        while (left > 0) {
            if (!sink.alive()) return media::End::Aborted;
            const std::size_t n = std::fread(buf.data(), 1, std::min<long>(left, static_cast<long>(buf.size())), f);
            if (n == 0) break;
            pcm.push(buf.data(), n, sink);
            left -= static_cast<long>(n);
        }
        return media::End::Eof;
    }

    // A video: an AVI's MJPEG frames to the player as they are, its PCM to
    // the speaker. The sound's back-pressure paces the reading, so the file
    // is read a few seconds ahead of what's on screen.
    media::End play_avi(std::FILE* f, const Probe& p, std::uint32_t start, bool video, media::Info& info,
                        media::Sink& sink, std::string& error)
    {
        avi::Index ix;
        if (!avi::read_index(f, p.file_size, ix) || !ix.pcm() || ix.width > screens::kW || ix.height > screens::kH) {
            error = "Copy this video again with tools/sd_push.py (it converts it for the robot)";
            return media::End::Error;
        }
        avi::SeekPoint sp;
        if (!avi::seek_point(f, ix, start, sp)) return media::End::Eof;
        const auto pts = static_cast<std::uint32_t>(sp.audio_bytes * 1000 / (static_cast<std::uint64_t>(ix.rate) * ix.block_align));
        Pcm pcm;
        pcm.setup(ix.rate, ix.channels, ix.bits, pts, 0);
        info.rate = pcm.out_rate();
        info.spoken = false;
        if (video) {
            info.video_w = ix.width;
            info.video_h = ix.height;
        }
        sink.info(info, pts);
        ESP_LOGI(kTag, "video: %s %dx%d, %u frames at %u us, PCM %u Hz %u ch, from frame %u", info.title.c_str(),
                 ix.width, ix.height, static_cast<unsigned>(ix.frames), static_cast<unsigned>(ix.us_per_frame),
                 static_cast<unsigned>(ix.rate), static_cast<unsigned>(ix.channels), static_cast<unsigned>(sp.frame));

        avi::Reader rd{f, ix, sp.off};
        avi::Chunk c;
        std::vector<std::uint8_t> buf(kReadChunk / ix.block_align * ix.block_align);
        std::uint32_t frame = sp.frame;
        while (rd.next(c)) {
            if (!sink.alive()) return media::End::Aborted;
            if (c.kind == avi::Chunk::Kind::Video) {
                const auto at = static_cast<std::uint32_t>(static_cast<std::uint64_t>(frame) * ix.us_per_frame / 1000);
                ++frame;
                if (!video || c.size == 0 || c.size > kMaxFrameBytes) continue; // 0 = the last frame again
                std::vector<std::uint8_t> jpg(c.size);
                if (!rd.read(jpg.data(), jpg.size())) break;
                sink.video(at, std::move(jpg));
            } else if (c.kind == avi::Chunk::Kind::Audio) {
                std::uint32_t left = c.size;
                while (left > 0) {
                    const std::size_t n = std::min<std::size_t>(left, buf.size());
                    if (!rd.read(buf.data(), n)) return media::End::Eof;
                    pcm.push(buf.data(), n, sink);
                    left -= static_cast<std::uint32_t>(n);
                    if (!sink.alive()) return media::End::Aborted;
                }
            }
        }
        return media::End::Eof;
    }

    // AAC in an M4A / M4B: frames found through the sample tables (a second
    // handle reads those), each given an ADTS header for the AAC decoder.
    media::End play_m4a(std::FILE* f, const std::string& path, const m4a::Index& ix, std::uint32_t start,
                        media::Info& info, media::Sink& sink, std::string& error)
    {
        std::FILE* tables = std::fopen(path.c_str(), "rb");
        if (tables == nullptr) {
            error = "Can't read this file";
            return media::End::Error;
        }
        std::setvbuf(tables, nullptr, _IOFBF, 4096);
        m4a::Reader rd{tables, ix};
        const std::uint32_t first = rd.sample_at(static_cast<std::uint64_t>(start) * ix.timescale / 1000);
        if (!rd.seek(first)) {
            std::fclose(tables);
            return start > 0 ? media::End::Eof : (error = "Can't read this file", media::End::Error);
        }
        const auto pts = static_cast<std::uint32_t>(rd.time_of(first) * 1000 / ix.timescale);

        esp_aac_dec_cfg_t aac{};
        aac.aac_plus_enable = true;
        esp_audio_dec_cfg_t cfg{};
        cfg.type = ESP_AUDIO_TYPE_AAC;
        cfg.cfg = &aac;
        cfg.cfg_sz = sizeof(aac);
        esp_audio_dec_handle_t dec = nullptr;
        if (esp_audio_dec_open(&cfg, &dec) != ESP_AUDIO_ERR_OK || dec == nullptr) {
            std::fclose(tables);
            error = "Not enough memory to decode";
            return media::End::Error;
        }
        ESP_LOGI(kTag, "M4A: %s %u Hz %u ch (AAC ot %u), frame %u of %u, %u ms", info.title.c_str(),
                 static_cast<unsigned>(ix.rate), static_cast<unsigned>(ix.channels),
                 static_cast<unsigned>(ix.object_type), static_cast<unsigned>(first),
                 static_cast<unsigned>(ix.stsz_n), static_cast<unsigned>(pts));

        std::vector<std::uint8_t> frame(4096), out(16 * 1024);
        Pcm pcm;
        bool started = false;
        int bad = 0;
        media::End end = media::End::Eof;
        long off = 0;
        std::uint32_t size = 0;
        while (rd.next(off, size)) {
            if (!sink.alive()) {
                end = media::End::Aborted;
                break;
            }
            if (size + 7 > frame.size()) frame.resize(size + 7);
            m4a::adts_header(ix, size, frame.data());
            if (std::fseek(f, off, SEEK_SET) != 0 || std::fread(frame.data() + 7, 1, size, f) != size) break;
            esp_audio_dec_in_raw_t raw{};
            raw.buffer = frame.data();
            raw.len = size + 7;
            esp_audio_dec_out_frame_t o{};
            o.buffer = out.data();
            o.len = static_cast<std::uint32_t>(out.size());
            esp_audio_err_t ret = esp_audio_dec_process(dec, &raw, &o);
            if (ret == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                out.resize(o.needed_size);
                o.buffer = out.data();
                o.len = static_cast<std::uint32_t>(out.size());
                ret = esp_audio_dec_process(dec, &raw, &o);
            }
            if (ret != ESP_AUDIO_ERR_OK) {
                if (++bad > 20 && !started) {
                    error = "Couldn't decode this AAC file";
                    end = media::End::Error;
                    break;
                }
                continue; // one bad frame: skip it
            }
            if (o.decoded_size == 0) continue;
            if (!started) {
                esp_audio_dec_info_t di{};
                esp_audio_dec_get_info(dec, &di);
                const std::uint32_t rate = di.sample_rate > 0 ? di.sample_rate : ix.rate;
                pcm.setup(rate, di.channel > 0 ? di.channel : ix.channels, di.bits_per_sample > 0 ? di.bits_per_sample : 16,
                          pts, 0);
                info.rate = pcm.out_rate();
                info.meta.khz = static_cast<float>(rate) / 1000.0f;
                sink.info(info, pts);
                started = true;
            }
            pcm.push(o.buffer, o.decoded_size, sink);
        }
        esp_audio_dec_close(dec);
        std::fclose(tables);
        if (end == media::End::Eof && !started && start == 0) {
            error = "Couldn't decode this AAC file";
            return media::End::Error;
        }
        return sink.alive() ? end : media::End::Aborted;
    }

    media::End play_coded(std::FILE* f, const Probe& p, std::uint32_t start, media::Info& info, media::Sink& sink,
                          std::string& error)
    {
        esp_audio_simple_dec_cfg_t cfg{};
        esp_aac_dec_cfg_t aac{};
        esp_m4a_dec_cfg_t m4a{};
        switch (p.format) {
        case Format::Mp3: cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3; break;
        case Format::Aac:
            cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC;
            aac.aac_plus_enable = true;
            cfg.dec_cfg = &aac;
            cfg.cfg_size = sizeof(aac);
            break;
        case Format::M4a:
            cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_M4A;
            m4a.aac_plus_enable = true;
            cfg.dec_cfg = &m4a;
            cfg.cfg_size = sizeof(m4a);
            break;
        case Format::Flac: cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_FLAC; break;
        case Format::Ogg: cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_OGG; break;
        default:
            error = "Can't play this kind of file";
            return media::End::Error;
        }
        esp_audio_simple_dec_handle_t dec = nullptr;
        if (esp_audio_simple_dec_open(&cfg, &dec) != ESP_AUDIO_ERR_OK || dec == nullptr) {
            error = "Not enough memory to decode";
            return media::End::Error;
        }

        // Where to start reading, and what still has to be decoded and
        // dropped: MP3 and ADTS jump by bytes (the decoder finds the next
        // frame); the others need their headers, so they decode from the top.
        long feed_from = 0;
        long jump_at = -1, jump_to = 0; // after the byte jump_at, carry on from jump_to
        std::uint32_t pts = start;
        std::uint32_t skip_ms = 0;
        if (p.format == Format::Mp3) {
            feed_from = start > 0 ? tags::mp3_offset_for(p, start) : p.audio_start;
        } else if (p.format == Format::Aac) {
            feed_from = start > 0 && p.duration_ms > 0
                            ? static_cast<long>(static_cast<std::uint64_t>(p.file_size) * start / p.duration_ms)
                            : 0;
        } else if (p.format == Format::Flac && start > 0 && p.duration_ms > 0) {
            // The headers first, then straight to about the right byte: the
            // FLAC parser syncs on the next frame header.
            jump_at = p.audio_start;
            jump_to = p.audio_start + static_cast<long>(static_cast<std::uint64_t>(p.audio_end - p.audio_start) *
                                                        start / p.duration_ms);
        } else if (p.format == Format::Ogg && start > 0) {
            // The header pages, then the page the target is in; the little
            // left before the target is decoded and dropped.
            long header_end = 0, page = 0;
            std::uint32_t page_ms = 0;
            if (ogg_seek(f, p, start, header_end, page, page_ms) && page > header_end) {
                jump_at = header_end;
                jump_to = page;
                pts = page_ms;
                skip_ms = start > page_ms ? start - page_ms : 0;
            } else {
                skip_ms = start;
            }
        } else {
            skip_ms = start; // ALAC in M4A: decode from the top and drop up to the start
        }
        std::fseek(f, feed_from, SEEK_SET);
        ESP_LOGI(kTag, "%s: %s %u Hz %u ch, %u ms, audio %ld..%ld, feed from %ld", tags::codec_name(p.format),
                 info.title.c_str(), static_cast<unsigned>(p.rate), static_cast<unsigned>(p.channels),
                 static_cast<unsigned>(p.duration_ms), p.audio_start, p.audio_end, feed_from);
        const long feed_end = p.format == Format::Mp3 ? p.audio_end : p.file_size;
        long fed = feed_from;

        std::vector<std::uint8_t> in(kReadChunk);
        std::vector<std::uint8_t> out(16 * 1024);
        Pcm pcm;
        bool started = false, any = false;
        media::End end = media::End::Eof;
        bool failed = false;
        while (!failed) {
            if (!sink.alive()) {
                end = media::End::Aborted;
                break;
            }
            if (jump_at >= 0 && fed >= jump_at) {
                std::fseek(f, jump_to, SEEK_SET);
                fed = jump_to;
                jump_at = -1;
            }
            const long limit = jump_at >= 0 ? jump_at : feed_end;
            const std::size_t want = static_cast<std::size_t>(std::min<long>(static_cast<long>(in.size()), limit - fed));
            const std::size_t n = want > 0 ? std::fread(in.data(), 1, want, f) : 0;
            fed += static_cast<long>(n);
            esp_audio_simple_dec_raw_t raw{};
            raw.buffer = in.data();
            raw.len = static_cast<std::uint32_t>(n);
            raw.eos = jump_at < 0 && (n < want || fed >= feed_end);
            if (n == 0 && !raw.eos) break;
            do {
                esp_audio_simple_dec_out_t frame{};
                frame.buffer = out.data();
                frame.len = static_cast<std::uint32_t>(out.size());
                const esp_audio_err_t ret = esp_audio_simple_dec_process(dec, &raw, &frame);
                if (ret == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                    out.resize(frame.needed_size);
                    continue;
                }
                if (ret != ESP_AUDIO_ERR_OK) {
                    ESP_LOGW(kTag, "decode error %d at byte %ld", static_cast<int>(ret), fed);
                    failed = true;
                    break;
                }
                if (frame.decoded_size > 0) {
                    if (!started) {
                        esp_audio_simple_dec_info_t di{};
                        esp_audio_simple_dec_get_info(dec, &di);
                        const std::uint32_t rate = di.sample_rate > 0 ? di.sample_rate : p.rate;
                        const std::uint32_t ch = di.channel > 0 ? di.channel : p.channels;
                        const std::uint32_t bits = di.bits_per_sample > 0 ? di.bits_per_sample : 16;
                        pcm.setup(rate, ch, bits, pts, static_cast<std::uint64_t>(skip_ms) * rate / 1000);
                        pts = pcm.pts_now();
                        info.rate = pcm.out_rate();
                        if (info.meta.khz == 0) info.meta.khz = static_cast<float>(rate) / 1000.0f;
                        sink.info(info, pts);
                        started = true;
                    }
                    pcm.push(frame.buffer, frame.decoded_size, sink);
                    any = any || !pcm.skipping();
                    if (!sink.alive()) break;
                }
                raw.len -= raw.consumed;
                raw.buffer += raw.consumed;
            } while (raw.len > 0);
            if (raw.eos) break;
        }
        esp_audio_simple_dec_close(dec);
        if (failed && !any) {
            error = "Couldn't decode this " + std::string{tags::codec_name(p.format)} + " file";
            return media::End::Error;
        }
        return sink.alive() ? end : media::End::Aborted; // a broken tail ends the song early
    }
};

SdProvider g_provider;

// ---- the library --------------------------------------------------------------------

// Names sorted like a person would: case-insensitive, digits by value
// ("2 Song" before "10 Song").
bool natural_less(const std::string& a, const std::string& b)
{
    std::size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const auto ca = static_cast<unsigned char>(a[i]), cb = static_cast<unsigned char>(b[j]);
        if (std::isdigit(ca) && std::isdigit(cb)) {
            std::size_t ei = i, ej = j;
            while (ei < a.size() && std::isdigit(static_cast<unsigned char>(a[ei]))) ++ei;
            while (ej < b.size() && std::isdigit(static_cast<unsigned char>(b[ej]))) ++ej;
            const unsigned long na = std::strtoul(a.substr(i, ei - i).c_str(), nullptr, 10);
            const unsigned long nb = std::strtoul(b.substr(j, ej - j).c_str(), nullptr, 10);
            if (na != nb) return na < nb;
            i = ei;
            j = ej;
            continue;
        }
        const int la = std::tolower(ca), lb = std::tolower(cb);
        if (la != lb) return la < lb;
        ++i;
        ++j;
    }
    return a.size() - i < b.size() - j;
}

void collect(const std::string& dir, std::vector<media::QueueItem>& out, std::size_t max, int depth)
{
    auto entries = sd::list(dir);
    if (!entries) return;
    std::vector<sd::Entry> e = std::move(*entries);
    std::sort(e.begin(), e.end(), [](const sd::Entry& a, const sd::Entry& b) { return natural_less(a.name, b.name); });
    for (const auto& x : e) { // songs of this folder first, then its subfolders
        if (out.size() >= max) return;
        if (!x.dir && tags::is_audio(x.name)) out.push_back({ref_for(dir + "/" + x.name), stem(x.name)});
    }
    if (depth >= 4) return;
    for (const auto& x : e) {
        if (out.size() >= max) return;
        if (x.dir && x.name[0] != '.') collect(dir + "/" + x.name, out, max, depth + 1);
    }
}

// Lowercase words of letters and digits.
std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> w;
    std::string cur;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || c >= 0x80) {
            cur.push_back(static_cast<char>(std::tolower(c)));
        } else if (!cur.empty()) {
            w.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) w.push_back(cur);
    return w;
}

// How well `name` matches the query: -1 = misses a word; more = tighter.
int match(const std::vector<std::string>& q, const std::string& name)
{
    const auto n = words(name);
    if (n.empty()) return -1;
    int exact = 0;
    for (const auto& w : q) {
        bool found = false;
        for (const auto& x : n) {
            if (x == w) {
                found = true;
                ++exact;
                break;
            }
            if (x.find(w) != std::string::npos) found = true;
        }
        if (!found) return -1;
    }
    // All words there: whole words and fewer extra words score higher.
    return 100 + exact * 10 - static_cast<int>(n.size());
}

struct Best {
    int score = -1;
    std::string path;
    bool dir = false;
};

void search_dir(const std::string& dir, const std::vector<std::string>& q, Best& best, int depth, int& budget)
{
    auto entries = sd::list(dir);
    if (!entries) return;
    for (const auto& e : *entries) {
        if (--budget < 0) return;
        if (e.name[0] == '.') continue;
        if (!e.dir && !tags::is_audio(e.name)) continue;
        const int m = match(q, e.dir ? e.name : stem(e.name));
        if (m < 0) continue;
        // A folder wins a tie: "play abbey road" means the album.
        const int s = m + (e.dir ? 1 : 0);
        if (s > best.score) best = {s, dir + "/" + e.name, e.dir};
    }
    if (depth >= 4) return;
    for (const auto& e : *entries) {
        if (e.dir && e.name[0] != '.') search_dir(dir + "/" + e.name, q, best, depth + 1, budget);
    }
}

} // namespace

std::string ref_for(const std::string& path)
{
    return std::string{kPrefix} + path;
}

std::string path_of(const std::string& ref)
{
    return ref.rfind(kPrefix, 0) == 0 ? ref.substr(std::strlen(kPrefix)) : ref;
}

std::vector<media::QueueItem> folder_queue(const std::string& dir, std::size_t max)
{
    std::vector<media::QueueItem> q;
    if (card()) collect(dir, q, max, 0);
    return q;
}

std::vector<media::QueueItem> queue_for(const std::string& ref)
{
    const std::string path = path_of(ref);
    if (!card()) return {};
    if (is_dir(path)) return folder_queue(path);
    // A song: it and the rest of its folder (not the subfolders).
    std::vector<media::QueueItem> q;
    auto entries = sd::list(dir_of(path));
    if (!entries) return q;
    std::vector<sd::Entry> e = std::move(*entries);
    std::sort(e.begin(), e.end(), [](const sd::Entry& a, const sd::Entry& b) { return natural_less(a.name, b.name); });
    const std::string name = base_name(path);
    bool on = false;
    for (const auto& x : e) {
        if (x.dir || !tags::is_audio(x.name)) continue;
        if (x.name == name) on = true;
        if (on && q.size() < 500) q.push_back({ref_for(dir_of(path) + "/" + x.name), stem(x.name)});
    }
    if (q.empty() && tags::is_audio(name)) q.push_back({ref, stem(name)});
    return q;
}

std::vector<media::QueueItem> search(const std::string& query, std::string& title, std::string& why)
{
    if (!card()) {
        why = "there's no SD card in the robot";
        return {};
    }
    const auto q = words(query);
    if (q.empty()) {
        why = "nothing to search for";
        return {};
    }
    Best best;
    int budget = 4000; // entries looked at, at most
    search_dir(sd::kMusic, q, best, 0, budget);
    search_dir(sd::kVideos, q, best, 0, budget);
    if (best.score < 0) {
        why = "nothing in the SD card's music or videos folders matches \"" + query + "\"";
        return {};
    }
    title = best.dir ? base_name(best.path) : stem(base_name(best.path));
    auto queue = queue_for(ref_for(best.path));
    if (queue.empty()) why = "\"" + title + "\" has no songs in it";
    return queue;
}

bool play(const std::string& ref, bool shuffle, std::string& why)
{
    auto q = queue_for(ref);
    if (q.empty()) {
        why = card() ? "no songs there" : "no SD card";
        return false;
    }
    if (shuffle) std::shuffle(q.begin(), q.end(), std::mt19937{esp_random()});
    const std::string path = path_of(ref);
    const bool folder = is_dir(path);
    media::play(std::move(q), 0, -1, true); // true: show a video's picture (songs have none)
    if (folder && path != sd::kMusic && path != sd::kVideos) media::set_source(ref, base_name(path));
    media_ui::open_player();
    return true;
}

bool shuffle_all(std::string& why)
{
    return play(ref_for(sd::kMusic), true, why);
}

namespace detail {

void register_provider()
{
    esp_audio_dec_register_default();
    esp_audio_simple_dec_register_default();
    media::register_provider(kPrefix, &g_provider);
}

bool natural_less(const std::string& a, const std::string& b)
{
    return sd_music::natural_less(a, b);
}

} // namespace detail

} // namespace stackchan::app::sd_music
