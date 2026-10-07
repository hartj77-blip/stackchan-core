// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <functional>
#include <string>

#include <cJSON.h>

#include "tools.hpp"

// The assistant's media_control tool (pause, resume, skips, volume,
// favourite) for whatever is playing, from any provider. A tier's tools::Set
// lists control_definition() and sends "media_control" calls to control().
namespace stackchan::app::media_tools {

conversation::ToolDefinition control_definition();
std::string control(const cJSON* args, std::function<void()>& after_reply);

} // namespace stackchan::app::media_tools
