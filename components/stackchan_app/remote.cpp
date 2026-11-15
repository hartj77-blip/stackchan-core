// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "remote.hpp"
#include "senses.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_app_desc.h>
#include <esp_partition.h>
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
#include <esp_core_dump.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <functional>
#include <memory>
#include <mutex>
#include <optional>

#include <M5Unified.h>
#include <cJSON.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_http_server.h>
#include <esp_timer.h>
#include <esp_log.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <config_service/config_service.hpp>
#include <wifi_config_service/wifi_config_service.hpp>

#include "actions.hpp"
#include "app_launcher.hpp"
#include "bluetooth.hpp"
#include "head.hpp"
#include "head_screen.hpp"
#include "hud.hpp"
#include "input.hpp"
#include "life.hpp"
#include "quick_panel.hpp"
#include "settings_screen.hpp"
#include "ui_theme/theme.hpp"
#include "led_screen.hpp"
#include "render_task.hpp"
#include "screens.hpp"
#include "log_ring.hpp"
#include "tier.hpp"
#include "tools.hpp"
#include "worker.hpp"

namespace stackchan::app::remote {

namespace {

constexpr const char* kTag = "remote";
SharedState* g_state = nullptr;
std::vector<Route> g_extra;            // the tier's routes, added at boot
void (*g_status_extra)(cJSON*) = nullptr;

} // namespace

std::string read_body(httpd_req_t* req)
{
    std::string body;
    if (req->content_len <= 0 || req->content_len > 4096) return body;
    body.resize(req->content_len);
    std::size_t got = 0;
    while (got < body.size()) {
        const int r = httpd_req_recv(req, body.data() + got, body.size() - got);
        if (r <= 0) return {};
        got += static_cast<std::size_t>(r);
    }
    return body;
}

esp_err_t send_json(httpd_req_t* req, cJSON* root)
{
    char* s = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    const esp_err_t err = httpd_resp_sendstr(req, s);
    cJSON_free(s);
    cJSON_Delete(root);
    return err;
}

esp_err_t ok(httpd_req_t* req)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, R"({"ok":true})");
}

esp_err_t bad(httpd_req_t* req, const char* msg)
{
    httpd_resp_set_status(req, "400 Bad Request");
    cJSON* r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", false);
    cJSON_AddStringToObject(r, "error", msg);
    return send_json(req, r);
}

namespace {

// POST /api/<tier>/open {"app": "leds|head|settings|quick|launcher|face|<an app or place id>", "page"}
// The tier's own screens (and pages) first: tier::Hooks::open.
esp_err_t h_open(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    const cJSON* a = root ? cJSON_GetObjectItemCaseSensitive(root, "app") : nullptr;
    const std::string app = cJSON_IsString(a) ? a->valuestring : "";
    const cJSON* pg = root ? cJSON_GetObjectItemCaseSensitive(root, "page") : nullptr;
    const std::string page = cJSON_IsString(pg) ? pg->valuestring : "";
    cJSON_Delete(root);
    g_state->screen_wake.store(true); // remote UI calls light a sleeping screen
    // Like the assistant's open_app: from the face, so nothing is left
    // hidden underneath and Back from it goes to the face.
    screens::close_all();
    if (const auto& t = tier::get(); t.open != nullptr && t.open(app, page)) return ok(req);
    if (app == "leds") led_ui::open();
    else if (app == "head") head_ui::open();
    else if (app == "settings") settings::open();
    else if (app == "quick") quick_panel::open();
    else if (app == "launcher") launcher::open();
    else if (app == "face") screens::close_all();
    else if (!launcher::open_id(app)) return bad(req, "unknown app");
    return ok(req);
}

// GET /api/<tier>/coredump - the last panic's core dump (ELF), if the
// firmware was built with CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH. Decode with
// `espcoredump.py info_corefile -t raw -c dump.bin build-cores3/<project>.elf`.
esp_err_t h_coredump(httpd_req_t* req)
{
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
    std::size_t addr = 0, size = 0;
    if (esp_core_dump_image_get(&addr, &size) != ESP_OK || size == 0) return bad(req, "no core dump");
    const esp_partition_t* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
    if (part == nullptr) return bad(req, "no coredump partition");
    httpd_resp_set_type(req, "application/octet-stream");
    std::vector<std::uint8_t> buf(2048);
    for (std::size_t off = 0; off < size; off += buf.size()) {
        const std::size_t n = std::min(buf.size(), size - off);
        if (esp_partition_read(part, addr - part->address + off, buf.data(), n) != ESP_OK) break;
        if (httpd_resp_send_chunk(req, reinterpret_cast<const char*>(buf.data()), static_cast<ssize_t>(n)) != ESP_OK) return ESP_FAIL;
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
#else
    return bad(req, "core dumps are off in this build");
#endif
}

// POST /api/<tier>/theme {"name": "default|mac|winxp|terminal", "dark": bool} (old names aqua / luna work too)
// Live, not saved (Settings saves). "dark" forces Aqua's Graphite for a test.
esp_err_t h_theme(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    const cJSON* n = root ? cJSON_GetObjectItemCaseSensitive(root, "name") : nullptr;
    const cJSON* d = root ? cJSON_GetObjectItemCaseSensitive(root, "dark") : nullptr;
    std::string name = cJSON_IsString(n) ? n->valuestring : "";
    const bool has_dark = cJSON_IsBool(d), dark = cJSON_IsTrue(d);
    cJSON_Delete(root);
    for (auto& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (name == "aqua") name = "mac";
    if (name == "luna" || name == "xp") name = "winxp";
    if (!name.empty()) {
        int id = -1;
        for (int i = 0; i < ui::kThemeCount; ++i) {
            std::string t = ui::theme_name(static_cast<ui::ThemeId>(i));
            for (auto& ch : t) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (t == name) id = i;
        }
        if (id < 0) return bad(req, "unknown theme");
        ui::set_theme(static_cast<ui::ThemeId>(id));
    }
    if (has_dark) ui::force_dark(dark ? 1 : 0);
    else if (!name.empty()) ui::force_dark(-1); // a plain theme switch lets the clock decide again
    g_state->screen_wake.store(true);
    return ok(req);
}

// POST /api/<tier>/tap {"x": n, "y": n}  and  /api/<tier>/swipe {"dx": n, "dy": n}
esp_err_t h_touch(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    if (root == nullptr) return bad(req, "json body required");
    auto num = [&](const char* k) {
        const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, k);
        return cJSON_IsNumber(v) ? v->valueint : 0;
    };
    g_state->screen_wake.store(true);
    // The finger's router: {"x", "y"} is where it came down (swipe: the start).
    if (std::strstr(req->uri, "swipe") != nullptr) input::swipe(num("x"), num("y"), num("dx"), num("dy"));
    else input::tap(num("x"), num("y"));
    cJSON_Delete(root);
    return ok(req);
}

// POST /api/<tier>/drag {"points": [[x, y], ...]} - a live drag on the top
// screen: press at the first point, move through the rest, release at the
// last (a finger on a slider or the head pad). ~40 ms between points.
esp_err_t h_drag(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    if (root == nullptr) return bad(req, "json body required");
    std::vector<std::pair<int, int>> pts;
    const cJSON* p = nullptr;
    cJSON_ArrayForEach(p, cJSON_GetObjectItemCaseSensitive(root, "points"))
    {
        const cJSON* x = cJSON_GetArrayItem(p, 0);
        const cJSON* y = cJSON_GetArrayItem(p, 1);
        if (cJSON_IsNumber(x) && cJSON_IsNumber(y) && pts.size() < 100) pts.emplace_back(x->valueint, y->valueint);
    }
    cJSON_Delete(root);
    if (pts.empty()) return bad(req, "points required");
    g_state->screen_wake.store(true);
    // Not a drag from the touch-down point: offered once the finger has moved,
    // like demo_loop does (the player's slides).
    std::size_t i = 1;
    if (!screens::handle_press(pts.front().first, pts.front().second)) {
        if (pts.size() < 2 || !screens::handle_move(pts[0].first, pts[0].second, pts[1].first, pts[1].second)) {
            return bad(req, "no screen takes a drag there");
        }
        i = 2;
    }
    for (; i < pts.size(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(40));
        screens::handle_drag(pts[i].first, pts[i].second);
    }
    screens::handle_release(pts.back().first, pts.back().second);
    return ok(req);
}

// POST /api/<tier>/head {mode?: off|random|locked, yaw?, pitch?,
//                         preset?: center|up|down|left|right,
//                         save_home?: rest|wake, go_home?: rest|wake}
// A pose or preset is a user move (it locks the head, like the Head app).
// Answers the resulting state.
esp_err_t h_head(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    if (root == nullptr) root = cJSON_CreateObject();
    auto str = [&](const char* k) {
        const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, k);
        return std::string{cJSON_IsString(v) ? v->valuestring : ""};
    };
    const std::string mode = str("mode"), preset = str("preset");
    if (mode == "off") head::set_mode(head::Mode::Off);
    else if (mode == "random") head::set_mode(head::Mode::Random);
    else if (mode == "locked") head::set_mode(head::Mode::Locked);
    bool moved = true;
    if (preset == "center") moved = head::look(head::Preset::Center, head::Source::User);
    else if (preset == "up") moved = head::look(head::Preset::Up, head::Source::User);
    else if (preset == "down") moved = head::look(head::Preset::Down, head::Source::User);
    else if (preset == "left") moved = head::look(head::Preset::Left, head::Source::User);
    else if (preset == "right") moved = head::look(head::Preset::Right, head::Source::User);
    const cJSON* yaw = cJSON_GetObjectItemCaseSensitive(root, "yaw");
    const cJSON* pitch = cJSON_GetObjectItemCaseSensitive(root, "pitch");
    if (cJSON_IsNumber(yaw) || cJSON_IsNumber(pitch)) {
        moved = head::set_pose(cJSON_IsNumber(yaw) ? static_cast<float>(yaw->valuedouble) : head::yaw(),
                               cJSON_IsNumber(pitch) ? static_cast<float>(pitch->valuedouble) : head::pitch(),
                               head::Source::User);
    }
    // Home points: {"save_home": "rest|wake"} saves the pose now, {"go_home": ...} goes there.
    auto which = [](const std::string& s) { return s == "wake" ? head::Home::Wake : head::Home::Rest; };
    if (const std::string s = str("save_home"); !s.empty()) head::set_home(which(s), head::Pose{head::yaw(), head::pitch()});
    if (const std::string g = str("go_home"); !g.empty()) moved = head::go_home(which(g));
    cJSON_Delete(root);
    cJSON* r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", moved);
    cJSON_AddStringToObject(r, "mode", head::mode_name(head::mode()));
    cJSON_AddBoolToObject(r, "ready", head::ready());
    cJSON_AddBoolToObject(r, "paused_for_audio", head::paused_for_audio());
    cJSON_AddNumberToObject(r, "yaw", head::yaw());
    cJSON_AddNumberToObject(r, "pitch", head::pitch());
    for (const auto h : {head::Home::Rest, head::Home::Wake}) {
        const char* key = h == head::Home::Rest ? "rest" : "wake";
        if (const auto p = head::home(h)) {
            cJSON* o = cJSON_AddObjectToObject(r, key);
            cJSON_AddNumberToObject(o, "yaw", p->yaw);
            cJSON_AddNumberToObject(o, "pitch", p->pitch);
        } else {
            cJSON_AddNullToObject(r, key);
        }
    }
    return send_json(req, r);
}

// POST /api/<tier>/balloon {"text": "...", "hold_ms": n} - show text in the
// face's speech balloon, as an assistant reply would (tests wrapping/paging).
esp_err_t h_balloon(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    const cJSON* t = root ? cJSON_GetObjectItemCaseSensitive(root, "text") : nullptr;
    const cJSON* h = root ? cJSON_GetObjectItemCaseSensitive(root, "hold_ms") : nullptr;
    if (!cJSON_IsString(t)) {
        cJSON_Delete(root);
        return bad(req, "text required");
    }
    g_state->set_balloon_text(t->valuestring, cJSON_IsNumber(h) ? static_cast<std::uint32_t>(h->valuedouble) : 0);
    cJSON_Delete(root);
    return ok(req);
}

// GET /api/<tier>/leds -> {mode, palette, life: {...}, leds: ["RRGGBB", ...]}
// What the back ring is showing right now (it faces the wall), and the inner
// life that drives the "Alive" effect.
esp_err_t h_leds(httpd_req_t* req)
{
    cJSON* r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", true);
    cJSON_AddNumberToObject(r, "mode", g_state->led_mode.load());
    cJSON_AddNumberToObject(r, "palette", g_state->led_palette.load());
    cJSON_AddNumberToObject(r, "mic_level", g_state->mic_level.load());
    const life::Snapshot ls = life::snapshot();
    cJSON* l = cJSON_AddObjectToObject(r, "life");
    cJSON_AddNumberToObject(l, "energy", ls.energy);
    cJSON_AddNumberToObject(l, "arousal", ls.arousal);
    cJSON_AddNumberToObject(l, "social", ls.social);
    cJSON_AddNumberToObject(l, "mood", ls.mood);
    cJSON_AddNumberToObject(l, "health", ls.health);
    cJSON_AddBoolToObject(l, "asleep", ls.asleep);
    cJSON_AddBoolToObject(l, "talking", ls.talking);
    cJSON_AddNumberToObject(l, "blush", ls.blush);
    cJSON_AddNumberToObject(l, "perk", ls.perk);
    cJSON_AddNumberToObject(l, "sigh", ls.sigh);
    cJSON* arr = cJSON_AddArrayToObject(r, "leds");
    char hex[8];
    for (int i = 0; i < 12; ++i) {
        std::snprintf(hex, sizeof(hex), "%06X", static_cast<unsigned>(g_state->led_snapshot[i].load()));
        cJSON_AddItemToArray(arr, cJSON_CreateString(hex));
    }
    return send_json(req, r);
}

// POST /api/<tier>/life {event?: pet|touch|voice|sleep, hour?: 0..23 | -1}
// Testing the inner life: send an event, or pretend it's a given hour.
esp_err_t h_life(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    if (root == nullptr) return bad(req, "json body required");
    const cJSON* ev = cJSON_GetObjectItemCaseSensitive(root, "event");
    const std::string e = cJSON_IsString(ev) ? ev->valuestring : "";
    if (e == "pet") life::note(life::Event::Pet);
    else if (e == "touch") life::note(life::Event::Touch);
    else if (e == "voice") life::note(life::Event::Voice);
    else if (e == "sleep") life::test_sleep();
    const cJSON* hour = cJSON_GetObjectItemCaseSensitive(root, "hour");
    if (cJSON_IsNumber(hour)) life::set_test_hour(hour->valueint);
    cJSON_Delete(root);
    return ok(req);
}

// GET /api/<tier>/sensors -> light, proximity, motion and what auto
// brightness wants. POST /api/<tier>/senses {"event": pickup|shake|side|
// upright|knock2|near|lights_on} pretends a sensor event happened.
esp_err_t h_sensors(httpd_req_t* req)
{
    const senses::Reading s = senses::reading();
    cJSON* r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", true);
    cJSON_AddBoolToObject(r, "light_ok", s.light_ok);
    cJSON_AddBoolToObject(r, "imu_ok", s.imu_ok);
    cJSON_AddNumberToObject(r, "lux", s.lux);
    cJSON_AddNumberToObject(r, "prox", s.prox);
    cJSON_AddNumberToObject(r, "prox_base", s.prox_base);
    cJSON_AddBoolToObject(r, "near", s.near);
    cJSON_AddNumberToObject(r, "dark_ms", s.dark_ms);
    cJSON* a = cJSON_AddArrayToObject(r, "accel");
    cJSON_AddItemToArray(a, cJSON_CreateNumber(s.ax));
    cJSON_AddItemToArray(a, cJSON_CreateNumber(s.ay));
    cJSON_AddItemToArray(a, cJSON_CreateNumber(s.az));
    cJSON_AddNumberToObject(r, "activity", s.activity);
    cJSON_AddNumberToObject(r, "tilt_deg", s.tilt_deg);
    cJSON_AddStringToObject(r, "posture", s.posture == senses::Posture::OnSide    ? "on_side"
                                          : s.posture == senses::Posture::Upright ? "upright"
                                                                                  : "unknown");
    cJSON_AddBoolToObject(r, "auto_brightness", senses::auto_brightness());
    cJSON_AddNumberToObject(r, "auto_level", s.auto_level);
    cJSON_AddNumberToObject(r, "day_level", senses::day_level());
    return send_json(req, r);
}

// POST /api/<tier>/prompt {"text": "..."} — a typed turn to the assistant, as
// if spoken (the reply shows / speaks as usual). For testing.
esp_err_t h_prompt(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    const cJSON* t = root ? cJSON_GetObjectItemCaseSensitive(root, "text") : nullptr;
    if (!cJSON_IsString(t) || t->valuestring[0] == '\0') {
        cJSON_Delete(root);
        return bad(req, "text required");
    }
    g_state->request_prompt(t->valuestring);
    cJSON_Delete(root);
    return ok(req);
}

// POST /api/<tier>/listen — same as a pat on the head: open the listen gate.
// {"always": bool} sets the Listen switch instead (saved, like Settings).
esp_err_t h_listen(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    const cJSON* a = root ? cJSON_GetObjectItemCaseSensitive(root, "always") : nullptr;
    if (cJSON_IsBool(a)) {
        settings::set_listen_always(cJSON_IsTrue(a));
    } else {
        g_state->listen_request.store(true);
        g_state->screen_wake.store(true);
    }
    cJSON_Delete(root);
    return ok(req);
}

esp_err_t h_senses(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    const cJSON* ev = root ? cJSON_GetObjectItemCaseSensitive(root, "event") : nullptr;
    const bool known = cJSON_IsString(ev) && senses::simulate(ev->valuestring);
    cJSON_Delete(root);
    return known ? ok(req) : bad(req, "event: pickup|shake|side|upright|knock2|near|lights_on");
}

// POST /api/<tier>/tool {"name": "...", "args": {...}} — run a voice tool as
// Gemini would (its after-reply action runs straight away). For testing.
esp_err_t h_tool(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    const cJSON* n = root ? cJSON_GetObjectItemCaseSensitive(root, "name") : nullptr;
    if (!cJSON_IsString(n)) {
        cJSON_Delete(root);
        return bad(req, "name required");
    }
    const std::string name = n->valuestring;
    const cJSON* a = cJSON_GetObjectItemCaseSensitive(root, "args");
    char* args = a ? cJSON_PrintUnformatted(a) : nullptr;
    std::string args_json = args ? args : "{}";
    cJSON_free(args);
    cJSON_Delete(root);

    // Tools can take a few seconds; the worker has the stack for them.
    struct Job {
        std::string name, args;
        std::optional<std::string> out;
        std::function<void()> after;
        SemaphoreHandle_t done = xSemaphoreCreateBinary();
        ~Job() { vSemaphoreDelete(done); }
    };
    auto job = std::make_shared<Job>();
    job->name = name;
    job->args = args_json;
    if (!worker::submit([job] {
            job->out = tools::dispatch(job->name, job->args, job->after);
            if (job->after) job->after();
            xSemaphoreGive(job->done);
        }) ||
        xSemaphoreTake(job->done, pdMS_TO_TICKS(25000)) != pdTRUE) {
        return bad(req, "timed out");
    }
    if (!job->out) return bad(req, "not a tool");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, job->out->c_str());
}

// GET /api/<tier>/status
esp_err_t h_status(httpd_req_t* req)
{
    cJSON* r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", true);
    if (g_status_extra != nullptr) g_status_extra(r); // the tier's own parts
    cJSON_AddBoolToObject(r, "screen_active", screens::active());
    cJSON_AddBoolToObject(r, "screen_asleep", g_state->screen_asleep.load());
    cJSON_AddNumberToObject(r, "screen_sleep_min", g_state->screen_sleep_min.load());
    cJSON_AddNumberToObject(r, "screens", screens::depth()); // 0 = the face; the launcher counts
    cJSON_AddStringToObject(r, "theme", ui::theme_name(ui::theme())); // as shown (a remote /theme isn't saved)
    static const char* const kConv[] = {"disabled", "waiting_wifi", "connecting", "listening",
                                        "thinking", "speaking",     "reconnecting", "error", "standby"};
    cJSON_AddStringToObject(r, "conversation", kConv[static_cast<int>(g_state->conversation_status.load())]);
    cJSON_AddBoolToObject(r, "mic_released", g_state->audio_released.load());
    cJSON_AddBoolToObject(r, "listen_always", g_state->listen_always.load());
    cJSON_AddNumberToObject(r, "listen_opens", g_state->listen_opens.load());
    cJSON_AddNumberToObject(r, "mic_chunks_sent", g_state->mic_chunks_sent.load());
    {
        cJSON* log = cJSON_AddArrayToObject(r, "conv_log");
        for (const auto& e : g_state->conv_log()) cJSON_AddItemToArray(log, cJSON_CreateString(e.c_str()));
    }
    {
        const auto left = static_cast<std::int32_t>(g_state->listen_until_ms.load() -
                                                    static_cast<std::uint32_t>(esp_timer_get_time() / 1000));
        cJSON_AddNumberToObject(r, "listen_ms_left", left > 0 ? left : 0);
    }
    cJSON_AddNumberToObject(r, "audio_hold", g_state->audio_hold.load());
    return send_json(req, r);
}

// POST /api/<tier>/bluetooth {"minutes": 5} — Bluetooth on for n minutes; 0 = off.
esp_err_t h_bluetooth(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    const cJSON* m = cJSON_GetObjectItem(root, "minutes");
    const int minutes = cJSON_IsNumber(m) ? m->valueint : -1;
    cJSON_Delete(root);
    if (minutes < 0 || minutes > 120) return bad(req, "minutes: 0..120");
    bluetooth::request(static_cast<std::uint32_t>(minutes));
    return ok(req);
}

// GET /api/<tier>/diag — heap per region and every task's stack: where it
// lives and its high-water mark (bytes never used). The RAM-budget check.
esp_err_t h_diag(httpd_req_t* req)
{
    cJSON* r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", true);
    // The assistant's last tool calls: what it asked for, what it got back.
    if (cJSON* calls = cJSON_Parse(tools::recent_calls_json().c_str())) {
        cJSON_AddItemToObject(r, "tool_calls", calls);
        // Why the last boot happened (esp_reset_reason: 1 power-on, 3 software,
        // 4 panic, 5 int wdt, 6 task wdt, 9 brownout).
        cJSON_AddNumberToObject(r, "reset_reason", static_cast<int>(esp_reset_reason()));
        // Which build is running (OTA can fall back to the other slot).
        const esp_app_desc_t* app = esp_app_get_description();
        cJSON_AddStringToObject(r, "build", (std::string(app->date) + " " + app->time).c_str());
    }
    auto region = [&](const char* name, std::uint32_t caps) {
        cJSON* o = cJSON_AddObjectToObject(r, name);
        cJSON_AddNumberToObject(o, "free", heap_caps_get_free_size(caps));
        cJSON_AddNumberToObject(o, "largest", heap_caps_get_largest_free_block(caps));
        cJSON_AddNumberToObject(o, "min", heap_caps_get_minimum_free_size(caps));
    };
    // What's saved in NVS right now (vs the live switches in SharedState).
    {
        const config::DeviceConfig cfg = config::load();
        cJSON* o = cJSON_AddObjectToObject(r, "saved");
        cJSON_AddBoolToObject(o, "ai_assistant", cfg.openai_enabled);
        cJSON_AddBoolToObject(o, "speak_replies", cfg.speak_replies);
        cJSON_AddBoolToObject(o, "listen_always", cfg.listen_always);
        cJSON* l = cJSON_AddObjectToObject(r, "live");
        cJSON_AddBoolToObject(l, "ai_assistant", g_state->voice_enabled.load());
        cJSON_AddBoolToObject(l, "speak_replies", g_state->speak_replies.load());
        cJSON_AddBoolToObject(l, "listen_always", g_state->listen_always.load());
    }
    region("internal", MALLOC_CAP_INTERNAL);
    region("dma", MALLOC_CAP_DMA);
    region("psram", MALLOC_CAP_SPIRAM);

    const UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    std::vector<TaskStatus_t> tasks(n);
#if configGENERATE_RUN_TIME_STATS
    // ?cpu=1: where the two cores' time went over the next second, per task
    // (percent of one core: the two IDLE tasks are what's left over). Needs
    // CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS in the tier's sdkconfig.
    std::vector<std::pair<TaskHandle_t, std::uint32_t>> before;
    std::uint32_t t0 = 0, t1 = 0;
    std::array<char, 16> query{};
    const bool cpu = httpd_req_get_url_query_str(req, query.data(), query.size()) == ESP_OK &&
                     std::strstr(query.data(), "cpu=1") != nullptr;
    if (cpu) {
        const UBaseType_t k = uxTaskGetSystemState(tasks.data(), n, &t0);
        for (UBaseType_t i = 0; i < k; ++i) before.emplace_back(tasks[i].xHandle, tasks[i].ulRunTimeCounter);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    const UBaseType_t got = uxTaskGetSystemState(tasks.data(), n, &t1);
#else
    const UBaseType_t got = uxTaskGetSystemState(tasks.data(), n, nullptr);
#endif
    cJSON* arr = cJSON_AddArrayToObject(r, "tasks");
    for (UBaseType_t i = 0; i < got; ++i) {
        const TaskStatus_t& t = tasks[i];
        cJSON* o = cJSON_CreateObject();
#if configGENERATE_RUN_TIME_STATS
        if (cpu && t1 != t0) {
            for (const auto& [handle, ran] : before) {
                if (handle != t.xHandle) continue;
                cJSON_AddNumberToObject(o, "cpu", static_cast<int>((t.ulRunTimeCounter - ran) * 1000.0 / (t1 - t0)) / 10.0);
            }
            cJSON_AddNumberToObject(o, "core", t.xCoreID > 1 ? -1 : static_cast<int>(t.xCoreID));
        }
#endif
        cJSON_AddStringToObject(o, "name", t.pcTaskName);
        cJSON_AddBoolToObject(o, "psram", esp_ptr_external_ram(t.pxStackBase));
        cJSON_AddNumberToObject(o, "free_stack", t.usStackHighWaterMark); // bytes on ESP-IDF
        cJSON_AddNumberToObject(o, "prio", t.uxCurrentPriority);
        cJSON_AddItemToArray(arr, o);
    }
    return send_json(req, r);
}

// GET /api/<tier>/log - the recent ESP_LOG output (text), for when no USB
// cable is on the robot.
esp_err_t h_log(httpd_req_t* req)
{
    const std::string t = log_ring::text();
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_send(req, t.data(), static_cast<ssize_t>(t.size()));
}

// GET /api/<tier>/screenshot.bmp — the current frame as a 24-bit BMP.
esp_err_t h_screenshot(httpd_req_t* req)
{
    std::vector<std::uint16_t> px;
    int w = 0, h = 0;
    if (!capture_screenshot(px, w, h)) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "no framebuffer");
    }
    const std::uint32_t row = static_cast<std::uint32_t>(w) * 3;
    const std::uint32_t size = 54 + row * static_cast<std::uint32_t>(h);
    std::array<std::uint8_t, 54> hdr{};
    auto put32 = [&](int off, std::uint32_t v) { std::memcpy(hdr.data() + off, &v, 4); };
    hdr[0] = 'B';
    hdr[1] = 'M';
    put32(2, size);
    put32(10, 54);
    put32(14, 40);
    put32(18, static_cast<std::uint32_t>(w));
    put32(22, static_cast<std::uint32_t>(-h)); // top-down
    hdr[26] = 1;
    hdr[28] = 24;
    put32(34, row * static_cast<std::uint32_t>(h));
    httpd_resp_set_type(req, "image/bmp");
    httpd_resp_send_chunk(req, reinterpret_cast<const char*>(hdr.data()), hdr.size());
    std::vector<std::uint8_t> line(row);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint16_t v = px[static_cast<std::size_t>(y * w + x)];
            v = static_cast<std::uint16_t>((v >> 8) | (v << 8)); // lgfx stores RGB565 byte-swapped
            line[x * 3 + 0] = static_cast<std::uint8_t>((v & 0x1F) << 3);
            line[x * 3 + 1] = static_cast<std::uint8_t>(((v >> 5) & 0x3F) << 2);
            line[x * 3 + 2] = static_cast<std::uint8_t>(((v >> 11) & 0x1F) << 3);
        }
        if (httpd_resp_send_chunk(req, reinterpret_cast<const char*>(line.data()), line.size()) != ESP_OK) {
            return ESP_FAIL;
        }
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
}

// GET /api/<tier>/robot - what a control panel shows (the web page's Remote
// control section): the switches, levels, face, head and apps, plus the
// tier's own status fields ("media", "nfc").
esp_err_t h_robot_get(httpd_req_t* req)
{
    auto pct = [](int level) { return (level * 100 + 127) / 255; };
    cJSON* r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", true);
    cJSON_AddBoolToObject(r, "ai", g_state->voice_enabled.load());
    cJSON_AddBoolToObject(r, "speak", g_state->speak_replies.load());
    cJSON_AddBoolToObject(r, "listen_always", g_state->listen_always.load());
    cJSON_AddBoolToObject(r, "web_search", g_state->web_search.load());
    cJSON_AddNumberToObject(r, "voice_volume", pct(g_state->voice_volume.load()));
    cJSON_AddNumberToObject(r, "brightness", pct(settings::day_backlight()));
    cJSON_AddNumberToObject(r, "face", g_state->expression.load());
    cJSON_AddStringToObject(r, "assistant", settings::assistant_status().c_str());
    cJSON_AddBoolToObject(r, "screen_asleep", g_state->screen_asleep.load());
    cJSON* h = cJSON_AddObjectToObject(r, "head");
    const ServoLimits lim = head::limits();
    cJSON_AddStringToObject(h, "mode", head::mode_name(head::mode()));
    cJSON_AddBoolToObject(h, "ready", head::ready());
    cJSON_AddBoolToObject(h, "paused_for_audio", head::paused_for_audio());
    cJSON_AddNumberToObject(h, "yaw", static_cast<int>(head::yaw()));
    cJSON_AddNumberToObject(h, "pitch", static_cast<int>(head::pitch()));
    cJSON_AddNumberToObject(h, "yaw_min", lim.yaw_min_deg);
    cJSON_AddNumberToObject(h, "yaw_max", lim.yaw_max_deg);
    cJSON_AddNumberToObject(h, "pitch_min", lim.pitch_min_deg);
    cJSON_AddNumberToObject(h, "pitch_max", lim.pitch_max_deg);
    cJSON* apps = cJSON_AddArrayToObject(r, "apps");
    for (const auto& a : launcher::apps()) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", a.id.c_str());
        cJSON_AddStringToObject(o, "label", a.label.c_str());
        cJSON_AddItemToArray(apps, o);
    }
    if (g_status_extra != nullptr) g_status_extra(r);
    return send_json(req, r);
}

// POST /api/<tier>/robot - any of: {"ai", "speak", "listen_always",
// "web_search": bool} (saved, like Settings), {"voice_volume", "brightness":
// 0..100}, {"face": 0..5}, {"gesture": "dance"|"wave"}, {"say": text} (the
// assistant says it, or a balloon when it's off), {"ask": text}, {"listen":
// true} (as a pat on the head).
esp_err_t h_robot_post(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    if (root == nullptr) return bad(req, "bad json");
    auto flag = [&](const char* k, void (*set)(bool)) {
        const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, k);
        if (cJSON_IsBool(v)) set(cJSON_IsTrue(v));
    };
    auto number = [&](const char* k) -> std::optional<int> {
        const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, k);
        return cJSON_IsNumber(v) ? std::optional<int>{v->valueint} : std::nullopt;
    };
    auto text = [&](const char* k) {
        const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, k);
        return std::string{cJSON_IsString(v) ? v->valuestring : ""};
    };
    flag("ai", settings::set_ai);
    flag("speak", settings::set_speak);
    flag("listen_always", settings::set_listen_always);
    flag("web_search", settings::set_web_search);
    if (const auto v = number("voice_volume")) settings::set_voice_volume(std::clamp(*v, 0, 100) * 255 / 100);
    if (const auto v = number("brightness")) settings::set_day_backlight(std::clamp(*v, 3, 100) * 255 / 100, true);
    if (const auto v = number("face")) g_state->expression.store(std::clamp(*v, 0, 5));
    const std::string gesture = text("gesture");
    bool done = true;
    if (gesture == "dance") done = actions::dance_async(*g_state);
    else if (gesture == "wave") done = actions::hello_async(*g_state);
    if (const std::string say = text("say"); !say.empty()) {
        if (g_state->voice_enabled.load()) g_state->request_prompt("Say exactly this, and nothing else: \"" + say + "\"");
        else g_state->set_balloon_text(say, 5000);
    }
    if (const std::string ask = text("ask"); !ask.empty()) {
        if (!g_state->voice_enabled.load()) done = false;
        else g_state->request_prompt(ask);
    }
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "listen"))) {
        g_state->listen_request.store(true);
        g_state->screen_wake.store(true);
    }
    cJSON_Delete(root);
    return done ? ok(req) : bad(req, "the robot is busy, or the assistant is off");
}

// The tier's token (else CONFIG_STACKCHAN_REMOTE_TOKEN), empty = open.
std::string_view token()
{
    const char* t = tier::get().remote_token;
    return (t != nullptr && t[0] != '\0') ? t : CONFIG_STACKCHAN_REMOTE_TOKEN;
}

// The token guards every route here: they can drive the robot (taps,
// prompts, tools) and show what's on its screen. Constant-time compare.
bool authorised(httpd_req_t* req)
{
    const std::string_view kToken = token();
    if (kToken.empty()) return true;
    std::array<char, 160> hdr{};
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr.data(), hdr.size()) != ESP_OK) return false;
    const std::string_view got{hdr.data()};
    constexpr std::string_view kPrefix = "Bearer ";
    if (got.size() != kPrefix.size() + kToken.size() || got.substr(0, kPrefix.size()) != kPrefix) return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < kToken.size(); ++i) {
        diff |= static_cast<unsigned char>(got[kPrefix.size() + i] ^ kToken[i]);
    }
    return diff == 0;
}

// ---- pairing: a browser gets the token by a tap on the robot ----------------
// The web page (served by the robot, so it can't carry the token itself) asks
// with POST /api/pair; the robot shows "Allow?" on its screen; whoever is
// standing at the robot taps Allow, and the page's poll (GET /api/pair?id=)
// gets the token once. No typing, and being on the Wi-Fi alone isn't enough.
enum class Pair { None, Waiting, Allowed, Denied };
std::mutex g_pair_mu;
Pair g_pair = Pair::None;         // g_pair_mu
std::string g_pair_id;            // g_pair_mu
std::uint32_t g_pair_until = 0;   // g_pair_mu: Waiting ends (ms), or Allowed's token may still be fetched
constexpr std::uint32_t kPairMs = 45000;

std::uint32_t pair_now()
{
    return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
}

void pair_answer(bool allow)
{
    std::lock_guard lock{g_pair_mu};
    if (g_pair != Pair::Waiting) return;
    g_pair = allow ? Pair::Allowed : Pair::Denied;
    g_pair_until = pair_now() + 15000;
}

class PairScreen final : public screens::Screen {
public:
    bool draw(avatar::RichCanvas& cv, std::uint32_t now) override
    {
        {
            std::lock_guard lock{g_pair_mu};
            if (g_pair == Pair::Waiting && static_cast<std::int32_t>(now - g_pair_until) > 0) g_pair = Pair::Denied;
            if (g_pair != Pair::Waiting) closing_ = true;
        }
        if (closing_) {
            closing_ = false;
            screens::remove(*this);
            return false;
        }
        if (!take_dirty()) return false;
        const ui::Skin& sk = ui::skin();
        sk.background(cv);
        screens::draw_header(cv, "Remote control", false);
        cv.setFont(sk.font(ui::Font::Title));
        cv.setTextSize(1);
        cv.setTextColor(ui::c565(cv, sk.ink(ui::Ink::Text)));
        cv.setTextDatum(lgfx::textdatum_t::middle_center);
        int y = screens::content_y() + 24;
        for (const auto& line : screens::wrap(cv, "A browser on your Wi-Fi wants to control me. Allow it?", screens::kW - 24, 4)) {
            cv.drawString(line.c_str(), screens::kW / 2, y);
            y += 24;
        }
        sk.button(cv, 6, kBtnY, kBtnW, kBtnH, "No", false);
        sk.button(cv, 6 + kBtnW + 4, kBtnY, kBtnW, kBtnH, "Allow", true);
        sk.finish(cv);
        return true;
    }
    void on_show() override { mark_dirty(); }
    void on_tap(int x, int y) override
    {
        if (y < kBtnY - 6) return;
        pair_answer(x >= screens::kW / 2);
    }
    bool on_back() override
    {
        pair_answer(false);
        return false;
    }

private:
    static constexpr int kBtnW = 152, kBtnH = 52, kBtnY = 180;
    bool closing_ = false;
};
PairScreen g_pair_screen;

esp_err_t h_pair_post(httpd_req_t* req)
{
    httpd_resp_set_type(req, "application/json");
    if (token().empty()) return httpd_resp_sendstr(req, R"({"ok":true,"state":"open"})");
    if (!tier::get().pairing) return httpd_resp_sendstr(req, R"({"ok":true,"state":"typed"})"); // this tier wants it typed
    std::string id;
    {
        std::lock_guard lock{g_pair_mu};
        std::array<char, 20> hex{};
        std::snprintf(hex.data(), hex.size(), "%08lx%08lx", static_cast<unsigned long>(esp_random()),
                      static_cast<unsigned long>(esp_random()));
        g_pair_id = hex.data();
        g_pair = Pair::Waiting;
        g_pair_until = pair_now() + kPairMs;
        id = g_pair_id;
    }
    g_state->screen_wake.store(true);
    screens::remove(g_pair_screen);
    screens::push(g_pair_screen);
    const std::string body = R"({"ok":true,"state":"waiting","id":")" + id + R"("})";
    return httpd_resp_sendstr(req, body.c_str());
}

esp_err_t h_pair_get(httpd_req_t* req)
{
    std::array<char, 48> query{};
    std::array<char, 24> id{};
    httpd_resp_set_type(req, "application/json");
    if (httpd_req_get_url_query_str(req, query.data(), query.size()) != ESP_OK ||
        httpd_query_key_value(query.data(), "id", id.data(), id.size()) != ESP_OK) {
        return httpd_resp_sendstr(req, R"({"ok":false,"state":"denied"})");
    }
    std::lock_guard lock{g_pair_mu};
    if (g_pair == Pair::None || g_pair_id != id.data()) return httpd_resp_sendstr(req, R"({"ok":false,"state":"denied"})");
    if (g_pair == Pair::Waiting) return httpd_resp_sendstr(req, R"({"ok":true,"state":"waiting"})");
    const bool allowed = g_pair == Pair::Allowed;
    g_pair = Pair::None; // answered once
    g_pair_id.clear();
    if (!allowed) return httpd_resp_sendstr(req, R"({"ok":true,"state":"denied"})");
    const std::string body = R"({"ok":true,"state":"allowed","token":")" + std::string{token()} + R"("})";
    return httpd_resp_sendstr(req, body.c_str());
}

// Each route's real handler rides in user_ctx.
esp_err_t guarded(httpd_req_t* req)
{
    if (!authorised(req)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_hdr(req, "WWW-Authenticate", "Bearer");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, R"({"ok":false,"error":"token required"})");
    }
    const auto handler = reinterpret_cast<esp_err_t (*)(httpd_req_t*)>(req->user_ctx);
    return handler(req);
}

void register_routes(httpd_handle_t server)
{
    static const Route kCore[] = {
        {"open", HTTP_POST, h_open},         {"theme", HTTP_POST, h_theme},
        {"coredump", HTTP_GET, h_coredump},  {"tap", HTTP_POST, h_touch},
        {"swipe", HTTP_POST, h_touch},       {"drag", HTTP_POST, h_drag},
        {"head", HTTP_POST, h_head},         {"leds", HTTP_GET, h_leds},
        {"life", HTTP_POST, h_life},         {"sensors", HTTP_GET, h_sensors},
        {"senses", HTTP_POST, h_senses},     {"prompt", HTTP_POST, h_prompt},
        {"listen", HTTP_POST, h_listen},     {"balloon", HTTP_POST, h_balloon},
        {"status", HTTP_GET, h_status},      {"diag", HTTP_GET, h_diag},
        {"bluetooth", HTTP_POST, h_bluetooth}, {"tool", HTTP_POST, h_tool},
        {"screenshot.bmp", HTTP_GET, h_screenshot}, {"log", HTTP_GET, h_log},
        {"robot", HTTP_GET, h_robot_get},    {"robot", HTTP_POST, h_robot_post},
    };
    // httpd keeps the uri pointer: the full paths live here for good.
    static std::deque<std::string> uris;
    const std::string prefix = std::string{"/api/"} + tier::get().name + "/";
    auto reg = [&](const Route& r) {
        uris.push_back(prefix + r.suffix);
        httpd_uri_t g{};
        g.uri = uris.back().c_str();
        g.method = r.method;
        g.handler = guarded;
        g.user_ctx = reinterpret_cast<void*>(r.handler);
        if (httpd_register_uri_handler(server, &g) != ESP_OK) ESP_LOGW(kTag, "could not register %s", g.uri);
    };
    for (const auto& r : kCore) reg(r);
    for (const auto& r : g_extra) reg(r);
    // Which tier this is, for the web page (it can't know the /api/<tier>/
    // prefix otherwise). No token: it names the firmware, nothing more.
    httpd_uri_t which{};
    which.uri = "/api/tier";
    which.method = HTTP_GET;
    which.handler = [](httpd_req_t* req) {
        httpd_resp_set_type(req, "application/json");
        const std::string body = std::string{R"({"tier":")"} + tier::get().name + R"(","token":)" +
                                 (token().empty() ? "false" : "true") + "}";
        return httpd_resp_sendstr(req, body.c_str());
    };
    if (httpd_register_uri_handler(server, &which) != ESP_OK) ESP_LOGW(kTag, "could not register /api/tier");
    for (const auto& [method, handler] : {std::pair{HTTP_POST, &h_pair_post}, std::pair{HTTP_GET, &h_pair_get}}) {
        httpd_uri_t pair{};
        pair.uri = "/api/pair";
        pair.method = method;
        pair.handler = handler;
        if (httpd_register_uri_handler(server, &pair) != ESP_OK) ESP_LOGW(kTag, "could not register /api/pair");
    }
    if (token().empty()) ESP_LOGW(kTag, "no token: the remote API is open to the LAN");
    ESP_LOGI(kTag, "remote API ready at %s*", prefix.c_str());
}

} // namespace

void init(SharedState& state)
{
    g_state = &state;
    wifi_config::set_extra_routes(register_routes);
}

void add_route(const Route& route)
{
    g_extra.push_back(route);
}

void set_status_extra(void (*fill)(cJSON* status))
{
    g_status_extra = fill;
}

} // namespace stackchan::app::remote
