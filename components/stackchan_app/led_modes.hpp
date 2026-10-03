// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstdint>

// The back LED ring's effects and colour themes, shared by the LED task, the
// LEDs app and the BLE / web settings. Effect numbers are stored in NVS and
// sent by the settings pages, so existing numbers never change meaning.
namespace stackchan::app::led {

enum Effect : std::uint8_t {
    kOff = 0,
    kSolid = 1,
    kBreathe = 2,
    kRainbow = 3,
    kMood = 4,      // colour from the face's expression (was "Auto")
    kChase = 5,
    kSparkle = 6,
    kHeartbeat = 7, // alarm only: not offered in the app
    kWave = 8,      // the theme's colours flowing round the ring
    kPolice = 9,    // red / blue flashes
    kAlive = 10,    // breathes with Stack-chan's inner life (life.hpp): the default
    kEffectCount = 11,
    // A tier's own effect (led::TierEffect in led_fx.hpp) has UI id
    // kEffectCount: it is saved in the tier's own NVS, never in led_mode,
    // which every tier shares and would clamp to Off.
};

// Colour themes. kCustom uses the chosen colour (led_color); the others are
// fixed combos that every effect draws from.
enum Palette : std::uint8_t {
    kCustom = 0,
    kFire,
    kOcean,
    kAurora,
    kSunset,
    kCandy,
    kPolicePal,
    kForest,
    kPaletteCount,
};

struct PaletteDef {
    const char* name;
    std::uint8_t count;
    std::uint32_t colors[4]; // 0xRRGGBB
};

inline constexpr PaletteDef kPalettes[kPaletteCount] = {
    {"Colour", 1, {0}},
    {"Fire", 3, {0xFF2000, 0xFF7000, 0xFFC020}},
    {"Ocean", 3, {0x0030FF, 0x00A0E0, 0x00FFB0}},
    {"Aurora", 3, {0x10FF60, 0x00C0B0, 0x9020FF}},
    {"Sunset", 4, {0xFF4000, 0xFF0060, 0xA000C0, 0xFF9000}},
    {"Candy", 3, {0xFF40A0, 0x40C0FF, 0xFFE040}},
    {"Police", 2, {0xFF0010, 0x0030FF}},
    {"Forest", 3, {0x20A000, 0x80E000, 0x006030}},
};

} // namespace stackchan::app::led
