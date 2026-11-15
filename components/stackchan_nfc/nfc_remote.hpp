// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include "shared_state.hpp"

// NFC cards from a browser: the routes behind the "NFC cards" section of the
// robot's web page (wifi_config_service/web/settings_wifi.html), on the
// tier's remote API (its token applies):
//
//   GET  /api/<tier>/nfc          the reader, the card being written, My cards
//   GET  /api/<tier>/nfc?full=1   + what a card can be made of: apps, light
//                                 effects, faces, the SD card's music and videos
//   POST /api/<tier>/nfc {op}     try    {action}             do it now
//                                 write  {action, label?}     the next card held to the robot gets it
//                                 cancel                      stop waiting for a card
//                                 save   {action, label?, id?} keep it in My cards (id: replace)
//                                 delete {id}
namespace stackchan::app::nfc {

void remote_init(SharedState& state); // from nfc::init (before Wi-Fi is up)

} // namespace stackchan::app::nfc
