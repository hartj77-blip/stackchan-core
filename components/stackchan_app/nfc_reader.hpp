// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>
#include <string>

// Thin wrapper around M5Unit-NFC (the base's ST25R3916, on M5.In_I2C). Kept in
// its own translation unit: M5Utility bundles an old tl::expected whose macros
// clash with ours, so nothing else may include the M5 unit headers.
// Single-threaded: only the NFC task calls these.
namespace stackchan::app::nfc::reader {

bool begin();

struct Card {
    std::string uid;  // hex, upper case
    std::string type; // e.g. "NTAG215"
    bool identified = false;
    bool ndef = false; // can hold NDEF (so it can carry an action)
};

// A card that just entered the field (REQA: one already handled and left on
// the reader stays halted). On true the card is activated until release().
bool detect(Card& out);

// Text of the first NDEF text record starting with `prefix`, prefix removed;
// "" if none.
std::string read_text(const char* prefix);

// Replace the card's NDEF content with one text record. `why` on failure.
bool write_text(const std::string& text, std::string& why);

void release(); // HALT the card

} // namespace stackchan::app::nfc::reader
