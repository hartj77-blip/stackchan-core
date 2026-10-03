// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "servo_limits.hpp"
#include "shared_state.hpp"

namespace stackchan::board {
class Board;
}

// Who may move the head, and how. Everything that turns the head goes through
// set_pose() with its Source, so one place decides:
//
//   Off     no moves at all; the servo rail is powered down (live, no reboot).
//   Random  the idle behaviour: random looks, the pet wobble, the assistant's
//           set_head_pose, dances.
//   Locked  the head stays where the user put it (Head app / quick panel).
//           Only the user and short choreographies (dance, wave, the alarm
//           nod — they put the pose back) move it. Torque still relaxes after
//           each move, as the user chose.
//
// A User move while in Random switches to Locked: moving it yourself means
// "stay there". servo_masked (speech, media) still blocks every move in the
// servo task — the rail is shared with the speaker.
namespace stackchan::app::head {

enum class Mode : std::uint8_t { Off = 0, Random = 1, Locked = 2 };
enum class Source { Random, Pet, Choreo, Assistant, User };

// Before start_servo_task. `board` powers the servo rail from tick().
// `homes` is the saved DeviceConfig::head_homes; the head starts at rest.
void init(SharedState& state, board::Board& board, const ServoLimits& limits, Mode mode, const std::string& homes);
// demo_loop (owns the internal I2C bus the rail switch is on; internal-RAM
// stack for the NVS write). Sequences rail power and saves pending changes.
void tick(std::uint32_t now_ms);

Mode mode();
void set_mode(Mode m); // saved to NVS from tick()
const char* mode_name(Mode m);
// Servo rail up and settled: moves will happen (unless masked).
bool ready();
// Moves are held back right now (speech or media owns the shared rail).
bool paused_for_audio();

// Returns false (and moves nothing) when the mode doesn't allow `src`.
bool set_pose(float yaw_deg, float pitch_deg, Source src);
bool allowed(Source src);
float yaw();
float pitch();

// Calibrated range, live (the servo task reads it every cycle).
ServoLimits limits();
void set_limits(const ServoLimits& l); // saved to NVS from tick()

// Named directions for presets (Head app, voice): ~80 % of the range.
// Left / right are as the viewer facing the robot sees them.
enum class Preset { Center, Up, Down, Left, Right };
bool look(Preset p, Source src);

// Home points, set in the Head app (aim the head, then Home > Save here).
//   Rest  where it settles: at boot, and when it falls asleep at night.
//   Wake  where it looks when it wakes up: an alarm ringing, or woken by
//         contact while asleep.
// Going to one is a choreography (Random or Locked; Off never moves) and
// stays there: Random's glances carry on from it when awake. Saved from tick().
enum class Home { Rest, Wake };
struct Pose {
    float yaw = 0, pitch = 0;
};
std::optional<Pose> home(Home h);
void set_home(Home h, std::optional<Pose> p); // nullopt clears it
bool go_home(Home h);                         // false if unset or not allowed now

// The Head app's pad: x 0..1 = viewer's left..right, y 0..1 = up..down,
// mapped onto the calibrated range (and back).
void view_to_pose(float x, float y, float& yaw_deg, float& pitch_deg);
void pose_to_view(float yaw_deg, float pitch_deg, float& x, float& y);

} // namespace stackchan::app::head
