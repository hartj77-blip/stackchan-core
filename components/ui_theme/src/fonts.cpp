// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "skins.hpp"

#include "lgfx/Fonts/lvgl/lvgl.h"

// The theme fonts, generated with lv_font_conv (see fonts/ and the firmware
// CLAUDE.md): DejaVu Sans (Aqua), DejaVu Sans Condensed + Fira Sans Bold
// (Luna), unscii-16 (Terminal). Static data in flash; no RAM.
extern "C" {
extern const lv_font_t ui_aqua_15, ui_aqua_13, ui_aqua_b15, ui_aqua_b13, ui_aqua_b26, ui_luna_13, ui_luna_15, ui_luna_b13, ui_luna_b24, ui_luna_title, ui_term_16, ui_term_32, ui_aqua_clock, ui_luna_clock, ui_word_44, ui_term_48;
}

namespace stackchan::ui::detail {

namespace {
const lgfx::LVGLfont kFonts[] = {
    lgfx::LVGLfont(&ui_aqua_15),
    lgfx::LVGLfont(&ui_aqua_13),
    lgfx::LVGLfont(&ui_aqua_b15),
    lgfx::LVGLfont(&ui_aqua_b13),
    lgfx::LVGLfont(&ui_aqua_b26),
    lgfx::LVGLfont(&ui_luna_13),
    lgfx::LVGLfont(&ui_luna_15),
    lgfx::LVGLfont(&ui_luna_b13),
    lgfx::LVGLfont(&ui_luna_b24),
    lgfx::LVGLfont(&ui_luna_title),
    lgfx::LVGLfont(&ui_term_16),
    lgfx::LVGLfont(&ui_term_32),
    lgfx::LVGLfont(&ui_aqua_clock),
    lgfx::LVGLfont(&ui_luna_clock),
    lgfx::LVGLfont(&ui_word_44),
    lgfx::LVGLfont(&ui_term_48),
};
} // namespace

const lgfx::IFont* const kAqua15 = &kFonts[0];
const lgfx::IFont* const kAqua13 = &kFonts[1];
const lgfx::IFont* const kAquaB15 = &kFonts[2];
const lgfx::IFont* const kAquaB13 = &kFonts[3];
const lgfx::IFont* const kAquaB26 = &kFonts[4];
const lgfx::IFont* const kLuna13 = &kFonts[5];
const lgfx::IFont* const kLuna15 = &kFonts[6];
const lgfx::IFont* const kLunaB13 = &kFonts[7];
const lgfx::IFont* const kLunaB24 = &kFonts[8];
const lgfx::IFont* const kLunaTitle = &kFonts[9];
const lgfx::IFont* const kTerm16 = &kFonts[10];
const lgfx::IFont* const kTerm32 = &kFonts[11];
const lgfx::IFont* const kAquaClock = &kFonts[12];
const lgfx::IFont* const kLunaClock = &kFonts[13];
const lgfx::IFont* const kWord44 = &kFonts[14];
const lgfx::IFont* const kTerm48 = &kFonts[15];

} // namespace stackchan::ui::detail
