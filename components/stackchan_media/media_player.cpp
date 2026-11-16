// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "media_player.hpp"
#include "media_source.hpp"
#include "tier.hpp"
#include "worker.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

#include "audio_owner.hpp"
#include "reading.hpp"

namespace stackchan::app::media {

namespace {

constexpr const char* kTag = "media";

constexpr std::size_t kRingSamples = kMaxRate * 4; // 4 s of PCM in PSRAM at the top rate
constexpr std::size_t kMaxChunkSamples = kMaxRate / 10; // 100 ms per speaker buffer
constexpr std::size_t kMaxFrames = 64; // ~5 s at 12 fps; the stream runs up to ~4 s ahead
constexpr int kSpeakerChannel = 0;
constexpr std::uint32_t kProgressEveryMs = 30000;

struct Cue {
    std::uint32_t start, end;
    std::string text;
};
struct Frame {
    std::uint32_t pts;
    std::vector<std::uint8_t> jpg;
};

SharedState* g_state = nullptr;
Hooks g_hooks;
std::array<std::int16_t*, 3> g_seg{};

// ---- providers ------------------------------------------------------------------
struct Registered {
    std::string prefix;
    Provider* provider;
};
std::vector<Registered> g_providers; // set at init, read-only afterwards

Provider* provider_for(const std::string& ref)
{
    Provider* best = nullptr;
    std::size_t best_len = 0;
    for (const auto& r : g_providers) {
        if (ref.compare(0, r.prefix.size(), r.prefix) != 0) continue;
        if (best == nullptr || r.prefix.size() > best_len) {
            best = r.provider;
            best_len = r.prefix.size();
        }
    }
    return best;
}

// ---- shared state (g_mutex) --------------------------------------------------
std::mutex g_mutex;
std::vector<QueueItem> g_queue;
std::size_t g_index = 0;
std::int32_t g_start_ms = -1;
bool g_video = true;
bool g_session = false;   // a play() is in effect (until stop / end of queue)
bool g_paused = false;
bool g_paused_in_place = false; // paused with the item still open (a local file)
bool g_want_open = false; // the net task should (re)open the item
State g_st = State::Idle;
std::string g_title, g_artist, g_error;
Meta g_meta;
std::uint32_t g_duration = 0;
int g_vw = 0, g_vh = 0;
bool g_spoken = false;
bool g_readalong = false;
bool g_eof = false;
bool g_saw_video = false;  // this item has sent frames (stays set across pause/seek)
std::string g_open_ref;    // item the net task last opened
Provider* g_open_provider = nullptr; // its provider, while open

// PCM ring. g_ring_pts = pts of the sample at the read index (valid once set).
std::int16_t* g_ring = nullptr;
std::size_t g_rd = 0, g_count = 0;
std::uint32_t g_ring_pts = 0;
bool g_ring_pts_valid = false;

std::deque<Frame> g_frames;
std::deque<Cue> g_cues;
Cue g_last_cue{};      // the newest cue that has ended (current_subtitle's hold)
// Read-along books send a cue per word, a few seconds ahead: room for ~10
// words a second.
constexpr std::size_t kMaxCues = 64;
// The words already spoken (read-along Lines view), newest last.
std::deque<Cue> g_past;
constexpr std::size_t kMaxPast = 32;
// A book's chapters: starts, and the titles as one string (one PSRAM block
// rather than dozens of small internal-RAM ones) cut at g_ch_off.
std::vector<std::uint32_t> g_ch_start;
std::vector<std::uint16_t> g_ch_off; // size + 1 entries
std::string g_ch_text;

// Moves cues that have ended at `pos` from the queue into the past.
void retire_cues_locked(std::uint32_t pos)
{
    while (!g_cues.empty() && g_cues.front().end < pos) {
        g_last_cue = g_cues.front();
        g_past.push_back(std::move(g_cues.front()));
        g_cues.pop_front();
        while (g_past.size() > kMaxPast) g_past.pop_front();
    }
}

std::atomic<std::uint32_t> g_gen{0};
std::atomic<std::uint32_t> g_resumes{0}; // bumped by a resume from an in-place pause
std::atomic<std::uint32_t> g_rate{kMaxRate};
std::atomic<std::uint32_t> g_position{0};
std::atomic<int> g_volume{160};
std::atomic<bool> g_speaker_held{false}; // the audio task has the speaker (begun, audio_hold taken)
bool g_interrupted = false;              // paused by pause_for_interrupt(), not by the user
std::uint32_t g_frames_shown = 0, g_frames_dropped = 0; // g_mutex
std::uint32_t g_frames_overflow = 0;                      // g_mutex: dropped because the queue was full
Source g_source;                                          // g_mutex

std::uint32_t now_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

std::size_t chunk_samples(std::uint32_t rate)
{
    return std::clamp<std::size_t>(rate / 10, 1, kMaxChunkSamples);
}

// Loudness slices for the LED ring (current_level): written by the playback
// task, read by the LED task.
constexpr std::size_t kLevelSlots = 32;
std::array<std::atomic<float>, kLevelSlots> g_level{};
std::array<std::atomic<std::uint32_t>, kLevelSlots> g_level_at{};
std::size_t g_level_next = 0;

void note_levels(const std::int16_t* p, std::size_t n, std::uint32_t rate, std::uint32_t starts_at_ms)
{
    const std::size_t slice = std::max<std::size_t>(1, rate / 40); // 25 ms
    for (std::size_t off = 0; off < n; off += slice) {
        const std::size_t m = std::min(slice, n - off);
        std::uint64_t energy = 0;
        for (std::size_t i = 0; i < m; ++i) {
            const std::int32_t v = p[off + i];
            energy += static_cast<std::uint64_t>(v * v);
        }
        // RMS scaled so ordinary music peaks near 1.
        const float rms = std::sqrt(static_cast<float>(energy) / static_cast<float>(std::max<std::size_t>(1, m)));
        const std::size_t slot = g_level_next++ % kLevelSlots;
        g_level[slot].store(std::min(1.0f, rms / 9000.0f), std::memory_order_relaxed);
        g_level_at[slot].store(starts_at_ms + static_cast<std::uint32_t>(off * 1000 / rate), std::memory_order_relaxed);
    }
}

void flush_buffers_locked()
{
    g_rd = g_count = 0;
    g_ring_pts_valid = false;
    g_frames.clear();
    g_cues.clear();
    g_last_cue = {};
    g_past.clear();
    g_eof = false;
}

std::string current_ref_locked()
{
    return g_index < g_queue.size() ? g_queue[g_index].ref : std::string{};
}

void report_progress_locked(std::uint32_t pos, std::uint32_t dur)
{
    const std::string ref = current_ref_locked();
    if (ref.empty()) return;
    if (Provider* p = provider_for(ref)) p->progress(ref, pos, dur);
}

// ---- the sink a provider pushes into (media-net task) --------------------------

class EngineSink final : public Sink {
public:
    explicit EngineSink(std::uint32_t gen) : gen_(gen) {}

    bool alive() const override { return g_gen.load() == gen_; }
    bool got_audio() const { return got_audio_; }

    void info(const Info& in, std::uint32_t pts) override
    {
        std::lock_guard lock{g_mutex};
        if (!alive()) return;
        if (!in.title.empty()) g_title = in.title;
        g_artist = in.artist;
        g_meta = in.meta;
        g_duration = in.duration_ms;
        g_spoken = in.spoken;
        g_readalong = in.readalong;
        g_ch_start.clear();
        g_ch_off.clear();
        g_ch_text.clear();
        if (!in.chapters.empty()) {
            std::size_t total = 0;
            for (const auto& c : in.chapters) total += c.title.size();
            g_ch_text.reserve(std::max<std::size_t>(total, 300)); // > the 256 B always-internal limit
            g_ch_start.reserve(std::max<std::size_t>(in.chapters.size(), 80));
            g_ch_off.reserve(std::max<std::size_t>(in.chapters.size() + 1, 140));
            for (const auto& c : in.chapters) {
                if (g_ch_text.size() + c.title.size() > 60000) break;
                g_ch_start.push_back(c.start_ms);
                g_ch_off.push_back(static_cast<std::uint16_t>(g_ch_text.size()));
                g_ch_text += c.title;
            }
            g_ch_off.push_back(static_cast<std::uint16_t>(g_ch_text.size()));
        }
        g_vw = in.video_w;
        g_vh = in.video_h;
        g_rate = std::clamp<std::uint32_t>(in.rate, 8000, kMaxRate);
        g_position = pts;
        g_st = State::Buffering;
    }

    void audio(const std::int16_t* s, std::size_t n, std::uint32_t pts) override
    {
        got_audio_ = true;
        while (n > 0) {
            if (!alive()) return;
            {
                std::lock_guard lock{g_mutex};
                if (!g_ring_pts_valid && g_count == 0) {
                    g_ring_pts = pts;
                    g_ring_pts_valid = true;
                }
                const std::size_t k = std::min(kRingSamples - g_count, n);
                for (std::size_t i = 0; i < k; ++i) g_ring[(g_rd + g_count + i) % kRingSamples] = s[i];
                g_count += k;
                s += k;
                n -= k;
            }
            if (n > 0) vTaskDelay(pdMS_TO_TICKS(20)); // ring full: let the speaker catch up (backpressure)
        }
        if (now_ms() - last_report_ > kProgressEveryMs) {
            last_report_ = now_ms();
            std::lock_guard lock{g_mutex};
            if (alive() && !g_paused) report_progress_locked(g_position.load(), g_duration);
        }
    }

    void video(std::uint32_t pts, std::vector<std::uint8_t>&& jpg) override
    {
        std::lock_guard lock{g_mutex};
        if (!alive()) return;
        g_saw_video = true;
        if (g_frames.size() >= kMaxFrames) { // renderer is behind: drop
            g_frames.pop_front();
            ++g_frames_dropped;
            ++g_frames_overflow;
        }
        g_frames.push_back({pts, std::move(jpg)});
    }

    void subtitle(std::uint32_t start, std::uint32_t end, std::string text) override
    {
        std::lock_guard lock{g_mutex};
        if (!alive()) return;
        g_cues.push_back({start, end, std::move(text)});
        while (g_cues.size() > kMaxCues) g_cues.pop_front();
    }

private:
    std::uint32_t gen_;
    bool got_audio_ = false; // an end before any audio means it couldn't be played
    std::uint32_t last_report_ = now_ms();
};

// ---- network task: runs the providers ---------------------------------------------

void net_task(void*)
{
    for (;;) {
        std::string ref;
        std::int32_t start = -1;
        bool video = true;
        std::uint32_t gen;
        Provider* provider = nullptr;
        {
            std::lock_guard lock{g_mutex};
            if (g_session && g_want_open) {
                g_want_open = false;
                ref = current_ref_locked();
                if (ref != g_open_ref) g_saw_video = false;
                g_open_ref = ref;
                start = g_start_ms;
                video = g_video;
                g_title = g_queue[g_index].title;
                g_artist.clear();
                g_meta = {};
                g_duration = 0;
                g_error.clear();
                g_st = State::Connecting;
                flush_buffers_locked();
                provider = provider_for(ref);
                g_open_provider = provider;
                if (provider == nullptr) {
                    g_st = State::Error;
                    g_error = "Nothing can play this";
                    ref.clear();
                }
            }
            gen = g_gen.load();
        }
        if (ref.empty()) {
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }

        ESP_LOGI(kTag, "open %s @%ld", ref.c_str(), static_cast<long>(start));
        EngineSink sink{gen};
        std::string error;
        const End end = provider->play(ref, start, video, sink, error);

        if (end == End::Error) {
            ESP_LOGW(kTag, "can't play %s: %s", ref.c_str(), error.c_str());
            std::lock_guard lock{g_mutex};
            if (g_gen.load() == gen) {
                g_st = State::Error;
                g_error = error.empty() ? "Couldn't play this file" : error;
            }
            continue;
        }
        if (end != End::Eof) continue; // restarted (seek / pause / stop) or the link dropped
        {
            std::lock_guard lock{g_mutex};
            if (g_gen.load() != gen) continue;
            if (!sink.got_audio()) {
                // Don't race through the queue: every item would fail the
                // same way (it used to skip a whole season in a second).
                ESP_LOGW(kTag, "ended with no audio: stopping");
                g_st = State::Error;
                g_error = "Couldn't play this file";
                continue;
            }
            g_eof = true;
        }
        // Let the audio drain (an in-place pause just waits here), then move
        // on through the queue.
        for (;;) {
            if (g_gen.load() != gen) break;
            bool drained;
            {
                std::lock_guard lock{g_mutex};
                drained = g_count == 0 && !g_paused;
            }
            if (drained && M5.Speaker.isPlaying(kSpeakerChannel) == 0) break;
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        std::lock_guard lock{g_mutex};
        if (g_gen.load() != gen) continue;
        report_progress_locked(g_duration, g_duration);
        if (g_index + 1 < g_queue.size()) {
            ++g_index;
            g_start_ms = -1;
            g_want_open = true;
            g_gen.fetch_add(1);
        } else {
            ESP_LOGI(kTag, "queue finished");
            g_session = false;
            g_st = State::Idle;
            g_gen.fetch_add(1);
        }
    }
}

// ---- audio task --------------------------------------------------------------------

void audio_task(void*)
{
    bool owning = false;
    std::uint32_t seen_gen = UINT32_MAX;
    std::uint32_t seen_resumes = g_resumes.load();
    bool primed = false;
    std::size_t next_buf = 0;
    std::uint32_t end_pts = 0; // pts just past the last sample handed to the speaker
    // Smooth clock: re-anchored at every hand-off, then advanced with wall
    // time (capped at end_pts), so video isn't stepped in 100 ms jumps.
    std::uint32_t anchor_pts = 0;
    std::uint32_t anchor_ms = 0;
    int applied_volume = -1;
    wifi_ps_type_t saved_ps = WIFI_PS_MIN_MODEM;

    for (;;) {
        bool session, paused;
        {
            std::lock_guard lock{g_mutex};
            session = g_session;
            paused = g_paused;
        }
        // Paused counts as not playing: give the speaker (and the mic) back to
        // the conversation so the user can talk while it's paused.
        if (!session || paused) {
            if (owning) {
                M5.Speaker.stop();
                M5.Speaker.end();
                g_state->servo_masked.store(false);
                audio_owner::release(*g_state);
                esp_wifi_set_ps(saved_ps);
                owning = false;
                g_speaker_held = false;
                ESP_LOGI(kTag, "released speaker");
            }
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }
        if (!owning) {
            // Modem sleep adds latency that throttles a stream; stay awake
            // while playing.
            if (esp_wifi_get_ps(&saved_ps) != ESP_OK) saved_ps = WIFI_PS_MIN_MODEM;
            esp_wifi_set_ps(WIFI_PS_NONE);
            audio_owner::acquire(*g_state);
            M5.Speaker.begin();
            applied_volume = -1;
            g_state->servo_masked.store(true); // shared rail: keep the head still
            owning = true;
            g_speaker_held = true;
        }
        if (const int v = g_volume.load(); v != applied_volume) {
            M5.Speaker.setVolume(static_cast<std::uint8_t>(v));
            applied_volume = v;
        }
        const std::uint32_t gen = g_gen.load();
        const std::uint32_t resumes = g_resumes.load();
        if (gen != seen_gen || resumes != seen_resumes) {
            M5.Speaker.stop(kSpeakerChannel);
            seen_gen = gen;
            seen_resumes = resumes;
            primed = false;
            end_pts = g_position.load();
            anchor_pts = end_pts;
            anchor_ms = now_ms();
        }
        const std::uint32_t rate = g_rate.load();
        const std::size_t chunk = chunk_samples(rate);
        const std::size_t queued = M5.Speaker.isPlaying(kSpeakerChannel);
        bool fed = false;
        {
            std::lock_guard lock{g_mutex};
            if (!primed && (g_count >= static_cast<std::size_t>(rate / 2) || (g_eof && g_count > 0))) primed = true;
            if (primed && queued < 2 && (g_count >= chunk || (g_eof && g_count > 0))) {
                const std::size_t n = std::min(chunk, g_count);
                std::int16_t* dst = g_seg[next_buf];
                for (std::size_t i = 0; i < n; ++i) dst[i] = g_ring[(g_rd + i) % kRingSamples];
                // Loudness in 25 ms slices, stamped with when each will be
                // heard (after what's already queued), for the LED beat.
                note_levels(dst, n, rate, now_ms() + static_cast<std::uint32_t>(queued * 100));
                const std::uint32_t pts = g_ring_pts;
                g_rd = (g_rd + n) % kRingSamples;
                g_count -= n;
                g_ring_pts += static_cast<std::uint32_t>(n * 1000 / rate);
                M5.Speaker.playRaw(dst, n, rate, false, 1, kSpeakerChannel);
                next_buf = (next_buf + 1) % g_seg.size();
                end_pts = pts + static_cast<std::uint32_t>(n * 1000 / rate);
                g_st = State::Playing;
                fed = true;
            } else if (g_count == 0 && !g_eof && queued == 0 && g_st == State::Playing) {
                g_st = State::Buffering; // underrun
                primed = false;
            }
        }
        if (fed) {
            // Handed over but not yet heard: everything still queued.
            const std::uint32_t q_ms = static_cast<std::uint32_t>(M5.Speaker.isPlaying(kSpeakerChannel) * 100);
            const std::uint32_t pts_now = end_pts > q_ms ? end_pts - q_ms : 0;
            // Never step backwards: only move the anchor forward.
            const std::uint32_t est = anchor_pts + (now_ms() - anchor_ms);
            anchor_pts = std::max(pts_now, std::min(est, end_pts));
            anchor_ms = now_ms();
        }
        if (primed) {
            // Under the lock, and only for this item: a seek (restart_at_locked)
            // sets the position, and must not be overwritten by the old one.
            std::lock_guard lock{g_mutex};
            if (g_gen.load() == gen && g_resumes.load() == resumes) {
                g_position = std::min(end_pts, anchor_pts + (now_ms() - anchor_ms));
            }
        }
        if (!fed) vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void restart_at_locked(std::uint32_t ms)
{
    g_start_ms = static_cast<std::int32_t>(ms);
    g_position = ms;
    g_want_open = true;
    g_paused = false;
    g_paused_in_place = false;
    g_interrupted = false;
    g_gen.fetch_add(1);
}

void resume_locked()
{
    if (!g_paused_in_place) {
        restart_at_locked(g_position.load());
        return;
    }
    // The item is still open and the ring still full: carry on from the
    // ring's read point (what the speaker had queued was dropped).
    g_paused = false;
    g_paused_in_place = false;
    g_interrupted = false;
    if (g_ring_pts_valid) g_position = g_ring_pts;
    g_st = State::Buffering;
    g_resumes.fetch_add(1);
}

} // namespace

void register_provider(const char* prefix, Provider* provider)
{
    g_providers.push_back({prefix != nullptr ? prefix : "", provider});
}

void init(SharedState& state, const Hooks& hooks)
{
    g_state = &state;
    g_hooks = hooks;
    reading::load(); // the read-along page's saved look (an internal-RAM stack here)
    const auto& seg = app::speaker_buffers();
    for (std::size_t i = 0; i < g_seg.size(); ++i) {
        g_seg[i] = kConversationSegmentSamples >= kMaxChunkSamples && i < seg.size() ? seg[i] : nullptr;
        if (g_seg[i] == nullptr) {
            g_seg[i] = static_cast<std::int16_t*>(
                heap_caps_malloc(kMaxChunkSamples * sizeof(std::int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        }
    }
    g_ring = static_cast<std::int16_t*>(heap_caps_malloc(kRingSamples * sizeof(std::int16_t), MALLOC_CAP_SPIRAM));
    if (g_ring == nullptr || g_seg[0] == nullptr || g_seg[1] == nullptr || g_seg[2] == nullptr) {
        ESP_LOGE(kTag, "out of memory; media playback disabled");
        return;
    }
    // Decoding (an SD song) needs more stack than the old stream reader.
    xTaskCreatePinnedToCoreWithCaps(net_task, "media-net", 16384, nullptr, 4, nullptr, 0, MALLOC_CAP_SPIRAM);
    // Internal-RAM stack: the highest-priority audio feeder drives M5.Speaker
    // from internal-RAM buffers; PSRAM stacks here cost frames. Uses ~0.9 KB.
    xTaskCreatePinnedToCore(audio_task, "media-audio", 3072, nullptr, 6, nullptr, 1);
}

const Hooks& hooks()
{
    return g_hooks;
}

void set_source(std::string ref, std::string title)
{
    std::lock_guard lock{g_mutex};
    g_source = {std::move(ref), std::move(title)};
}

Source source()
{
    std::lock_guard lock{g_mutex};
    return g_source;
}

void play(std::vector<QueueItem> queue, std::size_t index, std::int32_t start_ms, bool video)
{
    if (queue.empty() || index >= queue.size() || g_ring == nullptr) return;
    std::lock_guard lock{g_mutex};
    if (g_session) report_progress_locked(g_position.load(), g_duration);
    g_queue = std::move(queue);
    g_source = {};
    g_index = index;
    g_start_ms = start_ms;
    g_video = video;
    g_session = true;
    g_paused = false;
    g_paused_in_place = false;
    g_interrupted = false;
    g_want_open = true;
    g_title = g_queue[index].title;
    g_st = State::Connecting;
    g_frames_shown = g_frames_dropped = 0;
    g_position = start_ms > 0 ? static_cast<std::uint32_t>(start_ms) : 0;
    g_gen.fetch_add(1);
}

void stop()
{
    std::lock_guard lock{g_mutex};
    if (!g_session) return;
    report_progress_locked(g_position.load(), g_duration);
    g_session = false;
    g_want_open = false;
    g_paused = false;
    g_paused_in_place = false;
    g_interrupted = false;
    g_st = State::Idle;
    flush_buffers_locked();
    g_gen.fetch_add(1);
}

void toggle_pause()
{
    std::lock_guard lock{g_mutex};
    if (!g_session) return;
    if (g_paused) {
        resume_locked();
        return;
    }
    if (g_st == State::Error) return;
    report_progress_locked(g_position.load(), g_duration);
    g_paused = true;
    g_st = State::Paused;
    if (g_open_provider != nullptr && g_open_provider->pause_in_place()) {
        // A local file: keep it open; the audio task lets the speaker go and
        // the provider waits on the full ring.
        g_paused_in_place = true;
        return;
    }
    // A stream: close it while paused (the hub stops ffmpeg); resume reopens here.
    g_paused_in_place = false;
    g_want_open = false;
    flush_buffers_locked();
    g_gen.fetch_add(1);
}

bool pause_for_interrupt()
{
    {
        std::lock_guard lock{g_mutex};
        if (!g_session || g_paused) return false;
    }
    toggle_pause();
    {
        std::lock_guard lock{g_mutex};
        g_interrupted = true;
    }
    // The audio task ends the speaker when it notices; wait so that doesn't
    // land on top of whoever starts it next.
    for (int waited = 0; g_speaker_held.load() && waited < 1000; waited += 10) vTaskDelay(pdMS_TO_TICKS(10));
    return true;
}

void resume_after_interrupt()
{
    std::lock_guard lock{g_mutex};
    if (!g_interrupted) return;
    g_interrupted = false;
    if (g_session && g_paused) resume_locked();
}

void pause_for_talk()
{
    if (pause_for_interrupt()) g_state->talk_paused.store(true);
}

void resume_after_talk()
{
    if (g_state->talk_paused.exchange(false)) resume_after_interrupt();
}

void seek_to(std::uint32_t ms)
{
    std::lock_guard lock{g_mutex};
    if (!g_session) return;
    if (g_duration > 0) ms = std::min(ms, g_duration > 3000 ? g_duration - 3000 : 0u);
    restart_at_locked(ms);
}

void seek_relative(std::int32_t delta_ms)
{
    const std::int64_t target = static_cast<std::int64_t>(g_position.load()) + delta_ms;
    seek_to(static_cast<std::uint32_t>(std::max<std::int64_t>(0, target)));
}

void next()
{
    std::lock_guard lock{g_mutex};
    if (!g_session || g_index + 1 >= g_queue.size()) return;
    report_progress_locked(g_position.load(), g_duration);
    ++g_index;
    g_start_ms = -1;
    g_want_open = true;
    g_paused = false;
    g_paused_in_place = false;
    g_interrupted = false;
    g_gen.fetch_add(1);
}

void previous()
{
    std::lock_guard lock{g_mutex};
    if (!g_session) return;
    // Like every music player: past the first few seconds, "previous" restarts.
    if (g_position.load() > 5000 || g_index == 0) {
        restart_at_locked(0);
        return;
    }
    --g_index;
    g_start_ms = 0;
    g_want_open = true;
    g_paused = false;
    g_paused_in_place = false;
    g_interrupted = false;
    g_gen.fetch_add(1);
}

float current_level()
{
    // The newest slice whose time has come.
    const std::uint32_t now = now_ms();
    float best = 0.0f;
    std::uint32_t best_at = 0;
    for (std::size_t i = 0; i < kLevelSlots; ++i) {
        const std::uint32_t at = g_level_at[i].load(std::memory_order_relaxed);
        if (at != 0 && static_cast<std::int32_t>(now - at) >= 0 && at >= best_at) {
            best_at = at;
            best = g_level[i].load(std::memory_order_relaxed);
        }
    }
    return now - best_at < 400 ? best : 0.0f; // nothing recent: silence
}

void set_volume(int v, bool show)
{
    g_volume = std::clamp(v, 0, 255);
    if (!show) return;
    // Show the level on the back LED ring: the screen may be off or minimised,
    // and a voice "louder" gets no other visual answer.
    if (g_state == nullptr) return;
    g_state->led_override_color.store(0x3C8CF0);
    g_state->led_override_brightness.store(120);
    g_state->led_override_meter.store(static_cast<std::int16_t>(g_volume.load()));
    g_state->led_override_until_ms.store(static_cast<std::uint32_t>(esp_timer_get_time() / 1000) + 1800);
}

int volume()
{
    return g_volume.load();
}

Status status()
{
    std::lock_guard lock{g_mutex};
    Status s;
    s.state = g_st;
    s.title = g_title;
    s.artist = g_artist;
    s.meta = g_meta;
    s.ref = current_ref_locked();
    s.error = g_error;
    s.video = g_video && (g_vw > 0 || g_saw_video);
    s.video_w = g_vw;
    s.video_h = g_vh;
    s.spoken = g_spoken;
    s.readalong = g_readalong;
    s.position_ms = g_position.load();
    s.duration_ms = g_duration;
    s.queue_index = g_index;
    s.queue_size = g_queue.size();
    s.frames_shown = g_frames_shown;
    s.frames_dropped = g_frames_dropped;
    s.frames_overflow = g_frames_overflow;
    s.frames_queued = static_cast<std::uint32_t>(g_frames.size());
    return s;
}

bool can_favorite()
{
    std::lock_guard lock{g_mutex};
    if (!g_session || g_queue.empty() || !g_meta.known) return false;
    const Provider* p = provider_for(current_ref_locked());
    return p != nullptr && p->can_favorite();
}

void set_favorite(bool on)
{
    std::string ref;
    Provider* p = nullptr;
    {
        std::lock_guard lock{g_mutex};
        if (!g_session || g_queue.empty() || !g_meta.known) return;
        ref = current_ref_locked();
        p = provider_for(ref);
        if (p == nullptr || !p->can_favorite()) return;
        g_meta.favorite = on; // shows at once
    }
    worker::submit([p, ref, on] {
        const bool now = p->favorite(ref, on);
        std::lock_guard lock{g_mutex};
        if (g_session && !g_queue.empty() && current_ref_locked() == ref) g_meta.favorite = now;
    });
}

bool active()
{
    std::lock_guard lock{g_mutex};
    return g_session;
}

bool playing()
{
    std::lock_guard lock{g_mutex};
    return g_session && g_st == State::Playing;
}

bool take_due_frame(std::vector<std::uint8_t>& jpg_out)
{
    const std::uint32_t pos = g_position.load();
    std::lock_guard lock{g_mutex};
    if (g_paused) return false;
    // The position starts at the stream's first pts, so the first frame shows
    // while the audio is still buffering.
    bool got = false;
    while (!g_frames.empty() && g_frames.front().pts <= pos) {
        if (got) ++g_frames_dropped; // skipped: a newer one is already due
        jpg_out.swap(g_frames.front().jpg);
        g_frames.pop_front();
        got = true;
    }
    if (got) ++g_frames_shown;
    return got;
}

const std::vector<std::uint8_t>* cover(const std::string& ref, int size, std::function<void()> ready)
{
    Provider* p = ref.empty() ? nullptr : provider_for(ref);
    return p != nullptr ? p->cover(ref, size, std::move(ready)) : nullptr;
}

const std::vector<std::uint8_t>* art(const std::string& ref, std::function<void()> ready)
{
    Provider* p = ref.empty() ? nullptr : provider_for(ref);
    return p != nullptr ? p->art(ref, std::move(ready)) : nullptr;
}

std::string current_subtitle(std::uint32_t hold_ms)
{
    const std::uint32_t pos = g_position.load();
    std::lock_guard lock{g_mutex};
    retire_cues_locked(pos);
    for (const auto& c : g_cues) {
        if (c.start <= pos && pos < c.end) return c.text;
        if (c.start > pos) break;
    }
    if (hold_ms > 0 && !g_last_cue.text.empty() && pos >= g_last_cue.end && pos - g_last_cue.end < hold_ms) {
        return g_last_cue.text;
    }
    return {};
}

std::vector<Word> spoken_words(std::uint32_t from_ms)
{
    const std::uint32_t pos = g_position.load();
    std::lock_guard lock{g_mutex};
    retire_cues_locked(pos);
    std::vector<Word> out;
    for (const auto& c : g_past) {
        if (c.start >= from_ms && c.start <= pos) out.push_back({c.start, c.text});
    }
    for (const auto& c : g_cues) {
        if (c.start > pos) break;
        if (c.start >= from_ms) out.push_back({c.start, c.text});
    }
    return out;
}

std::size_t chapter_count()
{
    std::lock_guard lock{g_mutex};
    return g_ch_start.size();
}

std::uint32_t chapter_start(std::size_t i)
{
    std::lock_guard lock{g_mutex};
    return i < g_ch_start.size() ? g_ch_start[i] : 0;
}

std::string chapter_title(std::size_t i)
{
    std::lock_guard lock{g_mutex};
    if (i >= g_ch_start.size()) return {};
    return g_ch_text.substr(g_ch_off[i], g_ch_off[i + 1] - g_ch_off[i]);
}

int chapter_at(std::uint32_t ms)
{
    std::lock_guard lock{g_mutex};
    int at = -1;
    for (std::size_t i = 0; i < g_ch_start.size() && g_ch_start[i] <= ms; ++i) at = static_cast<int>(i);
    return at;
}

} // namespace stackchan::app::media
