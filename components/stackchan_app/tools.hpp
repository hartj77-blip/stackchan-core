// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include <cJSON.h>

#include "conversation/conversation_service.hpp"
#include "shared_state.hpp"

// The assistant's tools, beyond the conversation task's own face / head /
// voice ones: the robot's body (time, light ring, gestures, screen, volume,
// opening a screen) from the core, plus whatever sets the firmware tier
// adds. Handlers run on the worker (PSRAM stack) and may block for a few
// seconds. Anything that covers the face or moves the head is not done in
// the handler but returned in `after_reply`, for the conversation to run
// once the spoken answer has finished.
namespace stackchan::app::tools {

using Dispatch = std::optional<std::string> (*)(const std::string& name, const std::string& args_json,
                                                std::function<void()>& after_reply);

// A tier's tools. `instructions` is added to the persona after the core's
// (start it with a space); `dispatch` returns nullopt for a name not its own.
// A tool named like a core one replaces it (definition and handler).
struct Set {
    const char* instructions = "";
    std::vector<conversation::ToolDefinition> (*definitions)() = nullptr;
    Dispatch dispatch = nullptr;
};

void init(SharedState& state);
void add(const Set& set); // at boot (tier init), before the conversation starts

// For the conversation task.
std::string instructions();
std::vector<conversation::ToolDefinition> definitions();
std::optional<std::string> dispatch(const std::string& name, const std::string& args_json,
                                    std::function<void()>& after_reply);

// The last few tool calls (any tool, from the conversation task) for the
// remote API's diag: what the model asked for and what it got back.
void note_call(const std::string& name, const std::string& args, const std::string& result);
std::string recent_calls_json(); // [{"t","name","args","result"}, ...] oldest first

// Helpers for tool handlers.
conversation::ToolDefinition tool(const char* name, const char* desc, const char* params);
std::string result(bool ok, const std::string& message); // {"ok", "result"|"error"}
std::string str_arg(const cJSON* root, const char* key);
// The first of several accepted names that's set (models say "color" for
// "colour" or "screen" for "app").
std::string any_arg(const cJSON* root, std::initializer_list<const char*> keys);
std::optional<int> int_arg(const cJSON* root, const char* key);
std::string lower(std::string s);

} // namespace stackchan::app::tools
