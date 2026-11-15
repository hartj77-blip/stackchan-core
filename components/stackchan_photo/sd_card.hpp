// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

// The microSD slot (FAT32 cards), mounted at /sd. General storage for media:
//
//   /sd/photos/                  photo booth shots (IMG_YYYYMMDD_HHMMSS.jpg)
//   /sd/photos/sticker packs/    one folder per pack of PNG stickers
//   /sd/music/                   songs (any folders inside), played by stackchan_media
//   /sd/tmp/                     scratch (cleared at mount)
//
// The slot shares the LCD's SPI bus (CoreS3: CS GPIO4; GPIO35 is both the
// card's MISO and the LCD's D/C — M5GFX swaps it on chip-select). lgfx takes
// the IDF bus lock around each LCD transfer, so card I/O from any task just
// waits its turn. Keep it off the render task all the same: a big write
// would stall a frame.
//
// There's no card-detect pin: mount() at boot, and again when a feature that
// needs the card finds it missing.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <tl/expected.hpp>

namespace stackchan::app::sd {

inline constexpr const char* kRoot = "/sd";
inline constexpr const char* kPhotos = "/sd/photos";
inline constexpr const char* kStickers = "/sd/photos/sticker packs";
inline constexpr const char* kTmp = "/sd/tmp";
inline constexpr const char* kMusic = "/sd/music";
inline constexpr const char* kVideos = "/sd/videos";

enum class Error {
    NoCard,   // nothing answered (or not FAT)
    NotFound, // no such file
    Io,       // read / write failed (card full, pulled out, ...)
};
const char* describe(Error e);

// Mount (idempotent) and create the folders above. Safe from any task.
tl::expected<void, Error> mount();
bool mounted();
std::uint64_t total_bytes();
std::uint64_t free_bytes();
// "12.3 GB free of 29.7 GB" / "No card", for Settings: cached, no card I/O
// (safe on the render task). refresh_summary() updates it (after writes).
std::string summary();
void refresh_summary();

struct Entry {
    std::string name;
    bool dir = false;
    std::uint32_t size = 0;
};
// A folder's entries, sorted by name (dirs and files together).
tl::expected<std::vector<Entry>, Error> list(const std::string& dir);

tl::expected<std::vector<std::uint8_t>, Error> read_file(const std::string& path,
                                                         std::size_t max_bytes = 4 * 1024 * 1024);
// Written to path + ".part" then renamed, so a pulled card never leaves a
// half photo under the real name.
tl::expected<void, Error> write_file(const std::string& path, std::span<const std::uint8_t> data);
tl::expected<void, Error> remove(const std::string& path);
tl::expected<void, Error> make_dirs(const std::string& path);

// Is `path` inside /sd with no ".." (for the remote API)?
bool safe_path(const std::string& path);

} // namespace stackchan::app::sd
