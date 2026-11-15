// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "nfc_remote.hpp"

#include <array>
#include <cstring>
#include <string>

#include <cJSON.h>
#include <esp_http_server.h>

#include "app_launcher.hpp"
#include "led_screen.hpp"
#include "nfc_cards.hpp"
#include "nfc_screen.hpp"
#include "remote.hpp"
#include "screens.hpp"
#include "sd_card.hpp"
#include "sd_tags.hpp"

namespace stackchan::app::nfc {

namespace {

SharedState* g_state = nullptr;

// The names in a folder of the card: its sub-folders (music: albums) or the
// files the player plays (videos), at most `max`.
void add_names(cJSON* root, const char* key, const char* dir, bool folders, int max)
{
    cJSON* arr = cJSON_AddArrayToObject(root, key);
    if (!sd::mounted()) return;
    const auto entries = sd::list(dir);
    if (!entries) return;
    for (const auto& e : *entries) {
        if (max <= 0) break;
        if (e.name.empty() || e.name[0] == '.') continue;
        if (e.dir != folders && !(e.dir && !folders)) continue;
        if (!e.dir && !sd_music::tags::is_audio(e.name)) continue;
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", e.name.c_str());
        cJSON_AddStringToObject(o, "ref", (std::string{"sd:"} + dir + "/" + e.name).c_str());
        cJSON_AddItemToArray(arr, o);
        --max;
    }
}

esp_err_t h_get(httpd_req_t* req)
{
    std::array<char, 32> query{};
    const bool full = httpd_req_get_url_query_str(req, query.data(), query.size()) == ESP_OK &&
                      std::strstr(query.data(), "full=1") != nullptr;
    cJSON* root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    add_status(root);
    const ArmState a = arm_state();
    cJSON* arm = cJSON_AddObjectToObject(root, "card");
    cJSON_AddBoolToObject(arm, "waiting", a.armed);
    cJSON_AddBoolToObject(arm, "done", a.done);
    cJSON_AddBoolToObject(arm, "ok", a.ok);
    cJSON_AddStringToObject(arm, "message", a.message.c_str());
    cJSON* mine = cJSON_AddArrayToObject(root, "saved");
    for (const Saved& s : saved()) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", s.id);
        cJSON_AddStringToObject(o, "label", s.label.c_str());
        cJSON_AddStringToObject(o, "does", describe(s.action).c_str());
        cJSON_AddItemToObject(o, "action", cJSON_Parse(s.action.c_str()));
        cJSON_AddItemToArray(mine, o);
    }
    cJSON_AddNumberToObject(root, "saved_max", static_cast<double>(kMaxSaved));
    if (full) {
        cJSON* apps = cJSON_AddArrayToObject(root, "apps");
        for (const auto& app : launcher::apps()) {
            cJSON* o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "id", app.id.c_str());
            cJSON_AddStringToObject(o, "label", app.label.c_str());
            cJSON_AddItemToArray(apps, o);
        }
        cJSON* fx = cJSON_AddArrayToObject(root, "effects");
        for (const auto& e : led_ui::effect_names()) cJSON_AddItemToArray(fx, cJSON_CreateString(e.c_str()));
        cJSON* faces = cJSON_AddArrayToObject(root, "faces");
        for (const char* f : {"Neutral", "Happy", "Sad", "Angry", "Doubt", "Sleepy"}) {
            cJSON_AddItemToArray(faces, cJSON_CreateString(f));
        }
        cJSON_AddBoolToObject(root, "sd", sd::mounted());
        add_names(root, "music", sd::kMusic, true, 60);
        add_names(root, "videos", sd::kVideos, false, 60);
        cJSON_AddBoolToObject(root, "can_link", hooks().link != nullptr);
    }
    return remote::send_json(req, root);
}

esp_err_t h_post(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(remote::read_body(req).c_str());
    if (root == nullptr) return remote::bad(req, "bad json");
    const std::string op = str(root, "op");
    const std::string label = str(root, "label");
    std::string action;
    if (const cJSON* a = cJSON_GetObjectItemCaseSensitive(root, "action"); cJSON_IsObject(a)) {
        char* s = cJSON_PrintUnformatted(a);
        if (s != nullptr) action = s;
        cJSON_free(s);
    }
    const int id = num(root, "id", 0);
    cJSON_Delete(root);

    const bool needs_action = op == "try" || op == "write" || op == "save";
    if (needs_action && (action.empty() || action.size() > kMaxActionBytes)) {
        return remote::bad(req, action.empty() ? "no action" : "that's too much for one card");
    }
    if (op == "try") {
        run_action(action);
    } else if (op == "write") {
        if (!status().ready) return remote::bad(req, "the NFC reader isn't ready");
        g_state->screen_wake.store(true);
        screens::close_all();
        nfc_ui::start_card(action, true); // "Hold card" on the robot's screen too
    } else if (op == "cancel") {
        cancel();
        screens::close_all();
    } else if (op == "save") {
        std::string why;
        const int saved_id = save(id, label, action, why);
        if (saved_id == 0) return remote::bad(req, why.c_str());
        cJSON* out = cJSON_CreateObject();
        cJSON_AddBoolToObject(out, "ok", true);
        cJSON_AddNumberToObject(out, "id", saved_id);
        return remote::send_json(req, out);
    } else if (op == "delete") {
        if (!remove(id)) return remote::bad(req, "no such card");
    } else {
        return remote::bad(req, "op: try | write | cancel | save | delete");
    }
    return remote::ok(req);
}

} // namespace

void remote_init(SharedState& state)
{
    g_state = &state;
    remote::add_route({"nfc", HTTP_GET, h_get});
    remote::add_route({"nfc", HTTP_POST, h_post});
}

} // namespace stackchan::app::nfc
