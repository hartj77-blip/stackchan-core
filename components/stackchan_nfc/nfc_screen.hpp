// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <string>

#include "shared_state.hpp"

// The NFC cards app: pick what a card should do, then write it onto the card
// (or link the card by UID, where the tier can: nfc::Hooks::link), and hold
// the card to the robot.
namespace stackchan::app::nfc_ui {

void init(SharedState& state);
void open();

// Open on "Hold card" with `action` armed: written onto the next card
// (write = true) or linked to it.
void start_card(const std::string& action, bool write);

// A card action for what's playing (its album / folder if it came from
// one); empty when nothing is.
std::string playing_action();

} // namespace stackchan::app::nfc_ui
