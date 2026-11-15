// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <string>

#include <cJSON.h>
#include <esp_http_server.h>

#include "shared_state.hpp"

// LAN remote-control routes on the device's settings web server (port 80),
// under /api/<tier>/ (tier::Hooks::name):
//   POST open     {app: leds|head|settings|quick|launcher|face|<app id>, page}
//   POST tap      {x, y}       POST swipe {dx, dy}    POST drag {points: [[x, y], ...]}
//   POST head     {mode?, yaw?, pitch?, preset?}     POST theme {name, dark}
//   GET  status   GET diag     GET screenshot.bmp    GET leds   GET sensors
//   POST tool     {name, args} — run a voice tool (testing)
//   POST prompt / listen / balloon / life / senses / bluetooth
//   GET  robot    the switches, levels, face, head, apps + the tier's status fields
//   POST robot    {ai, speak, listen_always, web_search, voice_volume, brightness,
//                  face, gesture, say, ask, listen}: the web page's Remote control
//   GET  /api/tier  (no token) which tier this is, and whether it wants a token
//   POST /api/pair, GET /api/pair?id=  (no token) the web page asks for the token; the
//                  robot shows Allow / No on its screen, and a tap on Allow hands it over
// plus the tier's own (add_route). All ask for the tier's token
// (Authorization: Bearer ...) when one is set.
namespace stackchan::app::remote {

struct Route {
    const char* suffix; // "ring" -> /api/<tier>/ring
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t*);
};

void init(SharedState& state); // before wifi_start()
// For the tier, at init (before Wi-Fi is up).
void add_route(const Route& route);
// Adds the tier's fields to GET status.
void set_status_extra(void (*fill)(cJSON* status));

// Helpers for route handlers.
std::string read_body(httpd_req_t* req); // up to 4 KB; empty if none / too big
esp_err_t send_json(httpd_req_t* req, cJSON* root); // sends and frees root
esp_err_t ok(httpd_req_t* req);                     // {"ok":true}
esp_err_t bad(httpd_req_t* req, const char* msg);   // 400 {"ok":false,"error"}

} // namespace stackchan::app::remote
