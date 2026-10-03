// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "conversation_task.hpp"
#include "head.hpp"
#include "life.hpp"
#include "task_util.hpp"

#include <freertos/semphr.h>

#include "tools.hpp"
#include "worker.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include <M5Unified.h>
#include <cJSON.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "avatar/expression.hpp"
#include "board/si12t_touch.hpp"
#include "conversation/metrics.hpp"
#include "conversation/gemini_live_client.hpp"
#include "utf8.hpp"
#include "wifi_sta.hpp"

#include <jtts/jtts.hpp>

namespace stackchan::app {

namespace {

namespace conv = stackchan::conversation;

constexpr const char* kTag = "conv-task";

// Gemini Live uses PCM16 @ 16 kHz uplink, PCM16 @ 24 kHz downlink.
constexpr std::size_t kMaxMicChunkSamples = 640; // worst case: 40 ms @ 16 kHz
constexpr std::uint32_t kEnvelopeStepMs = 16;

// Playback ring: M5.Speaker.playRaw references the buffer (no copy) and its
// resampler reads it sample-by-sample. If that buffer is in PSRAM it contends
// with the render task's 30 fps sprite traffic and the I2S DMA underruns
// (choppy playback). So the reply is accumulated in PSRAM but played back in
// segments copied into this small internal-RAM ring — the speaker only ever
// reads from fast SRAM. 3 buffers: M5.Speaker holds 2, we always have 1 free.
// The sizes live in conversation_task.hpp so app_main can pre-allocate the
// ring at boot — see ConversationTaskArgs::seg_buf.
constexpr std::size_t kSegmentSamples = kConversationSegmentSamples;
constexpr std::size_t kSegmentBuffers = kConversationSegmentBuffers;
constexpr int kSpeakerChannel = 0;

// Streaming playback: start speaking once this many ms of reply audio has
// been buffered, rather than waiting for the whole reply. Jitter margin
// against network hiccups. Scaled to actual speaker_sample_rate_ at use.
constexpr std::uint32_t kJitterBufferMs = 300;

// Mic / speaker I2S handoff settle time (matches the existing audio code).
constexpr TickType_t kI2sSettle = pdMS_TO_TICKS(20);

// Recover from a stuck "Thinking" (no audio, no tool follow-up) after this long.
constexpr std::uint32_t kThinkingTimeoutMs = 15000;
// Listen gate (SharedState::listen_*): a pat opens the mic this long; after a
// reply it stays open this long for a follow-up. Speech keeps it open.
constexpr std::uint32_t kListenWindowMs = 8000;
constexpr std::uint32_t kFollowUpWindowMs = 8000;
// Talking holds the window open, but only up to this long after it opened
// (a TV left on shouldn't keep the mic open forever).
constexpr std::uint32_t kListenMaxMs = 30000;
constexpr std::uint32_t kListenGlowColor = 0x50DC78; // the HUD's LISTENING green

// Local half-duplex state machine. Distinct from conv::ConversationState
// (which tracks the protocol) because we hold "Speaking" until the speaker
// has physically drained, independent of when response.done arrives.
enum class Local : std::uint8_t {
    Init,       // waiting for the session to reach Listening
    Listening,  // mic streaming up
    Thinking,   // speech_stopped seen; accumulating the reply
    Paused,     // I2S handed to an app via audio_hold
    Speaking,   // playing the reply through the speaker
};

const char* kInstructions =
    "You are Stack-chan, a small friendly desktop robot running on an M5Stack CoreS3. "
    "You speak in a cheerful, upbeat tone and keep your replies short. "
    "You can change your facial expression and head pose using the set_expression and set_head_pose tools — use them to match your mood. "
    "You can also make robot sound effects using the speak_katakoto tool (hiragana/katakana only, e.g. \"ぴこーん\"). "
    "Always reply in English unless the user asks you to switch language.";

conv::ToolDefinition make_set_expression_tool()
{
    return conv::ToolDefinition{
        .name = "set_expression",
        .description = "Change Stack-chan's facial expression. Use this to show emotions.",
        .parameters_json =
            R"({"type":"object","properties":{"expression":{"type":"string",)"
            R"("enum":["neutral","happy","sad","angry","doubt","sleepy"]}},"required":["expression"]})",
    };
}

conv::ToolDefinition make_set_head_pose_tool()
{
    return conv::ToolDefinition{
        .name = "set_head_pose",
        .description = "Move Stack-chan's head. yaw_deg turns it: positive toward your own right, about -60 to 60. "
                       "pitch_deg tilts it: 0 is level looking ahead, positive looks up, about 0 to 60; "
                       "you can't look below level.",
        .parameters_json =
            R"({"type":"object","properties":{)"
            R"("yaw_deg":{"type":"number"},"pitch_deg":{"type":"number"}},"required":["yaw_deg","pitch_deg"]})",
    };
}

conv::ToolDefinition make_speak_katakoto_tool()
{
    return conv::ToolDefinition{
        .name = "speak_katakoto",
        .description =
            "Speak a short phrase in robot beep-voice using the onboard synth. "
            "kana must be hiragana/katakana only (no kanji); use long vowel 'ー', double consonant 'っ', and spaces. "
            "Examples: \"ぴこーん\" / \"はろー\" / \"おけー\".",
        .parameters_json =
            R"({"type":"object","properties":{)"
            R"("kana":{"type":"string","maxLength":48}},"required":["kana"]})",
    };
}

std::optional<avatar::Expression> parse_expression(const char* name)
{
    if (name == nullptr) {
        return std::nullopt;
    }
    if (std::strcmp(name, "neutral") == 0) return avatar::Expression::Neutral;
    if (std::strcmp(name, "happy") == 0) return avatar::Expression::Happy;
    if (std::strcmp(name, "sad") == 0) return avatar::Expression::Sad;
    if (std::strcmp(name, "angry") == 0) return avatar::Expression::Angry;
    if (std::strcmp(name, "doubt") == 0) return avatar::Expression::Doubt;
    if (std::strcmp(name, "sleepy") == 0) return avatar::Expression::Sleepy;
    return std::nullopt;
}

// Map XiaoZhi's affective `llm.emotion` vocabulary onto our 6 avatar
// expressions. XiaoZhi emits a richer set (happy/laughing/funny/loving/…),
// so several names collapse onto each face. Unknown names yield nullopt and
// are ignored by the caller, leaving the current expression untouched.
std::optional<avatar::Expression> parse_emotion(const char* name)
{
    if (name == nullptr) {
        return std::nullopt;
    }
    // Direct hits on our own vocabulary first.
    if (auto e = parse_expression(name)) {
        return e;
    }
    if (std::strcmp(name, "laughing") == 0 || std::strcmp(name, "funny") == 0 ||
        std::strcmp(name, "loving") == 0 || std::strcmp(name, "delicious") == 0 ||
        std::strcmp(name, "kissy") == 0 || std::strcmp(name, "winking") == 0 ||
        std::strcmp(name, "silly") == 0) {
        return avatar::Expression::Happy;
    }
    if (std::strcmp(name, "crying") == 0) {
        return avatar::Expression::Sad;
    }
    if (std::strcmp(name, "shocked") == 0) {
        return avatar::Expression::Angry;
    }
    if (std::strcmp(name, "surprised") == 0 || std::strcmp(name, "thinking") == 0 ||
        std::strcmp(name, "confused") == 0 || std::strcmp(name, "embarrassed") == 0) {
        return avatar::Expression::Doubt;
    }
    if (std::strcmp(name, "relaxed") == 0 || std::strcmp(name, "cool") == 0 ||
        std::strcmp(name, "confident") == 0) {
        return avatar::Expression::Neutral;
    }
    return std::nullopt;
}

std::uint32_t now_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

std::int64_t now_us()
{
    return esp_timer_get_time();
}

// Owns the conversation; one instance per task.
class Coordinator {
public:
    Coordinator(SharedState& state, const char* api_key,
                board::Si12tTouch* touch,
                const char* system_prompt, const char* extra_headers,
                const char* voice,
                const std::array<std::int16_t*, kSegmentBuffers>& seg_buf)
        : state_{state}, api_key_{api_key != nullptr ? api_key : ""},
          touch_{touch},
          system_prompt_{system_prompt != nullptr ? system_prompt : ""},
          extra_headers_{extra_headers != nullptr ? extra_headers : ""},
          voice_{voice != nullptr ? voice : ""},
          seg_buf_{seg_buf}
    {
        // Gemini Live: 16 kHz uplink, 24 kHz downlink.
        mic_sample_rate_ = 16000;
        speaker_sample_rate_ = 24000;
        mic_chunk_samples_ = mic_sample_rate_ * 40 / 1000;        // 40 ms per chunk
        jitter_buffer_samples_ = speaker_sample_rate_ * kJitterBufferMs / 1000u;
    }

    void run()
    {
        if (api_key_.empty()) {
            ESP_LOGW(kTag, "Gemini API key empty — conversation disabled");
            vTaskDeleteWithCaps(nullptr);
            return;
        }

        ESP_LOGI(kTag, "waiting for Wi-Fi...");
        state_.conversation_status.store(ConvStatus::WaitingWifi, std::memory_order_relaxed);
        while (!wifi_is_connected()) {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        ESP_LOGI(kTag, "Wi-Fi up, starting Gemini Live conversation");

        event_queue_ = xQueueCreate(32, sizeof(conv::ConversationEvent*));
        // Off at boot: stay quiet (no demo babble) until switched on.
        if (!state_.voice_enabled.load(std::memory_order_relaxed)) {
            mark_dormant();
            wait_for_voice_on();
        }
        mic_buf_[0].resize(mic_chunk_samples_);
        mic_buf_[1].resize(mic_chunk_samples_);

        // Segment ring must live in internal RAM (see kSegmentSamples comment).
        // Allocation now happens in app_main during the boot-time
        // low-fragmentation window — see ConversationTaskArgs::seg_buf. If
        // app_main couldn't reserve them (extremely tight internal RAM at
        // boot), we get nullptr entries here and disable the task instead
        // of trying to alloc late and failing harder.
        for (auto* buf : seg_buf_) {
            if (buf == nullptr) {
                ESP_LOGE(kTag,
                         "seg_buf not provided by app_main — conversation disabled "
                         "(boot-time internal-RAM reservation failed)");
                state_.conversation_status.store(ConvStatus::Error, std::memory_order_relaxed);
                vTaskDeleteWithCaps(nullptr);
                return;
            }
        }

        client_ = std::make_unique<conv::GeminiLiveClient>(api_key_);
        client_->set_event_callback([this](const conv::ConversationEvent& ev) { enqueue_event(ev); });

        if (!connect()) {
            ESP_LOGE(kTag, "initial connect failed; conversation disabled");
            state_.conversation_status.store(ConvStatus::Error, std::memory_order_relaxed);
            vTaskDeleteWithCaps(nullptr);
            return;
        }

        for (;;) {
            if (!state_.voice_enabled.load(std::memory_order_relaxed)) {
                go_dormant();
                continue;
            }
            drain_events();
            service_state();
        }
    }

private:
    // ---- AI voice switch ---------------------------------------------------

    // Hang up, free the I2S bus and report Disabled, then block until the
    // switch is back on and reconnect.
    void go_dormant()
    {
        ESP_LOGI(kTag, "AI voice off: closing the session");
        // Paused = an app already owns the I2S bus.
        if (local_ != Local::Paused) {
            if (local_ == Local::Speaking) M5.Speaker.stop();
            M5.Mic.end();
            M5.Speaker.end();
            vTaskDelay(kI2sSettle);
        }
        pending_chunks_.clear();
        assistant_pcm_.clear();
        assistant_text_.clear();
        audio_complete_ = false;
        tool_pending_ = false;
        client_->stop();
        // Switching the AI off and on is a fresh start: don't resume the old
        // context (it kept answering from stale tool results, e.g. "weather
        // location not set" after the location was set).
        client_->forget_session();
        mark_dormant();
        wait_for_voice_on();
        flush_events();
        if (!connect()) {
            ESP_LOGE(kTag, "reconnect after AI voice on failed");
            recover_after_error();
        }
    }

    void mark_dormant()
    {
        set_local(Local::Paused); // mic/speaker released, head free
        state_.mouth_open.store(0.0f, std::memory_order_relaxed);
        state_.conversation_idle.store(true, std::memory_order_relaxed);
        // Keeps demo_loop's self-contained babble demo off: voice off means quiet.
        state_.conversation_active.store(true, std::memory_order_relaxed);
        state_.conversation_status.store(ConvStatus::Disabled, std::memory_order_relaxed);
    }

    void wait_for_voice_on()
    {
        while (!state_.voice_enabled.load(std::memory_order_relaxed)) vTaskDelay(pdMS_TO_TICKS(300));
        ESP_LOGI(kTag, "AI voice on: connecting");
    }

    // ---- event bridge: WS task -> this task --------------------------------

    void enqueue_event(const conv::ConversationEvent& ev)
    {
        auto* copy = new conv::ConversationEvent(ev);
        if (xQueueSend(event_queue_, &copy, 0) != pdTRUE) {
            ESP_LOGW(kTag, "event queue full, dropping %d", static_cast<int>(ev.type));
            delete copy;
        }
    }

    void drain_events()
    {
        conv::ConversationEvent* ev = nullptr;
        while (xQueueReceive(event_queue_, &ev, 0) == pdTRUE) {
            handle_event(*ev);
            delete ev;
        }
    }

    // Discard whatever's in the event queue without handling. Used by the
    // recovery path to drop stale events emitted by the WebSocket client we
    // just shut down — otherwise the freshly-connected new client gets
    // immediately knocked over by a left-over DISCONNECTED from the old one.
    void flush_events()
    {
        conv::ConversationEvent* ev = nullptr;
        std::size_t dropped = 0;
        while (xQueueReceive(event_queue_, &ev, 0) == pdTRUE) {
            delete ev;
            ++dropped;
        }
        if (dropped > 0) {
            ESP_LOGD(kTag, "flushed %u stale events", static_cast<unsigned>(dropped));
        }
    }

    // ---- session lifecycle -------------------------------------------------

    bool connect()
    {
        conv::ConversationConfig cfg{};
        // User-set system prompt (over Wi-Fi) wins; empty falls back to the
        // firmware's built-in persona.
        cfg.instructions = system_prompt_.empty() ? kInstructions : system_prompt_;
        cfg.instructions += tools::instructions();
        // Extra HTTP headers (e.g. Cloudflare Access token) for the WS upgrade.
        cfg.extra_headers = extra_headers_;
        cfg.model = CONFIG_STACKCHAN_GEMINI_MODEL;
        cfg.voice = voice_.empty() ? CONFIG_STACKCHAN_GEMINI_VOICE : voice_;
        cfg.input_sample_rate_hz = mic_sample_rate_;
        cfg.output_sample_rate_hz = speaker_sample_rate_;
        cfg.tools.push_back(make_set_expression_tool());
        cfg.tools.push_back(make_set_head_pose_tool());
        cfg.tools.push_back(make_speak_katakoto_tool());
        for (auto& t : tools::definitions()) cfg.tools.push_back(std::move(t));
        cfg.enable_google_search = state_.web_search.load(std::memory_order_relaxed);
        config_ = cfg;

        set_local(Local::Init);
        auto r = client_->start(config_);
        if (!r) {
            ESP_LOGE(kTag, "client start failed: %d", static_cast<int>(r.error()));
            return false;
        }
        return true;
    }

    void recover_after_error()
    {
        ESP_LOGW(kTag, "recovering conversation session");
        note("reconnecting");
        state_.conversation_status.store(ConvStatus::Reconnecting, std::memory_order_relaxed);
        state_.conversation_reconnects.fetch_add(1, std::memory_order_relaxed);
        if (local_ == Local::Speaking) {
            M5.Speaker.end();
            vTaskDelay(kI2sSettle);
        }
        state_.mouth_open.store(0.0f, std::memory_order_relaxed);
        client_->stop();
        // The shutdown fires WEBSOCKET_EVENT_DISCONNECTED (and sometimes a
        // trailing ERROR) which the trampoline turns into transport-error
        // events. We sit out the WS task's teardown, then flush the queue —
        // otherwise the next drain_events() picks up that disconnect and
        // treats it as a fresh failure of the new client, looping us back
        // into recovery.
        //
        // Wait until internal RAM has recovered before reconnecting. The
        // failure mode this catches: TLS handshake on a fresh WS allocates
        // a DMA descriptor for esp-aes; if we restart too fast after a
        // failed session the previous session's TLS state is still being
        // freed in the background, internal heap is fragmented, and the
        // alloc fails ("esp-aes: Failed to allocate memory" / SSL write
        // error).
        //
        // The metric that matters is the largest free *DMA-capable* block,
        // NOT MALLOC_CAP_INTERNAL: esp-aes allocates its DMA descriptor /
        // bounce buffer from MALLOC_CAP_DMA, a subset of internal SRAM.
        // We were gating on INTERNAL (which showed 26 KiB) while the DMA
        // pool was actually starved — so the gate "passed" and the AES
        // alloc still failed, looping forever.
        constexpr std::size_t kMinDmaLargestB = 16 * 1024;
        constexpr std::uint32_t kBackoffStepMs = 500;
        constexpr int kMaxBackoffSteps = 20; // 10 s cap
        for (int i = 0; i < kMaxBackoffSteps; ++i) {
            vTaskDelay(pdMS_TO_TICKS(kBackoffStepMs));
            const std::size_t dma_largest = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
            if (i == 0 || (i % 4) == 3) {
                ESP_LOGI(kTag,
                         "recover wait: INT free=%u largest=%u DMA-largest=%u  PSRAM free=%u",
                         static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                         static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
                         static_cast<unsigned>(dma_largest),
                         static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
            }
            if (dma_largest >= kMinDmaLargestB && i >= 3) break; // min 2 s settle
        }
        // Out of API quota: every attempt is another rejected session, so back
        // off hard (1, 2, 5, 10, then 15 min) and say so on the face.
        if (quota_hit_) {
            static const std::uint32_t kQuotaBackoffMin[] = {1, 2, 5, 10, 15};
            const std::uint32_t mins = kQuotaBackoffMin[std::min<std::size_t>(quota_strikes_, 4)];
            ++quota_strikes_;
            ESP_LOGW(kTag, "Gemini quota exhausted; retrying in %u min", static_cast<unsigned>(mins));
            state_.set_balloon_text("Gemini quota used up - retrying in " + std::to_string(mins) + " min", 8000);
            state_.conversation_status.store(ConvStatus::Error, std::memory_order_relaxed);
            vTaskDelay(pdMS_TO_TICKS(mins * 60 * 1000));
            quota_hit_ = false;
        }
        // Media owns the speaker (mic is off anyway): don't burn sessions
        // reconnecting in the background of a movie — wait until it stops
        // or is paused.
        if (state_.audio_hold.load(std::memory_order_relaxed) > 0) {
            ESP_LOGI(kTag, "media playing; reconnecting once it stops");
            while (state_.audio_hold.load(std::memory_order_relaxed) > 0) vTaskDelay(pdMS_TO_TICKS(500));
        }
        flush_events();
        assistant_pcm_.clear();
        assistant_text_.clear();
        if (!connect()) {
            ESP_LOGE(kTag, "reconnect failed; retrying in 5 s");
            state_.conversation_status.store(ConvStatus::Error, std::memory_order_relaxed);
            vTaskDelay(pdMS_TO_TICKS(5000));
            flush_events();
            connect();
        }
    }

    // ---- per-state servicing ----------------------------------------------

    // Single point of truth for the local state — also publishes "idle" so
    // demo_loop knows when it may run its idle behaviours (head poses,
    // nadenade) without fighting an in-progress reply.
    void set_local(Local s)
    {
        local_ = s;
        state_.conversation_idle.store(s == Local::Listening, std::memory_order_relaxed);
        state_.audio_released.store(s == Local::Paused, std::memory_order_relaxed);
        // Mask servo motion for the entire reply playback (Speaking). Deriving
        // it from the state — rather than the speaker's isPlaying() — keeps the
        // head still across the brief silences between streamed reply segments,
        // which is exactly where the servo was twitching and cutting the audio.
        state_.servo_masked.store(s == Local::Speaking, std::memory_order_relaxed);
        ConvStatus cs = ConvStatus::Connecting;
        switch (s) {
        case Local::Init: cs = ConvStatus::Connecting; break;
        case Local::Listening: cs = listen_status(); break;
        case Local::Thinking: cs = ConvStatus::Thinking; break;
        case Local::Speaking: cs = ConvStatus::Speaking; break;
        // The session is still up, just not listening — no status of its own.
        case Local::Paused: cs = listen_status(); break;
        }
        state_.conversation_status.store(cs, std::memory_order_relaxed);
    }

    void service_state()
    {
        // An app wants the speaker: drop whatever
        // turn is in flight and hand over the I2S bus. Init is left alone —
        // enter_listening() checks the hold when the session comes up.
        if (state_.audio_hold.load(std::memory_order_relaxed) > 0 &&
            local_ != Local::Paused && local_ != Local::Init) {
            if (local_ == Local::Speaking) {
                M5.Speaker.stop();
                (void)client_->cancel_response();
            }
            enter_paused();
            return;
        }
        switch (local_) {
        case Local::Init:
            vTaskDelay(pdMS_TO_TICKS(20));
            break;
        case Local::Listening:
            // A typed prompt (NFC "say" card): send it as a user turn; the
            // reply then flows exactly like an answer to speech.
            if (std::string p = state_.take_prompt(); !p.empty()) {
                ESP_LOGI(kTag, "text prompt: %s", p.c_str());
                note("typed: " + p);
                if (client_->send_text(p)) {
                    set_local(Local::Thinking);
                    thinking_since_ms_ = now_ms();
                }
                break;
            }
            // Open the window before clearing the request, so demo_loop never
            // sees neither (it would resume the music a pat just paused).
            if (state_.listen_request.load(std::memory_order_relaxed)) {
                on_listen_request();
                state_.listen_request.store(false, std::memory_order_relaxed);
            }
            service_listen_gate();
            service_mic();
            break;
        case Local::Thinking:
            if (now_ms() - thinking_since_ms_ > kThinkingTimeoutMs) {
                ESP_LOGW(kTag, "thinking timed out, returning to listening");
                note("thinking timed out");
                enter_listening();
            } else {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
            break;
        case Local::Speaking:
            service_playback();
            break;
        case Local::Paused:
            if (state_.audio_hold.load(std::memory_order_relaxed) == 0) {
                ESP_LOGI(kTag, "audio hold released, resuming conversation");
                note("media let go");
                enter_listening();
            } else {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            break;
        }
    }

    // Stream the reply out through the internal-RAM segment ring. assistant_pcm_
    // may still be growing (streaming playback) — feed M5.Speaker while it has
    // a free slot (2-deep queue) and unplayed samples exist. Copying a segment
    // is a fast bulk memcpy, unlike the speaker's sample-by-sample resampler
    // read. Non-blocking so mouth-sync and barge-in polling keep ticking.
    void service_playback()
    {
        // Barge-in. Two triggers, both stop the reply and return to listening
        // (the mic is physically off while speaking, so these are the only ways
        // to interrupt on the half-duplex CoreS3 hardware):
        //  - an LCD screen tap (set by demo_loop) — the intended interrupt now
        //    that voice input is paused for the whole assistant turn;
        //  - a firm touch on the head sensor (legacy). firmly_touched() guards
        //    against stray Level-1 RFI blips that would clobber every reply.
        if (state_.barge_in_request.exchange(false, std::memory_order_relaxed) ||
            (touch_ != nullptr && touch_->read().firmly_touched())) {
            barge_in();
            return;
        }

        // Sample buffer-occupancy + speaker queue depth once per service tick,
        // before any topup decisions. spk_queue=2 = healthy steady, 0 = under-
        // run risk; pcm_lag = unplayed samples already in assistant_pcm_.
        spk_queue_.record(static_cast<float>(M5.Speaker.isPlaying(kSpeakerChannel)));
        pcm_lag_samples_.record(static_cast<float>(assistant_pcm_.size() - seg_pos_));

        if (seg_pos_ < assistant_pcm_.size()) M5.Speaker.setVolume(state_.voice_volume.load(std::memory_order_relaxed));
        while (seg_pos_ < assistant_pcm_.size() &&
               M5.Speaker.isPlaying(kSpeakerChannel) < kSegmentBuffers - 1) {
            const std::size_t n = std::min(kSegmentSamples, assistant_pcm_.size() - seg_pos_);
            std::memcpy(seg_buf_[seg_next_], assistant_pcm_.data() + seg_pos_, n * sizeof(std::int16_t));
            M5.Speaker.playRaw(seg_buf_[seg_next_], n, speaker_sample_rate_, /*stereo=*/false,
                               /*repeat=*/1, kSpeakerChannel, /*stop_current_sound=*/false);
            seg_pos_ += n;
            seg_next_ = (seg_next_ + 1) % kSegmentBuffers;
            // Account for every chunk whose tail is now queued. A single
            // playRaw can flush multiple chunks if they arrived faster than
            // service_playback could drain them, hence the while-loop here.
            while (!pending_chunks_.empty() &&
                   pending_chunks_.front().end_sample_offset <= seg_pos_) {
                recv_to_queued_ms_.record(
                    static_cast<float>(now_us() - pending_chunks_.front().recv_us) / 1000.0f);
                pending_chunks_.pop_front();
            }
        }

        update_mouth();

        // Done only once every chunk has arrived, every sample has been queued,
        // and the speaker has physically drained.
        if (audio_complete_ && seg_pos_ >= assistant_pcm_.size() &&
            M5.Speaker.isPlaying(kSpeakerChannel) == 0) {
            finish_speaking();
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    void barge_in()
    {
        ESP_LOGI(kTag, "barge-in: user touched the head, interrupting reply");
        note("barge-in");
        M5.Speaker.stop();
        (void)client_->cancel_response();
        state_.set_balloon_text("Yes?", /*hold_ms=*/1500);
        log_playback_metrics();
        enter_listening();
    }

    // Energy gate: true when this buffer (or the hang-over window after the
    // last loud one) should be sent upstream. The 2 s hang-over keeps sending
    // through pauses and trailing silence so the server's VAD can close the
    // speech segment normally; only sustained silence stops the TX.
    bool mic_gate_should_send(const std::int16_t* p, std::size_t n)
    {
        constexpr std::uint32_t kThreshold = 80;    // mean |amplitude|, PCM16
        constexpr std::uint32_t kHangoverMs = 2000;
        std::uint32_t acc = 0;
        for (std::size_t i = 0; i < n; ++i) {
            acc += static_cast<std::uint32_t>(p[i] < 0 ? -p[i] : p[i]);
        }
        const std::uint32_t mean = (n != 0) ? acc / static_cast<std::uint32_t>(n) : 0;
        const std::uint32_t t = now_ms();
        // For the LED ring's "hearing you" reaction.
        state_.mic_level.store(std::min(1.0f, static_cast<float>(mean) / 1500.0f), std::memory_order_relaxed);
        state_.mic_level_ms.store(t, std::memory_order_relaxed);
        // A voice clearly above the room (~80 on room noise): someone's about.
        if (mean >= 400) life::note(life::Event::Voice);
        // Room noise floor: follows quiet quickly, loud slowly. Room noise
        // alone sits around 70-150, well over kThreshold, so holding a listen
        // window open takes a voice clearly above the floor.
        const float m = static_cast<float>(mean);
        noise_floor_ += (m < noise_floor_ ? 0.1f : 0.005f) * (m - noise_floor_);
        if (m >= std::max(250.0f, noise_floor_ * 2.5f) && listen_open(t)) {
            extend_listen(std::min(t + kHangoverMs, listen_cap_ms_), /*speech=*/true);
        }
        if (mean >= kThreshold) {
            mic_gate_open_until_ms_ = t + kHangoverMs;
            return true;
        }
        return t < mic_gate_open_until_ms_;
    }

    // Double-buffered mic streaming. M5.Mic keeps a 2-deep queue; when one
    // slot frees, push that chunk upstream (unless gated as silence) and
    // re-queue it.
    void service_mic()
    {
        if (M5.Mic.isRecording() < 2) {
            const auto& buf = mic_buf_[mic_read_];
            // Closed listen gate: keep recording (the level still feeds the
            // LED ring and life), but nothing leaves the device.
            if (mic_gate_should_send(buf.data(), buf.size()) && listen_open(now_ms())) {
                (void)client_->push_audio(std::span<const std::int16_t>{buf.data(), buf.size()});
                state_.mic_chunks_sent.fetch_add(1, std::memory_order_relaxed);
            }
            M5.Mic.record(mic_buf_[mic_read_].data(), mic_buf_[mic_read_].size(), mic_sample_rate_, /*stereo=*/false);
            mic_read_ ^= 1;
        } else {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }

    void enter_listening()
    {
        M5.Speaker.end();
        vTaskDelay(kI2sSettle);
        state_.mouth_open.store(0.0f, std::memory_order_relaxed);
        // Safety net: log_playback_metrics already cleared these on
        // finish_speaking / barge_in, but recover_after_error skips that
        // path. Clear here so a stale pending entry from a half-finished
        // turn doesn't corrupt the next turn's recv_to_queued_ms.
        pending_chunks_.clear();
        assistant_pcm_.clear();
        // Reserve ahead so the streaming-playback inserts don't keep
        // reallocating the PSRAM buffer as the reply grows.
        assistant_pcm_.reserve(speaker_sample_rate_ * 20); // ~20 s headroom
        assistant_text_.clear();
        audio_complete_ = false;
        // Drop any barge-in tap that arrived during the just-finished turn so it
        // can't immediately re-trigger now that we're listening again.
        state_.barge_in_request.store(false, std::memory_order_relaxed);
        // The answer that announced it has been spoken: now start the
        // playback / open the screen the tool asked for.
        if (pending_after_reply_) {
            auto action = std::move(pending_after_reply_);
            pending_after_reply_ = nullptr;
            action();
        }
        // Back from a turn (answer, barge-in, timeout): listen a little longer
        // for a follow-up. A pat that came in during the turn is covered by it.
        // Not when a pat paused the media to talk: it resumes right away.
        if (local_ == Local::Thinking || local_ == Local::Speaking) {
            state_.listen_request.store(false, std::memory_order_relaxed);
            if (state_.talk_paused.load(std::memory_order_relaxed)) {
                state_.listen_until_ms.store(0, std::memory_order_relaxed);
            } else {
                extend_listen(now_ms() + kFollowUpWindowMs);
            }
        }
        if (state_.audio_hold.load(std::memory_order_relaxed) > 0) {
            enter_paused();
            return;
        }
        // Prime the 2-deep mic queue.
        M5.Mic.record(mic_buf_[0].data(), mic_buf_[0].size(), mic_sample_rate_, /*stereo=*/false);
        M5.Mic.record(mic_buf_[1].data(), mic_buf_[1].size(), mic_sample_rate_, /*stereo=*/false);
        mic_read_ = 0;
        set_local(Local::Listening);
    }

    void note(std::string_view text) { state_.conv_note(text, now_ms()); }

    // ---- listen gate ---------------------------------------------------------

    bool listen_open(std::uint32_t t) const
    {
        if (state_.listen_always.load(std::memory_order_relaxed)) return true;
        const std::uint32_t until = state_.listen_until_ms.load(std::memory_order_relaxed);
        return static_cast<std::int32_t>(until - t) > 0;
    }

    // A pat or a finished reply (re)starts the window and its cap; speech
    // only extends it up to the cap.
    void extend_listen(std::uint32_t until, bool speech = false)
    {
        if (!speech) listen_cap_ms_ = until - kListenWindowMs + kListenMaxMs;
        const std::uint32_t cur = state_.listen_until_ms.load(std::memory_order_relaxed);
        if (static_cast<std::int32_t>(until - cur) > 0) {
            state_.listen_until_ms.store(until, std::memory_order_relaxed);
        }
    }

    ConvStatus listen_status() const
    {
        return listen_open(now_ms()) ? ConvStatus::Listening : ConvStatus::Standby;
    }

    // Once per Listening tick: publish Listening / Standby as the window opens
    // and closes, and keep the LED ring's listening glow up while it's open.
    void service_listen_gate()
    {
        const std::uint32_t t = now_ms();
        const bool open = listen_open(t);
        if (open != was_open_) {
            was_open_ = open;
            note(open ? "gate open" : "gate closed");
        }
        state_.conversation_status.store(open ? ConvStatus::Listening : ConvStatus::Standby,
                                         std::memory_order_relaxed);
        if (!open || state_.listen_always.load(std::memory_order_relaxed)) return;
        // Ring switched off: no glow either.
        if (state_.led_mode.load(std::memory_order_relaxed) == 0) return;
        if (t - last_glow_ms_ < 400) return;
        last_glow_ms_ = t;
        const int b = std::clamp<int>(state_.led_brightness.load(std::memory_order_relaxed) + 40, 40, 255);
        state_.led_override_color.store(kListenGlowColor, std::memory_order_relaxed);
        state_.led_override_brightness.store(static_cast<std::uint8_t>(b), std::memory_order_relaxed);
        state_.led_override_meter.store(-1, std::memory_order_relaxed);
        state_.led_override_until_ms.store(t + 1200, std::memory_order_relaxed); // fades once closed
    }

    // A pat / pet on the head (or POST /api/<tier>/listen). Opening a closed
    // gate gets the cues; a pat while it's open just extends it.
    void on_listen_request()
    {
        if (state_.listen_always.load(std::memory_order_relaxed)) return;
        const std::uint32_t t = now_ms();
        const bool was_open = listen_open(t);
        extend_listen(t + kListenWindowMs);
        if (was_open) return;
        ESP_LOGI(kTag, "listen gate: open (%u ms)", static_cast<unsigned>(kListenWindowMs));
        state_.listen_opens.fetch_add(1, std::memory_order_relaxed);
        note("pat: listening");
        state_.screen_wake.store(true, std::memory_order_relaxed);
        state_.set_balloon_text("I'm listening...", /*hold_ms=*/2500);
        play_listen_chime();
        // Perk up, only where the head is free to roam (not Off / Locked),
        // and after the chime: the servo rail sags the speaker.
        if (head::mode() == head::Mode::Random && !head::go_home(head::Home::Wake)) {
            (void)head::set_pose(head::yaw(), head::pitch() + 10.0f, head::Source::Pet);
        }
    }

    // Two short rising notes at a bit under the reply volume (silent at 0).
    // Mic and speaker share I2S1, so it's a quick hand-off and back.
    void play_listen_chime()
    {
        const int vol = state_.voice_volume.load(std::memory_order_relaxed) * 3 / 5;
        if (vol <= 0 || state_.audio_hold.load(std::memory_order_relaxed) > 0) return;
        M5.Mic.end();
        vTaskDelay(kI2sSettle);
        M5.Speaker.setVolume(static_cast<std::uint8_t>(vol));
        for (const auto& [freq, ms] : {std::pair{880.0f, 70u}, std::pair{1320.0f, 90u}}) {
            M5.Speaker.tone(freq, ms, kSpeakerChannel);
            vTaskDelay(pdMS_TO_TICKS(5));
            while (M5.Speaker.isPlaying(kSpeakerChannel) > 0) vTaskDelay(pdMS_TO_TICKS(5));
        }
        M5.Speaker.end();
        vTaskDelay(kI2sSettle);
        M5.Mic.record(mic_buf_[0].data(), mic_buf_[0].size(), mic_sample_rate_, /*stereo=*/false);
        M5.Mic.record(mic_buf_[1].data(), mic_buf_[1].size(), mic_sample_rate_, /*stereo=*/false);
        mic_read_ = 0;
    }

    // Release the I2S bus entirely (mic and speaker) for an app. The
    // session stays connected; audio events are ignored until we resume.
    void enter_paused()
    {
        ESP_LOGI(kTag, "audio hold: releasing I2S");
        note("paused for media");
        // Media took over: whatever window was open is over (a pat that
        // pauses it asks again through listen_request).
        state_.listen_until_ms.store(0, std::memory_order_relaxed);
        M5.Mic.end();
        M5.Speaker.end();
        vTaskDelay(kI2sSettle);
        state_.mouth_open.store(0.0f, std::memory_order_relaxed);
        pending_chunks_.clear();
        assistant_pcm_.clear();
        assistant_text_.clear();
        audio_complete_ = false;
        tool_pending_ = false;
        set_local(Local::Paused);
    }

    // Switch the I2S bus to the speaker and begin streaming playback. Called
    // as soon as the jitter buffer fills (or on AssistantAudioDone for replies
    // shorter than the jitter buffer) — assistant_pcm_ may still be growing.
    void start_speaking()
    {
        M5.Mic.end();
        vTaskDelay(kI2sSettle);
        seg_pos_ = 0;
        seg_next_ = 0;
        playback_start_ms_ = now_ms();
        playback_start_us_ = now_us();
        set_local(Local::Speaking);
        ESP_LOGI(kTag, "speaking (streaming)");
        note("speaking");
    }

    // Mouth-open is derived on the fly from the 16 ms window of reply audio
    // currently being played — no precomputed envelope, so it works while
    // assistant_pcm_ is still being streamed in.
    void update_mouth()
    {
        const std::size_t window = speaker_sample_rate_ * kEnvelopeStepMs / 1000u;
        const std::uint32_t elapsed = now_ms() - playback_start_ms_;
        const std::size_t begin = (elapsed / kEnvelopeStepMs) * window;
        if (begin + window > assistant_pcm_.size()) {
            state_.mouth_open.store(0.0f, std::memory_order_relaxed);
            return;
        }
        std::int32_t peak = 0;
        for (std::size_t i = begin; i < begin + window; ++i) {
            peak = std::max(peak, std::abs(static_cast<std::int32_t>(assistant_pcm_[i])));
        }
        state_.mouth_open.store(static_cast<float>(peak) / 32767.0f, std::memory_order_relaxed);
    }

    void finish_speaking()
    {
        M5.Speaker.end();
        vTaskDelay(kI2sSettle);
        state_.mouth_open.store(0.0f, std::memory_order_relaxed);
        log_playback_metrics();
        enter_listening();
    }

    // Single-line summary of the just-finished turn: queue latency, end-to-end
    // delay, buffer health. Logged right before we drop back to Listening so
    // each turn produces exactly one metric line, easy to grep / diff against
    // earlier turns when chasing cross-turn degradation.
    void log_playback_metrics()
    {
        const auto count = recv_to_queued_ms_.count;
        const auto pcm_lag_max = pcm_lag_samples_.max();
        // Effective dispatch rate: seg_pos_ counts samples handed to playRaw,
        // which is queue-bound to <= 2 segments behind actual DMA output.
        // Over a turn >>341 ms (typical), the playRaw rate ≈ the physical
        // playback rate. If this comes out materially below speaker_sample_rate_
        // (24000 for Gemini), the I2S clock divisor isn't producing the rate
        // we asked for — which would explain monotonic buffer growth.
        const std::int64_t elapsed_us = playback_start_us_ > 0
                                            ? (now_us() - playback_start_us_)
                                            : 0;
        const double played_sps = elapsed_us > 0
                                      ? static_cast<double>(seg_pos_) * 1.0e6 / static_cast<double>(elapsed_us)
                                      : 0.0;
        ESP_LOGI(kTag,
                 "metrics(play): chunks=%u  recv_lag_us avg=%.0f min=%.0f max=%.0f  "
                 "recv_to_queued_ms avg=%.1f min=%.1f max=%.1f  "
                 "spk_q avg=%.2f min=%.0f max=%.0f  pcm_lag_samples avg=%.0f max=%.0f  "
                 "played_sps=%.1f (nominal=%u)",
                 static_cast<unsigned>(count),
                 recv_lag_us_.mean(), static_cast<double>(recv_lag_us_.min()),
                 static_cast<double>(recv_lag_us_.max()),
                 recv_to_queued_ms_.mean(), static_cast<double>(recv_to_queued_ms_.min()),
                 static_cast<double>(recv_to_queued_ms_.max()),
                 spk_queue_.mean(), static_cast<double>(spk_queue_.min()),
                 static_cast<double>(spk_queue_.max()),
                 pcm_lag_samples_.mean(), static_cast<double>(pcm_lag_max),
                 played_sps, static_cast<unsigned>(speaker_sample_rate_));
        // Publish the snapshot so the HTTP / BLE settings endpoints can serve
        // it (e.g. /api/metrics/audio polled from a phone). Writes go via
        // SharedState's mutex so a poll mid-write sees a coherent struct.
        SharedState::AudioMetrics snap{};
        snap.turn_at_ms = now_ms();
        snap.chunk_count = static_cast<std::uint32_t>(count);
        snap.speaker_sample_rate = speaker_sample_rate_;
        snap.recv_lag_us_avg = static_cast<float>(recv_lag_us_.mean());
        snap.recv_lag_us_min = recv_lag_us_.min();
        snap.recv_lag_us_max = recv_lag_us_.max();
        snap.recv_to_queued_ms_avg = static_cast<float>(recv_to_queued_ms_.mean());
        snap.recv_to_queued_ms_min = recv_to_queued_ms_.min();
        snap.recv_to_queued_ms_max = recv_to_queued_ms_.max();
        snap.spk_queue_avg = static_cast<float>(spk_queue_.mean());
        snap.spk_queue_min = spk_queue_.min();
        snap.spk_queue_max = spk_queue_.max();
        snap.pcm_lag_samples_avg = static_cast<float>(pcm_lag_samples_.mean());
        snap.pcm_lag_samples_max = pcm_lag_samples_.max();
        snap.played_sps = static_cast<float>(played_sps);
        state_.update_audio_metrics(snap);
        recv_lag_us_.reset();
        recv_to_queued_ms_.reset();
        spk_queue_.reset();
        pcm_lag_samples_.reset();
        pending_chunks_.clear();
    }

    // ---- event handling ----------------------------------------------------

    void handle_event(const conv::ConversationEvent& ev)
    {
        switch (ev.type) {
        case conv::ConversationEventType::StateChanged:
            // The protocol reaching Listening for the first time means the
            // session is live. Later protocol transitions are ignored — the
            // local state machine owns mic/speaker timing.
            if (local_ == Local::Init && ev.state == conv::ConversationState::Listening) {
                ESP_LOGI(kTag, "session ready");
                note("session ready");
                quota_strikes_ = 0;
                state_.conversation_active.store(true, std::memory_order_relaxed);
                enter_listening();
            }
            break;

        case conv::ConversationEventType::SpeechStarted:
            ESP_LOGI(kTag, "user speech started");
            note("speech started");
            break;

        case conv::ConversationEventType::SpeechStopped:
            ESP_LOGI(kTag, "user speech stopped");
            note(local_ == Local::Listening ? "speech stopped" : "speech stopped (not listening)");
            if (local_ == Local::Listening) {
                set_local(Local::Thinking);
                thinking_since_ms_ = now_ms();
            }
            break;

        case conv::ConversationEventType::UserTranscript:
            ESP_LOGI(kTag, "user: %s", ev.text.c_str());
            note("heard: " + ev.text);
            if (!ev.text.empty()) {
                state_.set_balloon_text(ev.text, /*hold_ms=*/2500);
            }
            break;

        case conv::ConversationEventType::AssistantTextDelta:
            assistant_text_ += ev.text;
            break;

        case conv::ConversationEventType::AssistantTextDone:
            if (!ev.text.empty()) {
                assistant_text_ = ev.text;
            }
            ESP_LOGI(kTag, "assistant: %s", assistant_text_.c_str());
            if (!assistant_text_.empty()) {
                state_.set_balloon_text(assistant_text_, /*hold_ms=*/0);
            }
            break;

        case conv::ConversationEventType::AssistantAudioChunk:
            // Silent mode: drop the audio; the transcript goes to the balloon
            // and ResponseDone (with nothing buffered) returns us to listening.
            if (local_ == Local::Thinking && !state_.speak_replies.load(std::memory_order_relaxed)) break;
            // Ignore late chunks for a turn we already abandoned (barge-in).
            if (ev.audio && (local_ == Local::Thinking || local_ == Local::Speaking)) {
                const std::int64_t recv = now_us();
                if (ev.emit_us > 0) {
                    recv_lag_us_.record(static_cast<float>(recv - ev.emit_us));
                }
                assistant_pcm_.insert(assistant_pcm_.end(), ev.audio->begin(), ev.audio->end());
                pending_chunks_.push_back({assistant_pcm_.size(), recv});
                // Streaming: start playback as soon as the jitter buffer fills,
                // rather than waiting for the whole reply.
                if (local_ == Local::Thinking && assistant_pcm_.size() >= jitter_buffer_samples_) {
                    tool_pending_ = false;
                    start_speaking();
                }
            }
            break;

        case conv::ConversationEventType::AssistantAudioDone:
            audio_complete_ = true;
            // Reply shorter than the jitter buffer — it never tripped the
            // streaming start, so begin playback now.
            if (local_ == Local::Thinking && !assistant_pcm_.empty()) {
                tool_pending_ = false;
                start_speaking();
            }
            break;

        case conv::ConversationEventType::ToolCallRequested:
            if (ev.tool_call) {
                dispatch_tool(*ev.tool_call);
            }
            break;

        case conv::ConversationEventType::ResponseDone:
            note(tool_pending_ ? "response done (tool)" : "response done");
            // The response that carried a tool call ends here, but a follow-up
            // response (the model's actual reply) is still coming after we
            // submit the tool result — stay in Thinking and wait for it.
            // With Speak replies off no audio arrives to clear tool_pending_, and
            // Gemini ends the whole tool turn with one turnComplete: if the
            // reply's words are already here, this is the end, not a pause.
            if (tool_pending_ && assistant_text_.find_first_not_of(" \n") == std::string::npos) {
                tool_pending_ = false;
                thinking_since_ms_ = now_ms();
                break;
            }
            tool_pending_ = false;
            // Gemini sends the reply's words only as outputTranscription
            // deltas (no "text done" event), so with Speak replies off this is
            // where the answer reaches the balloon — before enter_listening()
            // clears it.
            if (!state_.speak_replies.load(std::memory_order_relaxed)) {
                const auto first = assistant_text_.find_first_not_of(" \n");
                if (first != std::string::npos) {
                    ESP_LOGI(kTag, "assistant (text): %s", assistant_text_.c_str() + first);
                    state_.set_balloon_text(assistant_text_.substr(first), /*hold_ms=*/0);
                }
                assistant_text_.clear();
            }
            if (local_ == Local::Thinking && assistant_pcm_.empty()) {
                // Text-only or empty turn: nothing will switch us to Speaking.
                enter_listening();
            }
            break;

        case conv::ConversationEventType::Error: {
            // Transport errors (disconnect / handshake) are fatal — the
            // session is gone and must be rebuilt. Server-side errors (bad
            // request, a no-op cancellation, rate-limit notices, …) leave the
            // session alive, so just log them and carry on.
            const bool transport_error = ev.error == conv::ConversationError::NotConnected ||
                                         ev.error == conv::ConversationError::TransportInit;
            if (transport_error) {
                ESP_LOGE(kTag, "transport error: %s — reconnecting", ev.text.c_str());
                note("transport error: " + ev.text);
                quota_hit_ = ev.text.find("quota") != std::string::npos;
                state_.set_balloon_text("Connection error", /*hold_ms=*/3000);
                recover_after_error();
            } else {
                ESP_LOGW(kTag, "server error (non-fatal): %s", ev.text.c_str());
                note("server error: " + ev.text);
            }
            break;
        }
        }
    }

    // ---- tool dispatch -----------------------------------------------------

    void dispatch_tool(const conv::ToolCall& call)
    {
        ESP_LOGI(kTag, "tool call: %s args=%s", call.name.c_str(), call.arguments_json.c_str());
        note("tool " + call.name);
        std::string result = R"({"ok":false,"error":"unknown tool"})";

        if (call.name == "set_expression") {
            result = handle_set_expression(call.arguments_json);
        } else if (call.name == "set_head_pose") {
            result = handle_set_head_pose(call.arguments_json);
        } else if (call.name == "speak_katakoto") {
            result = handle_speak_katakoto(call.arguments_json);
        } else if (auto r = run_worker_tool(call.name, call.arguments_json)) {
            result = *r;
        }
        tools::note_call(call.name, call.arguments_json, result);

        // The model will issue a follow-up response after we return the tool
        // result; mark it pending so ResponseDone for the tool-call response
        // doesn't drop us back to Listening prematurely.
        tool_pending_ = true;
        auto r = client_->submit_tool_result(call.call_id, result);
        if (!r) {
            ESP_LOGE(kTag, "submit_tool_result failed: %d", static_cast<int>(r.error()));
        }
    }

    // Tools may block (a tier's server, the network), so they run on the worker (PSRAM
    // stack) while this task waits. An action that needs the speaker comes
    // back in after_reply and runs once this turn's answer has been spoken.
    std::optional<std::string> run_worker_tool(const std::string& name, const std::string& args)
    {
        struct Job {
            std::string name, args;
            std::optional<std::string> out;
            std::function<void()> after;
            SemaphoreHandle_t done = xSemaphoreCreateBinary();
            ~Job() { vSemaphoreDelete(done); }
        };
        auto job = std::make_shared<Job>();
        job->name = name;
        job->args = args;
        const bool queued = worker::submit([job] {
            job->out = tools::dispatch(job->name, job->args, job->after);
            xSemaphoreGive(job->done);
        });
        if (!queued || xSemaphoreTake(job->done, pdMS_TO_TICKS(25000)) != pdTRUE) {
            return std::string{R"({"ok":false,"error":"the Stack-chan is busy, try again"})"};
        }
        if (job->after) pending_after_reply_ = std::move(job->after);
        return job->out;
    }

    std::string handle_set_expression(const std::string& args)
    {
        cJSON* root = cJSON_Parse(args.c_str());
        if (root == nullptr) {
            return R"({"ok":false,"error":"bad arguments"})";
        }
        const cJSON* item = cJSON_GetObjectItemCaseSensitive(root, "expression");
        const char* name = cJSON_IsString(item) ? item->valuestring : nullptr;
        const auto expr = parse_expression(name);
        std::string result;
        if (expr) {
            state_.expression.store(static_cast<int>(*expr), std::memory_order_relaxed);
            result = R"({"ok":true})";
        } else {
            result = R"({"ok":false,"error":"unknown expression"})";
        }
        cJSON_Delete(root);
        return result;
    }

    // Synthesise the kana phrase through jtts and play it through the speaker.
    // Blocks the conversation task until playback drains, so the tool result
    // is sent back only after the audible utterance finishes — this avoids
    // overlapping with any follow-up reply the model might produce. The PCM
    // is generated into a PSRAM vector then streamed through seg_buf_ (the
    // same internal-RAM ring used by reply playback) to dodge PSRAM contention.
    std::string handle_speak_katakoto(const std::string& args)
    {
        cJSON* root = cJSON_Parse(args.c_str());
        if (root == nullptr) {
            return R"({"ok":false,"error":"bad arguments"})";
        }
        const cJSON* item = cJSON_GetObjectItemCaseSensitive(root, "kana");
        std::string kana_utf8;
        if (cJSON_IsString(item) && item->valuestring != nullptr) {
            kana_utf8 = item->valuestring;
        }
        cJSON_Delete(root);
        if (kana_utf8.empty()) {
            return R"({"ok":false,"error":"kana required"})";
        }

        const std::u32string kana = decode_utf8(kana_utf8);
        if (kana.empty()) {
            return R"({"ok":false,"error":"invalid utf8"})";
        }

        // Robotic-katakoto preset: low monotone male voice, slightly halting
        // mora pace. Deliberately different from the assistant's normal voice
        // so the user clearly hears it as a separate "mode".
        constexpr std::uint32_t kKatakotoRate = 16000;
        stackchan::jtts::Options opt;
        opt.voice = stackchan::jtts::Voice::Male;
        opt.f0_hz = 140.0f;
        opt.mora_ms = 140.0f;
        opt.gain = 0.8f;
        opt.sample_rate_hz = kKatakotoRate;

        std::vector<std::int16_t> pcm;
        auto r = stackchan::jtts::synthesize(kana, pcm, opt);
        if (!r) {
            ESP_LOGW(kTag, "jtts synthesize failed: %s",
                     stackchan::jtts::to_string(r.error()));
            return R"({"ok":false,"error":"synthesize failed"})";
        }
        if (pcm.empty()) {
            return R"({"ok":true,"warning":"empty audio"})";
        }

        // I2S handoff: mic → speaker. We may be in Listening (mic primed) or
        // Thinking (mic primed but not being drained); either way the bus
        // needs to belong to the speaker before playRaw.
        M5.Mic.end();
        vTaskDelay(kI2sSettle);

        // Pre-compute peak envelope so the avatar mouth opens in sync with the
        // utterance even though we're not running the normal service_playback.
        const std::size_t env_window = kKatakotoRate * kEnvelopeStepMs / 1000u;
        std::vector<float> envelope;
        if (env_window > 0) {
            envelope.reserve((pcm.size() + env_window - 1) / env_window);
            for (std::size_t i = 0; i < pcm.size(); i += env_window) {
                std::int32_t peak = 0;
                const std::size_t end = std::min(i + env_window, pcm.size());
                for (std::size_t j = i; j < end; ++j) {
                    peak = std::max(peak, std::abs(static_cast<std::int32_t>(pcm[j])));
                }
                envelope.push_back(static_cast<float>(peak) / 32767.0f);
            }
        }

        auto update_mouth_from_envelope = [&](std::uint32_t elapsed_ms) {
            const std::size_t idx = elapsed_ms / kEnvelopeStepMs;
            const float open = idx < envelope.size() ? envelope[idx] : 0.0f;
            state_.mouth_open.store(open, std::memory_order_relaxed);
        };

        const std::uint32_t start_ms = now_ms();
        std::size_t pos = 0;
        std::size_t next = 0;
        M5.Speaker.setVolume(state_.voice_volume.load(std::memory_order_relaxed));
        while (pos < pcm.size()) {
            if (M5.Speaker.isPlaying(kSpeakerChannel) < kSegmentBuffers - 1) {
                const std::size_t n = std::min(kSegmentSamples, pcm.size() - pos);
                std::memcpy(seg_buf_[next], pcm.data() + pos, n * sizeof(std::int16_t));
                M5.Speaker.playRaw(seg_buf_[next], n, kKatakotoRate, /*stereo=*/false,
                                   /*repeat=*/1, kSpeakerChannel, /*stop_current_sound=*/false);
                pos += n;
                next = (next + 1) % kSegmentBuffers;
            }
            update_mouth_from_envelope(now_ms() - start_ms);
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        while (M5.Speaker.isPlaying(kSpeakerChannel) > 0) {
            update_mouth_from_envelope(now_ms() - start_ms);
            vTaskDelay(pdMS_TO_TICKS(10));
        }

        M5.Speaker.end();
        vTaskDelay(kI2sSettle);
        state_.mouth_open.store(0.0f, std::memory_order_relaxed);
        return R"({"ok":true})";
    }

    std::string handle_set_head_pose(const std::string& args)
    {
        cJSON* root = cJSON_Parse(args.c_str());
        if (root == nullptr) {
            return R"({"ok":false,"error":"bad arguments"})";
        }
        const cJSON* yaw = cJSON_GetObjectItemCaseSensitive(root, "yaw_deg");
        const cJSON* pitch = cJSON_GetObjectItemCaseSensitive(root, "pitch_deg");
        std::string result;
        if (cJSON_IsNumber(yaw) && cJSON_IsNumber(pitch)) {
            // head clamps to the calibrated range and applies the user's
            // head mode: a locked (or switched-off) head refuses.
            if (head::set_pose(static_cast<float>(yaw->valuedouble), static_cast<float>(pitch->valuedouble),
                               head::Source::Assistant)) {
                result = R"({"ok":true})";
            } else if (head::mode() == head::Mode::Locked) {
                result = R"({"ok":false,"error":"the user locked your head in place; only they can move it"})";
            } else {
                result = R"({"ok":false,"error":"head movement is turned off"})";
            }
        } else {
            result = R"({"ok":false,"error":"yaw_deg and pitch_deg required"})";
        }
        cJSON_Delete(root);
        return result;
    }

    // ---- members -----------------------------------------------------------

    SharedState& state_;
    std::string api_key_;
    board::Si12tTouch* touch_; // top touch sensor for barge-in (may be null)
    std::string system_prompt_;
    std::string extra_headers_;
    std::string voice_;
    conv::ConversationConfig config_{};
    std::unique_ptr<conv::ConversationService> client_;
    QueueHandle_t event_queue_{nullptr};

    std::uint32_t mic_sample_rate_{16000};
    std::uint32_t speaker_sample_rate_{24000};
    std::size_t mic_chunk_samples_{320};
    std::size_t jitter_buffer_samples_{2400};

    Local local_{Local::Init};
    std::uint32_t thinking_since_ms_{0};
    bool tool_pending_{false};
    // Set by a tool (open a screen, a gesture); run on the next
    // return to Listening, i.e. after the spoken answer.
    std::function<void()> pending_after_reply_;
    bool quota_hit_ = false;       // last disconnect was the API quota
    std::size_t quota_strikes_ = 0; // consecutive quota failures (backoff step)

    std::array<std::vector<std::int16_t>, 2> mic_buf_{};
    int mic_read_{0};
    // Client-side silence gate (see service_mic): don't spend Wi-Fi TX on
    // buffers that are clearly silence. Biggest single knob for idle power /
    // case temperature, and it stops the server's VAD+Whisper from chewing
    // on ambient noise all day.
    std::uint32_t mic_gate_open_until_ms_{0};
    std::uint32_t last_glow_ms_{0}; // listen-gate LED glow refresh
    std::uint32_t listen_cap_ms_{0}; // speech can't hold the window past this
    bool was_open_{false};           // gate state last logged
    float noise_floor_{100.0f};      // mean |amplitude| of the room, PCM16

    std::vector<std::int16_t> assistant_pcm_;          // reply audio, in PSRAM (grows while streaming)
    bool audio_complete_{false};                       // every AssistantAudioChunk has arrived
    std::array<std::int16_t*, kSegmentBuffers> seg_buf_{}; // internal-RAM playback ring
    std::size_t seg_pos_{0};                           // next sample in assistant_pcm_ to play
    std::size_t seg_next_{0};                          // next ring slot to write
    std::uint32_t playback_start_ms_{0};
    std::int64_t playback_start_us_{0};
    std::string assistant_text_;

    // --- audio-pipeline diagnostics ----------------------------------------
    // A chunk's identity is "the last sample offset in assistant_pcm_ at the
    // time it was appended". When seg_pos_ advances past that offset, the
    // chunk has been handed to M5.Speaker.playRaw — we measure recv→queued
    // latency for each chunk this way and pop the entry off pending_.
    struct PendingChunk {
        std::size_t end_sample_offset; // assistant_pcm_.size() after append
        std::int64_t recv_us;          // now_us() when we got the AssistantAudioChunk event
    };
    std::deque<PendingChunk> pending_chunks_;
    // Recv lag (event-queue hop): receiver's now - producer's emit_us. Mostly
    // measures FreeRTOS-queue + WS-task scheduling latency.
    conv::Stats<float> recv_lag_us_;
    // End-to-end queueing: now - recv_us at the moment seg_pos_ advances past
    // this chunk's end_sample_offset. Captures how long a chunk sat in
    // assistant_pcm_ before the playback loop grabbed it.
    conv::Stats<float> recv_to_queued_ms_;
    // Speaker queue depth (0..2) sampled each service_playback iteration.
    // 0 = under-run risk, 2 = healthy steady state.
    conv::Stats<float> spk_queue_;
    // Samples already received but not yet handed to playRaw at each
    // service_playback iteration. A growing lag means playback can't keep up
    // with the arrival rate; a near-zero lag means the speaker is the
    // bottleneck (or we're caught up).
    conv::Stats<float> pcm_lag_samples_;
};

void conversation_task_entry(void* arg)
{
    auto& args = *static_cast<ConversationTaskArgs*>(arg);
    auto* coordinator = new Coordinator(*args.state, args.api_key, args.touch,
                                        args.system_prompt, args.extra_headers,
                                        args.voice, args.seg_buf);
    coordinator->run();
    // run() only returns by deleting the task; keep the object alive regardless.
    vTaskDeleteWithCaps(nullptr);
}

} // namespace

void start_conversation_task(ConversationTaskArgs& args)
{
    (void)spawn_task(conversation_task_entry, "conversation", 8192, &args, 5, 0);
}

} // namespace stackchan::app
