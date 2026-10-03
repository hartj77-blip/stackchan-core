// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

#include "shared_state.hpp"

// What Stack-chan feels of the room and of being handled, from the CoreS3's
// own sensors. Everything runs from demo_loop (which owns the internal I2C
// bus), no task of its own.
//
//   LTR-553 (0x23): ambient light → auto backlight, "the room went dark" for
//     sleep, "the lights came on" as someone arriving; proximity (a hand or
//     face within ~10 cm of the screen) as presence.
//   BMI270 (M5.Imu): picked up, shaken, lying on its side, a double knock on
//     the body (snoozes a ringing alarm).
//
// Reactions feed life::note() and briefly set the face; state, not flashes.
namespace stackchan::app::senses {

enum class Posture : std::uint8_t { Unknown, Upright, OnSide };

struct Reading {
    bool light_ok = false, imu_ok = false;
    int lux = -1;           // ambient light, -1 = no sensor / not read yet
    int prox = -1;          // raw proximity 0..2047
    int prox_base = -1;     // learnt "nobody there" level
    bool near = false;
    std::uint32_t dark_ms = 0; // how long the room has been dark (0 = it isn't)
    float ax = 0, ay = 0, az = 0; // g
    float activity = 0;     // smoothed high-pass |a|, g
    float tilt_deg = 0;     // from the learnt upright
    Posture posture = Posture::Unknown;
    int auto_level = -1;    // backlight auto-brightness wants, -1 = off
};

void init(SharedState& state);
// demo_loop, every pass.
void tick(std::uint32_t now_ms);
Reading reading(); // any task

// The daytime backlight to use right now: day_backlight scaled by the room
// light when Auto brightness is on. Everything that restores the "normal"
// backlight uses this instead of reading day_backlight directly.
int day_level();

// The user moved the brightness by hand: auto-brightness backs off for a while.
void manual_backlight();

// Settings (saved by the caller).
void set_auto_brightness(bool on);
void set_motion_reactions(bool on);
void set_knock_snooze(bool on);
bool auto_brightness();
bool motion_reactions();
bool knock_snooze();

// Testing (remote API): pretend a sensor event happened.
// pickup | shake | side | upright | knock2 | near | lights_on
bool simulate(const char* event);

} // namespace stackchan::app::senses
