// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "nfc_cards.hpp"

#include <algorithm>
#include <cstdlib>
#include <mutex>

#include <esp_log.h>
#include <esp_timer.h>
#include <nvs.h>

#include "actions.hpp"
#include "app_launcher.hpp"
#include "led_screen.hpp"
#include "life.hpp"
#include "media_player.hpp"
#include "nfc_reader.hpp"
#include "nfc_remote.hpp"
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

// ---- my cards (NVS) --------------------------------------------------------------

constexpr const char* kNvsSpace = "nfc_cards";
constexpr const char* kNvsKey = "my";

std::mutex g_saved_mutex;
std::vector<Saved> g_saved; // g_saved_mutex
bool g_saved_loaded = false;

void load_saved_locked()
{
    if (g_saved_loaded) return;
    g_saved_loaded = true;
    nvs_handle_t h;
    if (nvs_open(kNvsSpace, NVS_READONLY, &h) != ESP_OK) return;
    std::size_t len = 0;
    if (nvs_get_blob(h, kNvsKey, nullptr, &len) == ESP_OK && len > 0 && len < 32 * 1024) {
        std::string buf(len, '\0');
        if (nvs_get_blob(h, kNvsKey, buf.data(), &len) == ESP_OK) {
            cJSON* arr = cJSON_ParseWithLength(buf.data(), len);
            const cJSON* e = nullptr;
            cJSON_ArrayForEach(e, arr)
            {
                Saved s{num(e, "i", 0), str(e, "l"), str(e, "a")};
                if (s.id > 0 && !s.action.empty()) g_saved.push_back(std::move(s));
            }
            cJSON_Delete(arr);
        }
    }
    nvs_close(h);
}

bool store_saved_locked()
{
    cJSON* arr = cJSON_CreateArray();
    for (const Saved& s : g_saved) {
        cJSON* e = cJSON_CreateObject();
        cJSON_AddNumberToObject(e, "i", s.id);
        cJSON_AddStringToObject(e, "l", s.label.c_str());
        cJSON_AddStringToObject(e, "a", s.action.c_str());
        cJSON_AddItemToArray(arr, e);
    }
    const std::string out = json_of(arr);
    nvs_handle_t h;
    if (nvs_open(kNvsSpace, NVS_READWRITE, &h) != ESP_OK) return false;
    const bool ok = nvs_set_blob(h, kNvsKey, out.data(), out.size()) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

std::string saved_action(int id)
{
    std::lock_guard lock{g_saved_mutex};
    load_saved_locked();
    for (const Saved& s : g_saved) {
        if (s.id == id) return s.action;
    }
    return {};
}

// ---- actions ---------------------------------------------------------------------

bool spoken(const cJSON* a)
{
    const std::string kind = str(a, "a");
    return kind == "say" || kind == "ask";
}

void run(const cJSON* a, int depth = 0)
{
    if (depth == 0) life::note(life::Event::Touch); // someone tapped a card
    if (g_hooks.run != nullptr && g_hooks.run(a)) return;
    const std::string kind = str(a, "a");
    if (kind == "seq") {
        if (depth > 2) return;
        // Speech last: music or a dance starting must not cut it off.
        const cJSON* steps = cJSON_GetObjectItemCaseSensitive(a, "s");
        const cJSON* s = nullptr;
        cJSON_ArrayForEach(s, steps)
        {
            if (!spoken(s)) run(s, depth + 1);
        }
        cJSON_ArrayForEach(s, steps)
        {
            if (spoken(s)) {
                run(s, depth + 1);
                break; // one request at a time: the assistant takes the first
            }
        }
    } else if (kind == "my") {
        if (depth > 2) return;
        const std::string act = saved_action(num(a, "i", 0));
        cJSON* inner = act.empty() ? nullptr : cJSON_Parse(act.c_str());
        if (inner == nullptr) {
            g_state->set_balloon_text("That card belongs to another robot (or was deleted)", 4000);
            return;
        }
        run(inner, depth + 1);
        cJSON_Delete(inner);
    } else if (kind == "vol") {
        media::set_volume(std::clamp(num(a, "v", 60), 0, 100) * 255 / 100);
    } else if (kind == "media") {
        const std::string c = str(a, "c");
        if (c == "stop") media::stop();
        else if (c == "next") media::next();
        else if (c == "pause" && media::active()) media::toggle_pause();
    } else if (kind == "play") {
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
                    media::play(std::move(queue), 0, -1, true); // true: a video shows its picture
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
        bool kept = false; // too big for the card: saved here, the card points to it
        if (write && !card.identified) {
            ok = false;
            why = "Couldn't read the card - try again";
        } else if (write) {
            ok = reader::write_text(std::string{kPrefix} + action, why);
            if (!ok && (why.rfind("Card too small", 0) == 0 || why.rfind("Action too big", 0) == 0)) {
                // Too much for this card: keep the action here (My cards) and
                // write a short reference to it instead.
                std::string keep_why;
                const int id = save(0, label, action, keep_why);
                if (id > 0) {
                    ok = reader::write_text(std::string{kPrefix} + "{\"a\":\"my\",\"i\":" + std::to_string(id) + "}", why);
                    kept = ok;
                    if (!ok) (void)remove(id);
                }
            }
        } else if (g_hooks.link != nullptr) {
            ok = g_hooks.link(card.uid, action, label, why);
        } else {
            ok = false;
            why = "This robot can only write cards";
        }
        finish_arm(ok, ok ? (write ? "Written! This card now: " : "Linked! This card now: ") + describe(action) +
                                    (kept ? " (too long for the card: kept in My cards, so it works on this robot only)" : "")
                              : why);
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
        vTaskDelay(pdMS_TO_TICKS(350)); // each look for a card costs ~30 ms of a core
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
    remote_init(state); // GET / POST /api/<tier>/nfc: the web page's NFC cards section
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
    run(a, 0);
    cJSON_Delete(a);
}

std::vector<Saved> saved()
{
    std::lock_guard lock{g_saved_mutex};
    load_saved_locked();
    return g_saved;
}

int save(int id, const std::string& label, const std::string& action, std::string& why)
{
    cJSON* parsed = cJSON_Parse(action.c_str());
    const bool valid = cJSON_IsObject(parsed) && !str(parsed, "a").empty();
    cJSON_Delete(parsed);
    if (!valid || action.size() > kMaxActionBytes) {
        why = valid ? "That's too much for one card" : "Not a card action";
        return 0;
    }
    // Before the lock: describing a card may read the saved ones.
    const std::string name = (label.empty() ? describe(action) : label).substr(0, 40);
    std::lock_guard lock{g_saved_mutex};
    load_saved_locked();
    auto it = std::find_if(g_saved.begin(), g_saved.end(), [id](const Saved& s) { return s.id == id; });
    if (id > 0 && it != g_saved.end()) {
        it->label = name;
        it->action = action;
    } else {
        if (g_saved.size() >= kMaxSaved) {
            why = "My cards is full: delete one first";
            return 0;
        }
        id = 1;
        for (const Saved& s : g_saved) id = std::max(id, s.id + 1);
        g_saved.push_back({id, name, action});
    }
    if (!store_saved_locked()) {
        why = "Couldn't save it";
        return 0;
    }
    return id;
}

bool remove(int id)
{
    std::lock_guard lock{g_saved_mutex};
    load_saved_locked();
    const auto n = std::erase_if(g_saved, [id](const Saved& s) { return s.id == id; });
    return n > 0 && store_saved_locked();
}

std::string combine(const std::vector<std::string>& steps)
{
    if (steps.size() == 1) return steps.front();
    cJSON* arr = cJSON_CreateArray();
    for (const std::string& s : steps) {
        cJSON* a = cJSON_Parse(s.c_str());
        if (a == nullptr) continue;
        if (str(a, "a") == "seq") { // flatten
            cJSON* inner = cJSON_DetachItemFromObjectCaseSensitive(a, "s");
            while (cJSON* x = cJSON_DetachItemFromArray(inner, 0)) cJSON_AddItemToArray(arr, x);
            cJSON_Delete(inner);
            cJSON_Delete(a);
        } else {
            cJSON_AddItemToArray(arr, a);
        }
    }
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "a", "seq");
    cJSON_AddItemToObject(o, "s", arr);
    return json_of(o);
}

namespace {

std::string describe_one(const cJSON* a)
{
    std::string out = g_hooks.describe != nullptr ? g_hooks.describe(a) : std::string{};
    if (!out.empty()) return out;
    static const char* const kFaces[] = {"Neutral", "Happy", "Sad", "Angry", "Doubt", "Sleepy"};
    const std::string kind = str(a, "a");
    if (kind == "seq") {
        const cJSON* s = nullptr;
        cJSON_ArrayForEach(s, cJSON_GetObjectItemCaseSensitive(a, "s"))
        {
            out += (out.empty() ? "" : " + ") + describe_one(s);
        }
        if (out.empty()) out = "?";
    } else if (kind == "my") {
        const int id = num(a, "i", 0);
        out = "?";
        for (const Saved& s : saved()) {
            if (s.id == id) out = s.label;
        }
    } else if (kind == "vol") {
        out = "Volume " + std::to_string(std::clamp(num(a, "v", 60), 0, 100)) + "%";
    } else if (kind == "media") {
        const std::string c = str(a, "c");
        out = c == "stop" ? "Stop playing" : c == "next" ? "Next song" : "Pause / resume";
    } else if (kind == "play") {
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
        out = "Lights: " +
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
    return out;
}

} // namespace

std::string describe(const std::string& json)
{
    cJSON* a = cJSON_Parse(json.c_str());
    if (a == nullptr) return "?";
    std::string out = describe_one(a);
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
