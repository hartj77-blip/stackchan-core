// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "tools.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <utility>
#include <vector>

#include <esp_log.h>

#include "actions.hpp"
#include "app_launcher.hpp"
#include "head.hpp"
#include "led_screen.hpp"
#include "settings_screen.hpp"

namespace stackchan::app::tools {

namespace conv = stackchan::conversation;

namespace {

constexpr const char* kTag = "tools";

// The robot's own body; a tier's instructions follow.
constexpr const char* kInstructions =
    " You act through your tools. Rule: when the user asks for something one of your tools does, call that "
    "tool straight away. Never say you can't and never just describe it. "
    "The time or date: get_datetime. "
    "Your light ring (colour, effect, theme, brightness, liveliness): set_led_ring. Dance or wave: "
    "do_gesture. Your screen brightness or screen sleep: set_display. Your voice volume in percent: "
    "set_volume. Open one of your screens: open_app. "
    "Other live facts (news, scores, prices): search the web. "
    "Answer briefly: the answer first, then the one or two facts behind it.";

SharedState* g_state = nullptr;
std::vector<Set> g_sets; // added at boot, read-only afterwards

// "RRGGBB", "#RRGGBB" or a common colour name -> 0xRRGGBB; -1 if neither.
long parse_colour(std::string c)
{
    static const std::pair<const char*, long> kNames[] = {
        {"red", 0xFF0000},     {"orange", 0xFF6000}, {"yellow", 0xFFC800}, {"green", 0x00FF30},
        {"cyan", 0x00E0FF},    {"blue", 0x0030FF},   {"purple", 0x9000FF}, {"violet", 0x9000FF},
        {"pink", 0xFF3090},    {"magenta", 0xFF00C0}, {"white", 0xFFFFFF}, {"warm white", 0xFFB060},
        {"cool white", 0xD0E8FF}, {"teal", 0x00C0A0}, {"gold", 0xFFA000},  {"lime", 0x80FF00},
    };
    c = lower(c);
    for (const auto& [name, rgb] : kNames) {
        if (c == name) return rgb;
    }
    if (!c.empty() && c[0] == '#') c.erase(0, 1);
    char* end = nullptr;
    const long v = std::strtol(c.c_str(), &end, 16);
    return c.size() == 6 && end != nullptr && *end == '\0' ? v : -1;
}

std::string json_text(cJSON* o)
{
    char* s = cJSON_PrintUnformatted(o);
    std::string out = s != nullptr ? s : "null";
    cJSON_free(s);
    cJSON_Delete(o);
    return out;
}

// ["a","b"] for a JSON schema enum.
std::string json_strings(const std::vector<std::string>& v)
{
    cJSON* arr = cJSON_CreateArray();
    for (const auto& s : v) cJSON_AddItemToArray(arr, cJSON_CreateString(s.c_str()));
    return json_text(arr);
}

std::string handle_get_datetime()
{
    if (std::time(nullptr) < 1600000000) return result(false, "clock not synced yet");
    const std::time_t now = std::time(nullptr);
    std::tm lt{};
    localtime_r(&now, &lt);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%A %Y-%m-%d %H:%M (%I:%M %p) %Z", &lt);
    return result(true, buf);
}

std::string handle_open_app(const cJSON* args, std::function<void()>& after_reply)
{
    const std::string app = lower(any_arg(args, {"app", "screen", "name"}));
    const auto ids = launcher::app_ids();
    if (std::find(ids.begin(), ids.end(), app) == ids.end()) return result(false, "unknown app");
    // Opening a screen covers the face, so wait until the answer is spoken.
    after_reply = [app] { (void)launcher::open_id(app); };
    return result(true, "opening " + app);
}

std::string handle_set_led_ring(const cJSON* args)
{
    long rgb = -1;
    if (std::string c = any_arg(args, {"colour", "color"}); !c.empty()) {
        rgb = parse_colour(c);
        if (rgb < 0) return result(false, "colour must be RRGGBB hex or a simple colour name");
    }
    if (auto err = led_ui::apply(str_arg(args, "effect"), rgb, int_arg(args, "brightness").value_or(-1),
                                 str_arg(args, "theme"), str_arg(args, "liveliness"));
        !err.empty()) {
        return result(false, err);
    }
    return result(true, "ring now " + led_ui::describe());
}

std::string handle_do_gesture(const cJSON* args, std::function<void()>& after_reply)
{
    const std::string g = lower(str_arg(args, "gesture"));
    if (g != "dance" && g != "wave") return result(false, "gesture is dance or wave");
    if (g == "dance") after_reply = [] { (void)actions::dance_async(*g_state); };
    else after_reply = [] { (void)actions::hello_async(*g_state); };
    const bool head_off = head::mode() == head::Mode::Off;
    return result(true, g + (head_off ? " (your head is switched off, so only your face and lights move)" : ""));
}

std::string handle_set_display(const cJSON* args)
{
    const auto bri = int_arg(args, "brightness");
    const auto sleep = int_arg(args, "screen_sleep_minutes");
    if (!bri && !sleep) return result(false, "give brightness or screen_sleep_minutes");
    if (auto err = settings::set_display(bri, sleep); !err.empty()) return result(false, err);
    return result(true, "display updated");
}

std::string handle_set_volume(const cJSON* args)
{
    auto v = int_arg(args, "voice");
    if (!v) v = int_arg(args, "volume");
    if (!v) return result(false, "give voice (percent)");
    const int pct = std::clamp(*v, 0, 100);
    settings::set_voice_volume(pct * 255 / 100);
    return result(true, "voice " + std::to_string(pct) + "%");
}

std::optional<std::string> body_dispatch(const std::string& name, const std::string& args_json,
                                         std::function<void()>& after_reply)
{
    static const char* const kNames[] = {"get_datetime", "open_app", "set_led_ring", "do_gesture",
                                         "set_display",  "set_volume"};
    if (std::none_of(std::begin(kNames), std::end(kNames), [&](const char* n) { return name == n; })) {
        return std::nullopt;
    }
    cJSON* args = cJSON_Parse(args_json.empty() ? "{}" : args_json.c_str());
    if (args == nullptr) args = cJSON_CreateObject();
    std::string out;
    if (name == "get_datetime") out = handle_get_datetime();
    else if (name == "open_app") out = handle_open_app(args, after_reply);
    else if (name == "set_led_ring") out = handle_set_led_ring(args);
    else if (name == "do_gesture") out = handle_do_gesture(args, after_reply);
    else if (name == "set_display") out = handle_set_display(args);
    else if (name == "set_volume") out = handle_set_volume(args);
    cJSON_Delete(args);
    return out;
}

struct CallNote {
    std::uint32_t t;
    std::string name, args, result;
};
std::mutex g_log_mutex;
std::vector<CallNote> g_log; // newest last, at most 10; g_log_mutex

} // namespace

conv::ToolDefinition tool(const char* name, const char* desc, const char* params)
{
    return conv::ToolDefinition{.name = name, .description = desc, .parameters_json = params};
}

std::string str_arg(const cJSON* root, const char* key)
{
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

std::string any_arg(const cJSON* root, std::initializer_list<const char*> keys)
{
    for (const char* k : keys) {
        if (std::string v = str_arg(root, k); !v.empty()) return v;
    }
    return {};
}

std::optional<int> int_arg(const cJSON* root, const char* key)
{
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(root, key);
    if (cJSON_IsNumber(v)) return v->valueint;
    return std::nullopt;
}

std::string lower(std::string s)
{
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string result(bool ok, const std::string& message)
{
    cJSON* r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", ok);
    cJSON_AddStringToObject(r, ok ? "result" : "error", message.c_str());
    return json_text(r);
}

void note_call(const std::string& name, const std::string& args, const std::string& result)
{
    std::lock_guard lock{g_log_mutex};
    if (g_log.size() >= 10) g_log.erase(g_log.begin());
    g_log.push_back({static_cast<std::uint32_t>(std::time(nullptr)), name, args.substr(0, 300), result.substr(0, 300)});
}

std::string recent_calls_json()
{
    cJSON* arr = cJSON_CreateArray();
    {
        std::lock_guard lock{g_log_mutex};
        for (const auto& n : g_log) {
            cJSON* o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "t", n.t);
            cJSON_AddStringToObject(o, "name", n.name.c_str());
            cJSON_AddStringToObject(o, "args", n.args.c_str());
            cJSON_AddStringToObject(o, "result", n.result.c_str());
            cJSON_AddItemToArray(arr, o);
        }
    }
    return json_text(arr);
}

void init(SharedState& state)
{
    g_state = &state;
}

void add(const Set& set)
{
    g_sets.push_back(set);
}

std::string instructions()
{
    std::string out = kInstructions;
    for (const Set& s : g_sets) {
        if (s.instructions != nullptr) out += s.instructions;
    }
    return out;
}

std::vector<conv::ToolDefinition> definitions()
{
    // The enums follow what this firmware has: its apps and its LED effects.
    const std::string apps = json_strings(launcher::app_ids());
    const std::string effects = json_strings(led_ui::effect_names());
    std::vector<conv::ToolDefinition> out = {
        tool("get_datetime", "The current local date, weekday and time.", R"({"type":"object","properties":{}})"),
        conv::ToolDefinition{
            .name = "open_app",
            .description = "Open one of your screens.",
            .parameters_json = R"({"type":"object","properties":{"app":{"type":"string","enum":)" + apps +
                               R"(}},"required":["app"]})"},
        conv::ToolDefinition{
            .name = "set_led_ring",
            .description = "Change the light ring on your back.",
            .parameters_json =
                R"({"type":"object","properties":{"effect":{"type":"string","enum":)" + effects + R"(},)"
                R"("colour":{"type":"string","description":"RRGGBB hex or a colour name like blue or warm white"},)"
                R"("theme":{"type":"string","enum":["fire","ocean","aurora","sunset","candy","police","forest"]},)"
                R"("brightness":{"type":"integer","minimum":0,"maximum":100},)"
                R"("liveliness":{"type":"string","enum":["calm","normal","expressive"]}}})"},
        tool("do_gesture", "Move for the user: dance, or wave and greet.",
             R"({"type":"object","properties":{"gesture":{"type":"string","enum":["dance","wave"]}},"required":["gesture"]})"),
        tool("set_display", "Your screen: daytime brightness and screen sleep.",
             R"({"type":"object","properties":{"brightness":{"type":"integer","minimum":3,"maximum":100},)"
             R"("screen_sleep_minutes":{"type":"integer","description":"one of 0 (never), 1, 2, 5, 10, 30"}}})"),
        tool("set_volume", "Set your voice volume in percent.",
             R"({"type":"object","properties":{"voice":{"type":"integer","minimum":0,"maximum":100}},"required":["voice"]})"),
    };
    // A tier's tool with a core tool's name replaces it (Roombot's set_volume
    // also has the media volume).
    std::vector<conv::ToolDefinition> tier_defs;
    for (const Set& s : g_sets) {
        if (s.definitions == nullptr) continue;
        for (auto& t : s.definitions()) tier_defs.push_back(std::move(t));
    }
    std::erase_if(out, [&](const conv::ToolDefinition& c) {
        return std::any_of(tier_defs.begin(), tier_defs.end(), [&](const auto& t) { return t.name == c.name; });
    });
    for (auto& t : tier_defs) out.push_back(std::move(t));
    return out;
}

std::optional<std::string> dispatch(const std::string& name, const std::string& args_json,
                                    std::function<void()>& after_reply)
{
    // The tier's first: it may replace a core tool.
    std::optional<std::string> out;
    for (const Set& s : g_sets) {
        if (out) break;
        if (s.dispatch != nullptr) out = s.dispatch(name, args_json, after_reply);
    }
    if (!out) out = body_dispatch(name, args_json, after_reply);
    if (out) ESP_LOGI(kTag, "%s -> %s", name.c_str(), out->c_str());
    return out;
}

} // namespace stackchan::app::tools
