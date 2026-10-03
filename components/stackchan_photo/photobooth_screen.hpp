// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

// Photo Booth: a tiny Japanese purikura booth. Shoot (live mirrored preview,
// 3-2-1 countdown, flash) -> Decorate (stickers from the SD card's
// "photos/sticker packs", drag / resize / delete, frames) -> Save (640 x 480
// JPEG on the SD card) -> Gallery / viewer. Patting the head is a shutter.
//
// Camera start / stop, the countdown's beeps and capture, saving and gallery
// loading run on one job worker (PSRAM stack), never on the render task or
// demo_loop.

#include <string>

#include "shared_state.hpp"

namespace stackchan::app::photobooth_ui {

void init(SharedState& state);
void open();         // the booth (camera)
void open_gallery(); // saved photos
// Sticker packs changed on the card (remote upload): read them again next time.
void reload_stickers();
// Launcher card line ("12 photos", "No SD card"); no I/O.
std::string status();

} // namespace stackchan::app::photobooth_ui
