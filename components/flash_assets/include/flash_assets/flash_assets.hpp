// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

// Read-only blobs (fonts, …) kept in the `assets` flash partition instead of
// the app image. The partition is memory-mapped, so a blob costs no RAM and
// its bytes can be handed straight to code that expects a const array.
//
// The image is built by tools/pack_assets.py and written by `make flash`.
// OTA only replaces the app, so callers must cope with a missing blob (an
// erased or older partition) by falling back to something built in.
namespace stackchan::flash_assets {

// Maps the partition and checks every blob's CRC. Idempotent; find() calls it
// on first use, but calling it at boot keeps the CRC pass (~10 ms) off the
// render path and logs what was found.
void init();

// The named blob, or nullopt if the partition is missing, unwritten, or the
// blob failed its CRC. The span stays valid for the life of the program.
std::optional<std::span<const std::uint8_t>> find(std::string_view name);

} // namespace stackchan::flash_assets
