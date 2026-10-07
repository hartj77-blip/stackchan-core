// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// The player on the remote API (testing without touching the robot):
//   POST /api/<tier>/play {"ref", "title"?, "video"?, "start_ms"?, "shuffle"?}
//        an "sd:" folder / song queues like the Music app; other refs play alone
//   POST /api/<tier>/control {"action": "pause|stop|next|prev|seek|volume", "ms", "value"}
//   GET  /api/<tier>/status  gains "media" (media::add_status)

#include "media_remote.hpp"

#include <string>

#include <cJSON.h>

#include "media_player.hpp"
#include "player_screen.hpp"
#include "remote.hpp"
#include "sd_music.hpp"
#include "worker.hpp"

namespace stackchan::app::media {

namespace {

using remote::bad;
using remote::ok;
using remote::read_body;

esp_err_t h_play(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    if (root == nullptr) return bad(req, "json body required");
    const cJSON* ref = cJSON_GetObjectItemCaseSensitive(root, "ref");
    const cJSON* title = cJSON_GetObjectItemCaseSensitive(root, "title");
    const cJSON* video = cJSON_GetObjectItemCaseSensitive(root, "video");
    const cJSON* start = cJSON_GetObjectItemCaseSensitive(root, "start_ms");
    const bool shuffle = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "shuffle"));
    if (!cJSON_IsString(ref)) {
        cJSON_Delete(root);
        return bad(req, "ref required");
    }
    const std::string r = ref->valuestring;
    if (r.rfind(sd_music::kPrefix, 0) == 0) {
        worker::submit([r, shuffle] {
            std::string why;
            (void)sd_music::play(r, shuffle, why);
        });
    } else {
        play({{r, cJSON_IsString(title) ? title->valuestring : r}}, 0, cJSON_IsNumber(start) ? start->valueint : -1,
             !cJSON_IsFalse(video));
        media_ui::open_player();
    }
    cJSON_Delete(root);
    return ok(req);
}

esp_err_t h_control(httpd_req_t* req)
{
    cJSON* root = cJSON_Parse(read_body(req).c_str());
    if (root == nullptr) return bad(req, "json body required");
    const cJSON* a = cJSON_GetObjectItemCaseSensitive(root, "action");
    const cJSON* ms = cJSON_GetObjectItemCaseSensitive(root, "ms");
    const cJSON* val = cJSON_GetObjectItemCaseSensitive(root, "value");
    const std::string action = cJSON_IsString(a) ? a->valuestring : "";
    bool handled = true;
    if (action == "pause") toggle_pause();
    else if (action == "stop") stop();
    else if (action == "next") next();
    else if (action == "prev") previous();
    else if (action == "seek" && cJSON_IsNumber(ms)) seek_to(static_cast<std::uint32_t>(ms->valuedouble));
    else if (action == "volume" && cJSON_IsNumber(val)) set_volume(val->valueint);
    else handled = false;
    cJSON_Delete(root);
    return handled ? ok(req) : bad(req, "unknown action");
}

void status_extra(cJSON* r)
{
    add_status(r);
}

} // namespace

void add_status(cJSON* r)
{
    const Status st = status();
    static const char* const kStates[] = {"idle", "connecting", "buffering", "playing", "paused", "error"};
    cJSON* m = cJSON_AddObjectToObject(r, "media");
    cJSON_AddStringToObject(m, "state", kStates[static_cast<int>(st.state)]);
    cJSON_AddStringToObject(m, "title", st.title.c_str());
    cJSON_AddStringToObject(m, "artist", st.artist.c_str());
    cJSON_AddStringToObject(m, "album", st.meta.album.c_str());
    cJSON_AddBoolToObject(m, "favorite", st.meta.favorite);
    cJSON_AddStringToObject(m, "ref", st.ref.c_str());
    cJSON_AddStringToObject(m, "error", st.error.c_str());
    cJSON_AddNumberToObject(m, "position_ms", st.position_ms);
    cJSON_AddNumberToObject(m, "duration_ms", st.duration_ms);
    cJSON_AddNumberToObject(m, "queue_index", static_cast<double>(st.queue_index));
    cJSON_AddNumberToObject(m, "queue_size", static_cast<double>(st.queue_size));
    cJSON_AddBoolToObject(m, "video", st.video);
    cJSON_AddNumberToObject(m, "volume", volume());
    cJSON_AddNumberToObject(m, "frames_shown", st.frames_shown);
    cJSON_AddNumberToObject(m, "frames_dropped", st.frames_dropped);
    cJSON_AddNumberToObject(m, "frames_overflow", st.frames_overflow);
    cJSON_AddNumberToObject(m, "frames_queued", st.frames_queued);
    cJSON_AddNumberToObject(m, "head_pauses", media_ui::head_pauses());
    cJSON_AddNumberToObject(m, "bar_seeks", media_ui::bar_seeks());
}

void remote_init()
{
    remote::add_route({"play", HTTP_POST, h_play});
    remote::add_route({"control", HTTP_POST, h_control});
    remote::set_status_extra(status_extra);
}

} // namespace stackchan::app::media
