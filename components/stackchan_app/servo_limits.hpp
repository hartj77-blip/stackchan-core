// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace stackchan::app {

// Per-servo zero-position (raw SCS0009 step, 0..1023) and the soft motion range
// in degrees relative to that zero. The Takao base mounts the head differently
// from the M5 base, so these are configurable + persisted to NVS. Defaults
// match the historical M5 base values (kYawZero=460, kPitchZero=620, yaw ±40°,
// pitch -10..+25°), so an empty/missing config reproduces the original head.
// Pitch 0 is the head's lowest pose — level, looking ahead (M5's goHome);
// + pitch looks up. It cannot look down: M5's firmware limits pitch to
// 3..87° (m5stack/StackChan hal_servo.cpp, angleLimit 30..870 in 0.1°) and
// warns that driving into the end stops stalls and can damage the servo.
// + yaw turns toward the robot's own right (the viewer's left) - checked by
// eye on the M5 base; M5's own comments disagree with each other on this.
// Hard bounds nothing may exceed, whatever is saved (M5's official limits).
inline constexpr int kYawHardMinDeg = -128, kYawHardMaxDeg = 128;
inline constexpr int kPitchHardMinDeg = 3, kPitchHardMaxDeg = 87;

// Defaults: the whole official range. A unit's real pitch floor is often
// higher (this one rests at +13): Settings > Head > Calibrate.
struct ServoLimits {
    std::uint16_t yaw_zero = 460;
    int yaw_min_deg = kYawHardMinDeg;
    int yaw_max_deg = kYawHardMaxDeg;
    std::uint16_t pitch_zero = 620;
    int pitch_min_deg = kPitchHardMinDeg;
    int pitch_max_deg = kPitchHardMaxDeg;
};
// Keep saved / calibrated limits inside the hard bounds.
ServoLimits sanitize(ServoLimits l);

// Parse the compact JSON the BLE / Wi-Fi settings UI sends into a ServoLimits.
// Missing keys keep their defaults; empty / malformed input yields all defaults.
// Schema (all optional):
//   {"yaw_zero":<u10>,"yaw_min":<int>,"yaw_max":<int>,
//    "pitch_zero":<u10>,"pitch_min":<int>,"pitch_max":<int>}
ServoLimits parse_servo_limits(std::string_view json);
// The inverse: the JSON parse_servo_limits reads (what NVS srv_lim holds).
std::string format_servo_limits(const ServoLimits& l);

// Clamp a degree value to [min, max], degree-typed.
float clamp_deg(float deg, int lo, int hi) noexcept;

} // namespace stackchan::app
