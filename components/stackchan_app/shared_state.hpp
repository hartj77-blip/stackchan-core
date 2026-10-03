// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "avatar/expression.hpp"

#include <esp_timer.h>

namespace stackchan::app {

// Coarse Gemini Live connection status, surfaced on the HUD, the on-device
// Chat tab, the LED ring and the BLE / HTTP status APIs. Disabled is the
// default when the conversation task isn't running (feature off / no API key).
enum class ConvStatus : int {
    Disabled = 0,
    WaitingWifi,  // task up, waiting for Wi-Fi
    Connecting,   // opening the realtime session
    Listening,    // connected, idle listening
    Thinking,     // heard the user, waiting for / buffering the reply
    Speaking,     // reply audio is playing (tap = barge-in)
    Reconnecting, // recovering after a transport error
    Error,        // connect attempt failed
    Standby,      // connected, mic closed until a pat on the head (listen gate)
};

// State shared between the demo / servo / render tasks. Most fields are
// lock-free atomics; the balloon text + completion callback need a mutex
// because std::string and std::function aren't trivially copyable.
class SharedState {
public:
    using BalloonCompletionCallback = std::function<void()>;

    std::atomic<float> target_yaw_deg{0.0f};
    std::atomic<float> target_pitch_deg{0.0f};
    std::atomic<float> mouth_open{0.0f};
    std::atomic<int> expression{static_cast<int>(avatar::Expression::Neutral)};
    // Non-zero overrides the servo task's default Goal Speed for the next
    // write_goal_position. Used for snappy gestures (head shake).
    std::atomic<std::uint16_t> servo_speed_override{0};

    // True while a conversation session is live (set by the conversation task).
    std::atomic<bool> conversation_active{false};
    // The "AI voice" switch (Settings; persisted as openai_enabled). Off: the
    // conversation task hangs up Gemini and frees the mic until it's back on.
    std::atomic<bool> voice_enabled{true};
    // "Speak replies" (Settings). Off: reply audio is dropped and the reply
    // shows as text in the balloon; listening and tools carry on as normal.
    std::atomic<bool> speak_replies{true};
    // "Live web answers" (Settings): Google Search grounding for Gemini.
    // Read when a session connects.
    std::atomic<bool> web_search{true};
    // Listen gate (Settings "Listen"). false: the session stays connected but
    // mic audio goes up only while listen_until_ms is ahead — a pat / pet on
    // the head (listen_request) or the end of a reply opens it for a few
    // seconds. true: the old always-listening behaviour.
    std::atomic<bool> listen_always{false};
    std::atomic<bool> listen_request{false};
    std::atomic<std::uint32_t> listen_until_ms{0};
    std::atomic<std::uint32_t> listen_request_ms{0}; // when listen_request was set
    // A pat paused media to talk (media::pause_for_talk): it resumes once the
    // conversation is over, so there's no follow-up window.
    std::atomic<bool> talk_paused{false};
    // Diagnostics (/status): mic chunks sent to Gemini, listen windows opened.
    std::atomic<std::uint32_t> mic_chunks_sent{0};
    std::atomic<std::uint32_t> listen_opens{0};
    // A pat / pet: ask the conversation task to open the gate. It holds until
    // the task is listening (e.g. right after a pat paused the music). False
    // (nothing asked) when the AI is off or always listening anyway.
    bool request_listen()
    {
        if (!voice_enabled.load() || listen_always.load()) return false;
        listen_request_ms.store(static_cast<std::uint32_t>(esp_timer_get_time() / 1000));
        listen_request.store(true);
        screen_wake.store(true);
        return true;
    }
    // Speaker volume for the assistant's replies (0..255). The speaker is
    // shared: media and alarms set their own level, so replies set this one
    // every time rather than trusting whatever was left behind.
    std::atomic<std::uint8_t> voice_volume{128};

    // A typed prompt for the assistant (NFC "say" cards). The conversation
    // task sends it the next time it's listening. Newest wins.
    void request_prompt(std::string_view text)
    {
        std::lock_guard lock{prompt_mutex_};
        prompt_.assign(text);
    }
    std::string take_prompt()
    {
        std::lock_guard lock{prompt_mutex_};
        return std::exchange(prompt_, std::string{});
    }
    // True while the conversation is idly listening (not thinking / speaking).
    // demo_loop runs its idle behaviours (random head poses, nadenade) when
    // this is set, but keeps babble / expression-cycle / mouth-sync to itself.
    std::atomic<bool> conversation_idle{false};

    // Conversation backend connection status + a count of transport-error
    // reconnects (recover_after_error). The 会話 screen shows both so a
    // reconnect storm (repeated API connection failures) is visible.
    std::atomic<ConvStatus> conversation_status{ConvStatus::Disabled};
    std::atomic<std::uint32_t> conversation_reconnects{0};

    // Base-board battery monitor (INA226) snapshot, refreshed periodically by
    // demo_loop (the only task that touches the internal I2C bus). The device
    // UI reads these directly; the BLE / Wi-Fi services receive their own
    // pushed copies. battery_mv / battery_pct stay at -1 until the first valid
    // read (and if the INA226 is absent), so all surfaces show "—".
    std::atomic<std::int16_t> battery_mv{-1};   // bus voltage [mV]
    std::atomic<std::int16_t> battery_ma{0};    // shunt current [mA] (discharge sign per wiring)
    std::atomic<std::int8_t> battery_pct{-1};   // 0..100, or -1 = unknown
    // Whether the render task draws the top-left battery gauge over the avatar.
    // Seeded from NVS at boot (DeviceConfig::battery_gauge_enabled).
    std::atomic<bool> battery_gauge_enabled{true};

    // Servo torque enable. The on-device 操作 (control) screen toggles this;
    // the servo task enables/disables torque to match (false = head goes limp).
    std::atomic<bool> servo_enabled{true};

    // Servo range-setting mode: forces torque off (head moves freely by hand)
    // and the servo task polls present-position via Read so the settings UIs
    // can capture zero / min / max while the user holds the head at each pose.
    // While set, the servo task ignores target_yaw_deg / target_pitch_deg
    // entirely. The captured raw steps are published below.
    std::atomic<bool> servo_range_mode{false};
    // Servo rail powered and settled (head::tick). Until then the servo task
    // sends nothing; when it comes up the task re-drives the current pose.
    std::atomic<bool> servo_powered{false};
    // Most recent present-position read in range mode (raw SCS step, 0..1023).
    // -1 = unread (e.g. servo absent / read failed since entering the mode).
    std::atomic<std::int16_t> servo_yaw_raw{-1};
    std::atomic<std::int16_t> servo_pitch_raw{-1};

    // Back-panel NeoPixel strip (M5 base only). The led task reads these
    // fields and animates accordingly; on the Takao base (no strip) the task
    // never starts and these are inert. Single u32 payload keeps the colour
    // load lock-free (0x00RRGGBB).
    //   mode = 0: off, 1: solid, 2: breath (single-colour sine fade),
    //          3: gradient (rainbow cycle).
    //   brightness: 0..255 master gain applied after mode → strip.
    // Boot in gradient (rainbow) mode so the strip cycles through colours
    // continuously — also keeps the I2C path well-exercised, which is the
    // ongoing soak test for the refresh_leds() RMW-elimination fix
    // (docs/known_issues.md §1).
    // Default brightness ~10 % (26/255). The PY32 base ring sat at 96/255
    // (~37 %) which was fine through I²C; the GPIO9 nekomimi chain has the
    // diodes much closer to the user's eye so the same gain reads as glare.
    std::atomic<std::uint8_t> led_mode{10};      // led_modes.hpp; 10 = Alive
    std::atomic<std::uint32_t> led_color{0x00404040u}; // ignored by gradient
    std::atomic<std::uint8_t> led_brightness{26};
    // Gradient (rainbow) revolution period in tenths of a second. 60 = 6.0 s
    // (the historical hardcoded value). led_task uses (period_ds / 10) as
    // the divisor on the hue ramp. Clamped to >= 1 on use so a stray zero
    // doesn't divide-by-zero the animation.
    std::atomic<std::uint8_t> led_gradient_period_ds{60};
    // Colour theme every effect draws from (led_modes.hpp Palette; 0 = the
    // single led_color).
    std::atomic<std::uint8_t> led_palette{0};
    // Your voice level at the mic, 0..1, for the "hearing you" reaction
    // (media loudness comes from media::current_level()).
    std::atomic<float> mic_level{0.0f};
    std::atomic<std::uint32_t> mic_level_ms{0}; // when mic_level was last set
    // The last colours the LED task sent (0x00RRGGBB per LED), for the remote
    // API — the ring faces the wall, so this is how to check an effect.
    std::array<std::atomic<std::uint32_t>, 16> led_snapshot{};

    // Temporary LED colour on top of the mode above (e.g. show a status
    // lights' colour when they change). Active while esp_timer ms < until;
    // fades out over the last second, then the normal mode resumes. Nothing
    // here is persisted.
    std::atomic<std::uint32_t> led_override_until_ms{0};
    std::atomic<std::uint32_t> led_override_color{0}; // 0x00RRGGBB
    std::atomic<std::uint8_t> led_override_brightness{0};
    // -1 = the whole ring in led_override_color; 0..255 = light only that
    // fraction of it (a level meter: the media volume), the rest a faint track.
    std::atomic<std::int16_t> led_override_meter{-1};

    // Servo motion mask: true while audible speech output is in progress, so
    // the servo task holds the head perfectly still (no goal writes, no torque
    // toggles). The servos and the speaker amp/codec share a power rail, and a
    // move's current draw sags it enough to glitch / cut the audio. Set at
    // speech START and cleared at speech END by the application (the
    // conversation task for replies, demo_loop for idle babble) — NOT by
    // polling the speaker, whose isPlaying() briefly reads false in the gaps
    // between streamed reply segments and would let the head twitch mid-reply.
    // (BLE / Wi-Fi streaming is masked separately via audio_stream_active.)
    std::atomic<bool> servo_masked{false};

    // Set by the LCD touch handler (demo_loop) when the screen is tapped while
    // the assistant is responding and the tap wasn't consumed by the on-device
    // UI. The conversation task consumes it during playback to barge in (stop
    // the reply, return to listening) — the intended way to interrupt now that
    // voice input is paused for the whole assistant turn.
    std::atomic<bool> barge_in_request{false};

    // Audio hand-off (see audio_owner.hpp). Anything that needs the
    // speaker outside a conversation turn — alarm, media player — bumps
    // audio_hold; the conversation task then drops its turn, releases I2S and
    // sets audio_released until the hold count returns to zero.
    std::atomic<int> audio_hold{0};
    std::atomic<bool> audio_released{false};

    // Requested LCD backlight 0..255, applied by demo_loop (which owns the
    // internal I2C bus the backlight sits on). -1 = no pending request.
    std::atomic<int> display_brightness_req{-1};
    // The camera (main/camera.cpp) is talking to its sensor over the internal
    // I2C bus through the IDF i2c_master driver, which doesn't share lgfx's
    // lock. Everything else that uses m5::In_I2C (demo_loop: touch, battery,
    // head touch, PY32; the LED ring; NFC) skips its bus work while it's set.
    std::atomic<bool> i2c_quiet{false};
    // The normal (daytime) backlight: what anything that dims or brightens
    // the screen for a while (night clock, ringing alarm) goes back to.
    // Seeded from NVS at boot; the Settings brightness slider changes it.
    std::atomic<std::uint8_t> day_backlight{128};
    // Open the dim night clock after 5 idle minutes at night (Settings).
    std::atomic<bool> night_clock_enabled{true};
    // Screen sleep (Settings > Display): backlight off after this many idle
    // minutes (0 = never). demo_loop runs it; anything that should light the
    // screen again (a pet, a voice, an NFC card, an alarm) sets screen_wake.
    std::atomic<std::uint8_t> screen_sleep_min{0};
    std::atomic<bool> screen_wake{false};
    std::atomic<bool> screen_asleep{false};
    // Clock settings (Clock > settings): the night clock's backlight, an
    // analog dial, and 24-hour times (the clock, the face, alarms).
    std::atomic<std::uint8_t> night_backlight{10};
    std::atomic<bool> clock_analog{false};
    std::atomic<bool> clock_24h{false};

    // Show `text` in the balloon.
    //  - hold_ms: minimum on-screen time (0 = use avatar defaults — short
    //    text holds a few seconds, long text plays one marquee pass).
    //  - on_complete: invoked once when the balloon finishes (after hold or
    //    after a marquee pass). Fired from the render task; the implementation
    //    must be cheap and thread-safe.
    void set_balloon_text(std::string_view text,
                          std::uint32_t hold_ms = 0,
                          BalloonCompletionCallback on_complete = {})
    {
        std::lock_guard lock{balloon_mutex_};
        balloon_text_.assign(text);
        balloon_hold_ms_ = hold_ms;
        balloon_callback_ = std::move(on_complete);
        balloon_version_.fetch_add(1, std::memory_order_release);
        balloon_visible_.store(true, std::memory_order_release);
    }

    // Force-clear the balloon. Completion callback is dropped without firing.
    void clear_balloon()
    {
        std::lock_guard lock{balloon_mutex_};
        balloon_text_.clear();
        balloon_hold_ms_ = 0;
        balloon_callback_ = nullptr;
        balloon_version_.fetch_add(1, std::memory_order_release);
        balloon_visible_.store(false, std::memory_order_release);
    }

    // Called by the render task when the avatar finishes displaying the
    // current balloon. Hides the balloon and invokes the completion callback
    // (if any) outside the lock.
    void notify_balloon_complete()
    {
        BalloonCompletionCallback cb;
        {
            std::lock_guard lock{balloon_mutex_};
            if (!balloon_visible_.load(std::memory_order_relaxed)) {
                return; // already cleared
            }
            balloon_text_.clear();
            balloon_hold_ms_ = 0;
            cb = std::move(balloon_callback_);
            balloon_callback_ = nullptr;
            balloon_version_.fetch_add(1, std::memory_order_release);
            balloon_visible_.store(false, std::memory_order_release);
        }
        if (cb) {
            cb();
        }
    }

    // Live avatar face tuning (eye/eyebrow/mouth geometry + colours), carried
    // as the compact JSON the settings UI sends over BLE. Stored as a raw
    // string + version counter; the render task parses it (off the BLE host
    // task) and applies it via Avatar::set_face_tuning when the version bumps.
    // Set at boot from NVS and live on every BLE write.
    void set_face_config(std::string_view json)
    {
        std::lock_guard lock{face_config_mutex_};
        face_config_json_.assign(json);
        face_config_version_.fetch_add(1, std::memory_order_release);
    }

    std::uint32_t face_config_version() const noexcept
    {
        return face_config_version_.load(std::memory_order_acquire);
    }

    std::string snapshot_face_config() const
    {
        std::lock_guard lock{face_config_mutex_};
        return face_config_json_;
    }

    // Live avatar DSL bytecode (the .avbc binary the avatar_vm runs). Set at
    // boot from NVS (empty if none persisted), and replaced live via the BLE /
    // Wi-Fi upload sinks. The render task polls the version, and on a bump
    // calls Avatar::load_face_bytecode (or reset_face_bytecode when empty).
    void set_face_bytecode(std::span<const std::uint8_t> bytes)
    {
        std::lock_guard lock{face_bytecode_mutex_};
        face_bytecode_.assign(bytes.begin(), bytes.end());
        face_bytecode_version_.fetch_add(1, std::memory_order_release);
    }
    void clear_face_bytecode()
    {
        std::lock_guard lock{face_bytecode_mutex_};
        face_bytecode_.clear();
        face_bytecode_version_.fetch_add(1, std::memory_order_release);
    }
    std::uint32_t face_bytecode_version() const noexcept
    {
        return face_bytecode_version_.load(std::memory_order_acquire);
    }
    std::vector<std::uint8_t> snapshot_face_bytecode() const
    {
        std::lock_guard lock{face_bytecode_mutex_};
        return face_bytecode_;
    }

    // Returns the current balloon version (incremented on every change).
    std::uint32_t balloon_version() const noexcept
    {
        return balloon_version_.load(std::memory_order_acquire);
    }

    bool balloon_visible() const noexcept
    {
        return balloon_visible_.load(std::memory_order_acquire);
    }

    // Copies the current text + hold time into the supplied outputs.
    void snapshot_balloon(std::string& text_out, std::uint32_t& hold_ms_out) const
    {
        std::lock_guard lock{balloon_mutex_};
        text_out = balloon_text_;
        hold_ms_out = balloon_hold_ms_;
    }

    // Audio pipeline metrics (one snapshot per finished/aborted reply).
    // Conv-task fills this at end-of-turn in log_playback_metrics(); HTTP
    // (`GET /api/metrics/audio`) and BLE (chr 0x1f) read it back. All
    // accessors are mutex-protected; reads return by value so callers are
    // free to format / serialise off-task.
    struct AudioMetrics {
        std::uint32_t turn_at_ms = 0;          // now_ms() when the snapshot was written
        std::uint32_t chunk_count = 0;
        std::uint32_t speaker_sample_rate = 0;  // nominal Hz (24000 for Gemini, 8000 for OpenAI µ-law)
        // Event-queue hop latency: emit_us → conv-task receive
        float recv_lag_us_avg = 0, recv_lag_us_min = 0, recv_lag_us_max = 0;
        // Recv → handed-to-playRaw delay
        float recv_to_queued_ms_avg = 0, recv_to_queued_ms_min = 0, recv_to_queued_ms_max = 0;
        // M5.Speaker.isPlaying queue depth (0..2)
        float spk_queue_avg = 0, spk_queue_min = 0, spk_queue_max = 0;
        // Unplayed samples in assistant_pcm_ at sample time
        float pcm_lag_samples_avg = 0, pcm_lag_samples_max = 0;
        // Effective sps inferred from seg_pos_ / elapsed; compare against
        // speaker_sample_rate to detect I2S clock drift.
        float played_sps = 0;
    };
    void update_audio_metrics(const AudioMetrics& m)
    {
        std::lock_guard lock{audio_metrics_mutex_};
        audio_metrics_ = m;
        audio_metrics_version_.fetch_add(1, std::memory_order_release);
    }
    std::uint32_t audio_metrics_version() const noexcept
    {
        return audio_metrics_version_.load(std::memory_order_acquire);
    }
    AudioMetrics snapshot_audio_metrics() const
    {
        std::lock_guard lock{audio_metrics_mutex_};
        return audio_metrics_;
    }

    // The last few conversation events ("ms text"), newest last, for
    // /api/serverbot/status: a turn that went nowhere shows where it stopped.
    void conv_note(std::string_view text, std::uint32_t now_ms)
    {
        std::lock_guard lock{conv_log_mutex_};
        std::string& e = conv_log_[conv_log_next_++ % conv_log_.size()];
        e = std::to_string(now_ms) + " ";
        e.append(text.substr(0, 60));
    }
    std::vector<std::string> conv_log() const
    {
        std::lock_guard lock{conv_log_mutex_};
        std::vector<std::string> out;
        for (std::size_t i = 0; i < conv_log_.size(); ++i) {
            const auto& e = conv_log_[(conv_log_next_ + i) % conv_log_.size()];
            if (!e.empty()) out.push_back(e);
        }
        return out;
    }

private:
    mutable std::mutex balloon_mutex_;
    std::mutex prompt_mutex_;
    std::string prompt_;
    std::string balloon_text_;
    std::uint32_t balloon_hold_ms_{0};
    BalloonCompletionCallback balloon_callback_{};
    std::atomic<std::uint32_t> balloon_version_{0};
    std::atomic<bool> balloon_visible_{false};

    mutable std::mutex face_config_mutex_;
    std::string face_config_json_;
    std::atomic<std::uint32_t> face_config_version_{0};

    mutable std::mutex face_bytecode_mutex_;
    std::vector<std::uint8_t> face_bytecode_;
    std::atomic<std::uint32_t> face_bytecode_version_{0};

    mutable std::mutex audio_metrics_mutex_;
    AudioMetrics audio_metrics_{};
    std::atomic<std::uint32_t> audio_metrics_version_{0};

    mutable std::mutex conv_log_mutex_;
    std::array<std::string, 16> conv_log_{};
    std::size_t conv_log_next_{0};

};

} // namespace stackchan::app
