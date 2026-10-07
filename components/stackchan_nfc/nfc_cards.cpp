// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "nfc_cards.hpp"

#include <algorithm>
#include <cstdlib>
#include <mutex>

#include <esp_log.h>
#include <esp_timer.h>

#include "actions.hpp"
#include "app_launcher.hpp"
#include "led_screen.hpp"
#include "life.hpp"
#include "media_player.hpp"
#include "nfc_reader.hpp"
#include "player_screen.hpp"
#include "sd_music.hpp"
#include "task_util.hpp"
#include "worker.hpp"

namespace stackchan::app::nfc {

namespace {

constexpr const char* kTag = "nfc";
constexpr const char* kPrefix = "stackchan:"; // NDEF text record payload prefix (written)
constexpr const char* kOldPrefix = "roombot:"; // cards written by Roombot before the core had them

SharedState* g_state = nullptr;
Hooks g_hooks;

std::mutex g_mutex;
Status g_status;          // g_mutex
ArmState g_arm;           // g_mutex
std::string g_arm_action; // g_mutex
std::string g_arm_label;  // g_mutex
bool g_arm_write = false; // g_mutex

std::uint32_t now_ms()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

// Feedback that never needs the speaker (the mic may own the I2S bus): a
// short flash on the back LEDs and a balloon.
void flash(std::uint32_t rgb, const std::string& text)
{
    g_state->led_override_color.store(rgb);
    g_state->led_override_brightness.store(140);
    g_state->led_override_meter.store(-1);
    g_state->led_override_until_ms.store(now_ms() + 1200);
    if (!text.empty()) g_state->set_balloon_text(text, 2500);
}

void set_result(const std::string& r)
{
    std::lock_guard lock{g_mutex};
    g_status.last_result = r;
}

// ---- actions ---------------------------------------------------------------------

void run(const cJSON* a)
{
    life::note(life::Event::Touch); // someone tapped a card
    if (g_hooks.run != nullptr && g_hooks.run(a)) return;
    const std::string kind = str(a, "a");
    if (kind == "play") {
        const std::string ref = str(a, "r"), query = str(a, "q");
        const bool shuffle = num(a, "x", 0) != 0;
        worker::submit([ref, query, shuffle] {
            std::string why;
            bool ok;
            if (!ref.empty()) {
                ok = sd_music::play(ref, shuffle, why);
            } else {
                std::string title;
                auto queue = sd_music::search(query, title, why);
                ok = !queue.empty();
                if (ok) {
                    media::play(std::move(queue), 0, -1, false);
                    media_ui::open_player();
                }
            }
            if (!ok) g_state->set_balloon_text(why.empty() ? "Can't play that" : why, 4000);
        });
    } else if (kind == "shuffle") {
        worker::submit([] {
            std::string why;
            if (!sd_music::shuffle_all(why)) g_state->set_balloon_text(why, 4000);
        });
    } else if (kind == "dance") {
        (void)actions::dance_async(*g_state);
    } else if (kind == "wave") {
        (void)actions::hello_async(*g_state);
    } else if (kind == "face") {
        g_state->expression.store(std::clamp(num(a, "n", 0), 0, 5));
    } else if (kind == "led") {
        const std::string c = str(a, "c");
        const long rgb = c.empty() ? -1 : std::strtol(c.c_str(), nullptr, 16);
        (void)led_ui::apply(str(a, "e"), rgb, num(a, "b", -1), str(a, "th"), str(a, "l"));
    } else if (kind == "app") {
        const std::string app = str(a, "n");
        if (!app.empty() && !launcher::open_id(app)) g_state->set_balloon_text("No app called " + app, 3000);
    } else if (kind == "say") {
        const std::string text = str(a, "s");
        if (text.empty()) return;
        if (!g_state->voice_enabled.load()) {
            g_state->set_balloon_text(text, 4000); // no assistant: just show it
            return;
        }
        g_state->request_prompt("Say exactly this, and nothing else: \"" + text + "\"");
    } else if (kind == "ask") {
        const std::string text = str(a, "s");
        if (text.empty() || !g_state->voice_enabled.load()) return;
        g_state->request_prompt(text);
    }
}

// ---- cards -----------------------------------------------------------------------

void finish_arm(bool ok, const std::string& msg)
{
    {
        std::lock_guard lock{g_mutex};
        g_arm.armed = false;
        g_arm.done = true;
        g_arm.ok = ok;
        g_arm.message = msg;
    }
    flash(ok ? 0x30D060 : 0xFF3030, "");
}

void handle_card(const reader::Card& card)
{
    {
        std::lock_guard lock{g_mutex};
        ++g_status.scans;
        g_status.last_uid = card.uid;
        g_status.last_type = card.type;
    }
    ESP_LOGI(kTag, "card %s (%s)", card.uid.c_str(), card.type.c_str());

    // The cards app is waiting to program a card.
    std::string action, label;
    bool armed, write;
    {
        std::lock_guard lock{g_mutex};
        armed = g_arm.armed;
        action = g_arm_action;
        label = g_arm_label;
        write = g_arm_write;
    }
    if (armed) {
        std::string why;
        bool ok;
        if (write && !card.identified) {
            ok = false;
            why = "Couldn't read the card - try again";
        } else if (write) {
            ok = reader::write_text(std::string{kPrefix} + action, why);
        } else if (g_hooks.link != nullptr) {
            ok = g_hooks.link(card.uid, action, label, why);
        } else {
            ok = false;
            why = "This robot can only write cards";
        }
        finish_arm(ok, ok ? (write ? "Written! This card now: " : "Linked! This card now: ") + describe(action) : why);
        set_result(ok ? "programmed" : why);
        return;
    }

    std::string act;
    if (card.ndef) {
        act = reader::read_text(kPrefix);
        if (act.empty()) act = reader::read_text(kOldPrefix);
    }
    const bool on_card = !act.empty();
    if (!on_card && g_hooks.lookup != nullptr) act = g_hooks.lookup(card.uid);
    if (act.empty()) {
        flash(0xFFA020, "New card - set it up in Apps > NFC cards");
        set_result("unknown card");
        return;
    }
    ESP_LOGI(kTag, "action (%s): %s", on_card ? "card" : "linked", act.c_str());
    flash(0xFFFFFF, describe(act));
    set_result(describe(act));
    run_action(act);
}

void task(void*)
{
    if (!reader::begin()) {
        ESP_LOGE(kTag, "NFC reader not found / failed to start");
        vTaskDeleteWithCaps(nullptr);
        return;
    }
    {
        std::lock_guard lock{g_mutex};
        g_status.ready = true;
    }
    ESP_LOGI(kTag, "NFC reader ready");
    std::string last_uid;
    std::uint32_t last_ms = 0;
    for (;;) {
        reader::Card card;
        // i2c_quiet: the camera is starting on the same bus (core CLAUDE.md).
        if (!g_state->i2c_quiet.load(std::memory_order_relaxed) && reader::detect(card)) {
            // detect() uses REQA, so a card left on the reader stays halted
            // after we're done with it; the debounce only covers bounce.
            if (card.uid != last_uid || now_ms() - last_ms > 1500) handle_card(card);
            last_uid = card.uid;
            last_ms = now_ms();
            reader::release();
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

} // namespace

std::string str(const cJSON* o, const char* k)
{
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

int num(const cJSON* o, const char* k, int dflt)
{
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(v) ? v->valueint : dflt;
}

std::string json_of(cJSON* o)
{
    char* s = cJSON_PrintUnformatted(o);
    std::string out = s != nullptr ? s : "";
    cJSON_free(s);
    cJSON_Delete(o);
    return out;
}

void init(SharedState& state, const Hooks& hooks)
{
    g_state = &state;
    g_hooks = hooks;
    (void)spawn_task(task, "nfc", 10240, nullptr, 2, 0);
}

const Hooks& hooks()
{
    return g_hooks;
}

void run_action(const std::string& json)
{
    cJSON* a = cJSON_Parse(json.c_str());
    if (a == nullptr) return;
    run(a);
    cJSON_Delete(a);
}

std::string describe(const std::string& json)
{
    cJSON* a = cJSON_Parse(json.c_str());
    if (a == nullptr) return "?";
    std::string out = g_hooks.describe != nullptr ? g_hooks.describe(a) : std::string{};
    if (!out.empty()) {
        cJSON_Delete(a);
        return out;
    }
    static const char* const kFaces[] = {"Neutral", "Happy", "Sad", "Angry", "Doubt", "Sleepy"};
    const std::string kind = str(a, "a");
    if (kind == "play") {
        out = std::string{num(a, "x", 0) != 0 ? "Shuffle: " : "Play: "} + (!str(a, "t").empty() ? str(a, "t") : !str(a, "q").empty() ? str(a, "q") : str(a, "r"));
    } else if (kind == "shuffle") {
        out = "Shuffle music";
    } else if (kind == "dance") {
        out = "Dance";
    } else if (kind == "wave") {
        out = "Wave & greet";
    } else if (kind == "face") {
        out = std::string{"Face: "} + kFaces[std::clamp(num(a, "n", 0), 0, 5)];
    } else if (kind == "led") {
        out = "Lights on the back: " +
              (!str(a, "e").empty() ? str(a, "e") : !str(a, "th").empty() ? str(a, "th") : "#" + str(a, "c"));
    } else if (kind == "app") {
        out = "Open " + str(a, "n");
    } else if (kind == "say") {
        out = "Say: " + str(a, "s");
    } else if (kind == "ask") {
        out = "Ask: " + str(a, "s");
    } else {
        out = "?";
    }
    cJSON_Delete(a);
    return out;
}

void arm(const std::string& action, const std::string& label, bool write)
{
    std::lock_guard lock{g_mutex};
    g_arm = {};
    g_arm.armed = true;
    g_arm_action = action;
    g_arm_label = label;
    g_arm_write = write;
}

void cancel()
{
    std::lock_guard lock{g_mutex};
    g_arm = {};
}

ArmState arm_state()
{
    std::lock_guard lock{g_mutex};
    return g_arm;
}

Status status()
{
    std::lock_guard lock{g_mutex};
    return g_status;
}

void add_status(cJSON* r)
{
    const Status s = status();
    cJSON* n = cJSON_AddObjectToObject(r, "nfc");
    cJSON_AddBoolToObject(n, "ready", s.ready);
    cJSON_AddNumberToObject(n, "scans", s.scans);
    cJSON_AddStringToObject(n, "last_uid", s.last_uid.c_str());
    cJSON_AddStringToObject(n, "last_type", s.last_type.c_str());
    cJSON_AddStringToObject(n, "last_result", s.last_result.c_str());
}

} // namespace stackchan::app::nfc
