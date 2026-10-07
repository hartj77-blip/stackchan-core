// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cJSON.h>

// The player on the remote API: POST play / control, and "media" in GET
// status (media_remote.cpp has the details).
namespace stackchan::app::media {

// Registers the routes and the status block. A tier with its own status
// fields (remote::set_status_extra) calls add_status() from its fill instead.
void remote_init();
void add_status(cJSON* status);

} // namespace stackchan::app::media
