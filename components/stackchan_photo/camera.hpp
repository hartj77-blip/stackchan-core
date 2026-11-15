// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

// The CoreS3's GC0308 camera (front, above the screen), on demand: start()
// when the photo booth opens, stop() when it closes, so it costs nothing the
// rest of the time.
//
// Frames are VGA RGB565 in PSRAM (the sensor's biggest size). A worker turns
// each one into a mirrored 320 x 240 preview (a selfie reads like a mirror)
// and, when asked, copies the full frame out as a still (mirrored the same
// way, so the saved photo matches what was on screen).
//
// Pixels are RGB565 byte-swapped (big-endian), the way the sensor sends them
// and lgfx sprites store them, so they go to the canvas with no conversion.
//
// The sensor's control bus (SCCB) is the internal I2C bus. The driver borrows
// lgfx's own i2c_master handle for port 1 rather than installing a second
// one on the same pins (what upstream stackchan-idf did, and what tripped
// the lgfx mutex assert); SharedState::i2c_quiet holds everyone else off it
// while the driver talks to the sensor.

#include <cstdint>
#include <string>
#include <vector>

#include <esp_camera.h>

#include "shared_state.hpp"

namespace stackchan::app::camera {

inline constexpr int kPreviewW = 320, kPreviewH = 240;
inline constexpr int kStillW = 640, kStillH = 480;

void init(SharedState& state);

// Bring the sensor up (~0.5 s, blocking; call off the render task). False
// with last_error() set if there's no camera or not enough memory.
bool start();
void stop();
bool running();
std::string last_error();

// The newest preview frame, if newer than `seq` (updated). `dst` holds
// kPreviewW * kPreviewH pixels.
bool take_preview(std::uint16_t* dst, std::uint32_t& seq);

// The next full frame as a still (kStillW x kStillH), waiting up to
// `timeout_ms`. False if the camera isn't running or no frame came.
bool capture_still(std::vector<std::uint16_t>& out, std::uint32_t timeout_ms = 1000);
// The camera runs in preview mode (the sensor sends 320 x 240: light on the
// robot, more frames a second). A still needs the full 640 x 480: switch a
// second or so before taking it (the countdown), and back if it isn't taken.
// Blocks about a second (the driver restarts); false if the camera is off or
// didn't come back.
bool set_full(bool full);

// Frames per second the worker is getting, for diagnostics.
float fps();

// Diagnostics (GET /api/<tier>/camera.raw): bring the sensor up with these
// settings, keep the frame after `skip` others, shut it down again. Only
// while the photo booth isn't using the camera. Returns "" or an error.
struct RawOptions {
    bool psram_dma = false; // true = the driver's DMA-into-PSRAM mode (garbles GC0308 frames)
    pixformat_t format = PIXFORMAT_RGB565;
    framesize_t size = FRAMESIZE_VGA;
    int skip = 5;
    int reg = -1; // a sensor register to read back, or -1
    int set_reg = -1, set_val = 0; // a sensor register to write first (page 0), or -1
};
struct RawInfo {
    int width = 0, height = 0, format = 0, frames = 0, pid = 0, reg_value = -1;
    std::uint32_t ms = 0;
};
std::string grab_raw(const RawOptions& opt, std::vector<std::uint8_t>& out, RawInfo& info);

} // namespace stackchan::app::camera
