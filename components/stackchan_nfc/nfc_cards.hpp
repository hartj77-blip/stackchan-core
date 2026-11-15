// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <cJSON.h>

#include "shared_state.hpp"

// NFC cards on the base's ST25R3916 reader (nfc_reader.hpp): tap a card and
// the robot does what it says. A card carries its action itself, as an NDEF
// text record "stackchan:{...}" written by the NFC cards app (older Roombot
// cards say "roombot:{...}" and still work), or a tier links any card by its
// UID (Roombot's hub).
//
// Actions are small JSON objects, {"a": kind, ...}; the core runs these:
//   play    r=ref (an "sd:" song or folder; a folder plays all of it), t=title,
//           x=1 shuffled; or q=search text, looked up on the SD card when it runs
//   shuffle                  everything on the SD card (Roombot: its hub's music)
//   dance | wave
//   face    n=0..5
//   led     e=effect, c="RRGGBB", th=theme, b=0..100, l=calm|normal|expressive
//   app     n=an app or place id (launcher::open_id): "media", "photobooth", ...
//   say     s=text           (the assistant says it; without one, a balloon)
//   ask     s=request        (the assistant answers it: "tell me the weather")
//   vol     v=0..100         (the music / video volume)
//   media   c=pause|stop|next
//   seq     s=[action, ...]  (a combo card: each step in turn, speech last)
//   my      i=id             (one of this robot's saved cards, below)
// A tier adds its own kinds (Roombot: hue, scene, bedtime, hub media) with Hooks.
//
// My cards: the user's own actions, made on the robot's web page (the NFC
// cards section: GET / POST /api/<tier>/nfc, nfc_remote.cpp) and kept in NVS.
// They show in the cards app under More, and an action too big for a card is
// written as a "my" reference to one (so that card only works on this robot).
//
// Opt-in: a tier calls nfc::init and nfc_ui::init. Not with a tier that polls
// the reader itself (Server Bot's ID cards): two pollers would fight.
namespace stackchan::app::nfc {

// A choice in the cards app: an action, or (action empty) a sub-list by id.
struct Choice {
    std::string label;
    std::string action; // JSON
    std::string list;   // sub-list id ("lights"), when action is empty
};

struct Hooks {
    // Run / describe the tier's own kinds: true / non-empty if it's one of
    // them. run() is called first for every action, so a tier can also
    // take over a core kind (Roombot plays hub refs). Runs on the NFC task:
    // post anything slow to the worker.
    bool (*run)(const cJSON* action) = nullptr;
    std::string (*describe)(const cJSON* action) = nullptr;
    // Cards linked by UID (any card, no writing): look one up (returns the
    // action JSON, "" if unknown; blocking is fine) and link one. Without
    // link the app only writes cards.
    std::string (*lookup)(const std::string& uid) = nullptr;
    bool (*link)(const std::string& uid, const std::string& action, const std::string& label, std::string& why) = nullptr;
    const char* link_hint = "any card, via the PC"; // under the Link button
    // The cards app's grid: entries after the core's Dance / Wave / Face,
    // and sub-lists by id, loaded on the worker (status: shown under them).
    // load_list is also asked for "music": its entries go first in the
    // core's Play music list (Roombot: shuffle the hub's library).
    std::vector<Choice> (*choices)() = nullptr;
    bool (*load_list)(const std::string& id, std::vector<Choice>& out, std::string& status) = nullptr;
};

void init(SharedState& state, const Hooks& hooks = {});
const Hooks& hooks();

// Run an action now (also the cards app's "Try it now").
void run_action(const std::string& json);

// My cards (NVS). save(): id 0 = a new one (returns its id), else replaces
// that one; 0 + `why` if it can't (full, bad action).
struct Saved {
    int id = 0;
    std::string label, action;
};
inline constexpr std::size_t kMaxSaved = 24;
inline constexpr std::size_t kMaxActionBytes = 600;
std::vector<Saved> saved();
int save(int id, const std::string& label, const std::string& action, std::string& why);
bool remove(int id);

// A combo of `steps` (one step = itself; nested combos are flattened).
std::string combine(const std::vector<std::string>& steps);

// Short human description of an action ("Play: Abbey Road").
std::string describe(const std::string& json);

// The next card presented gets `action`: written onto it (write = true) or
// linked by UID (Hooks::link). One card only; cancel() to stop waiting.
void arm(const std::string& action, const std::string& label, bool write);
void cancel();

struct ArmState {
    bool armed = false;  // waiting for a card
    bool done = false;   // finished (ok or not) since arm()
    bool ok = false;
    std::string message; // result, for the screen
};
ArmState arm_state();

struct Status {
    bool ready = false; // reader found and started
    std::uint32_t scans = 0;
    std::string last_uid, last_type, last_result;
};
Status status();
void add_status(cJSON* status); // "nfc": {...} for a tier's GET status

// Small helpers for actions.
std::string str(const cJSON* o, const char* key);
int num(const cJSON* o, const char* key, int dflt);
std::string json_of(cJSON* o); // prints and frees `o`

} // namespace stackchan::app::nfc
