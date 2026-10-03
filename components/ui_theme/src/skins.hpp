// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include "ui_theme/theme.hpp"

// The four skins (one file each) and what they share.
namespace stackchan::ui::detail {

const Skin& default_skin();
const Skin& aqua_skin(bool graphite);
const Skin& luna_skin();
const Skin& terminal_skin();

// Generated LVGL fonts (fonts/*.c), used through lgfx::LVGLfont.
extern const lgfx::IFont* const kAqua15;
extern const lgfx::IFont* const kAqua13;
extern const lgfx::IFont* const kAquaB15;
extern const lgfx::IFont* const kAquaB13;
extern const lgfx::IFont* const kAquaB26;
extern const lgfx::IFont* const kLuna13;
extern const lgfx::IFont* const kLuna15;
extern const lgfx::IFont* const kLunaB13;
extern const lgfx::IFont* const kLunaB24;
extern const lgfx::IFont* const kLunaTitle;
extern const lgfx::IFont* const kTerm16;
extern const lgfx::IFont* const kTerm32;

inline Rgb hex(std::uint32_t v)
{
    return {static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v)};
}

// Text with an explicit font and datum (lgfx state is per canvas: set it all).
void put(Canvas& cv, const lgfx::IFont* f, const char* s, int x, int y, Rgb c,
         lgfx::textdatum_t datum = lgfx::textdatum_t::middle_left);

// The strip line's glyph, about 12 x 16 around (cx, cy): a quaver while
// playing, two bars when paused, nothing for None.
void line_glyph(Canvas& cv, HudView::LineIcon icon, int cx, int cy, Rgb c);

} // namespace stackchan::ui::detail
