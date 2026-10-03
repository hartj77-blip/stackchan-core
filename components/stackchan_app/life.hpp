// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

#include "shared_state.hpp"

// Stack-chan's inner life: a few slow-moving feelings that the LED ring (and
// later the face and head) express, so it reads as a creature with moods and
// rhythms rather than a device showing status. Events nudge the state; the
// state, not the events, is what shows.
//
//   energy   0..1  awake-ness: follows the time of day, lowered by a low
//                  battery, lifted a little by company.
//   arousal  0..1  attention right now: jumps when someone interacts, settles
//                  over minutes. Sets how fast it "breathes".
//   social   0..1  company: falls over hours alone (lonely), refilled by contact.
//   mood     0..1  content (high) .. glum (low): pets and kind moments lift it;
//                  it drifts back to content.
//   health   0..1  well (1) .. unwell: no Wi-Fi, the assistant failing, a flat
//                  battery. Shown as sluggish and pale, never as an error colour.
//   asleep         night + nobody about for a while; wakes on contact.
//
// Moments are short, rare expressions layered on top: a blush when petted, a
// perk-up when spoken to after a quiet spell, an occasional sigh when lonely.
namespace stackchan::app::life {

enum class Event {
    Pet,   // stroked on the head
    Touch, // touched: the screen, an NFC card
    Voice, // someone is talking (clearly above the room's noise)
    Presence, // someone came close / switched the room lights on
    Handled,  // picked up, carried, tipped over
    Shaken,   // shaken hard (a little unsettling)
};
// From any task. Cheap: counted here, applied on the next tick().
void note(Event e);

struct Snapshot {
    float energy = 0.7f, arousal = 0.2f, social = 0.8f, mood = 0.6f, health = 1.0f;
    bool asleep = false;
    bool talking = false; // the assistant is thinking or speaking
    // Moments, 0..1 while happening (1 = just started).
    float blush = 0, perk = 0, sigh = 0;
    // How much of it to show: 0.5 calm, 1 normal, 1.5 expressive.
    float liveliness = 1.0f;
};
Snapshot snapshot(); // any task

void init(SharedState& state);
// demo_loop, every pass.
void tick(std::uint32_t now_ms);

// Liveliness setting: 0 Calm, 1 Normal, 2 Expressive (saved by the caller).
void set_liveliness(std::uint8_t level);

// Testing: pretend it's this local hour (0..23), or -1 for the real clock;
// fall asleep now (without the quiet 10 minutes).
void set_test_hour(int hour);
void test_sleep();
// Bedtime: fall asleep now (contact wakes it as usual).
void sleep_now();

} // namespace stackchan::app::life
