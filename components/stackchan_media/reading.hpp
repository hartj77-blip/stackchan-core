// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include "screens.hpp"
#include "ui_theme/theme.hpp"

// Read-along books: how the reader likes the page (size, colours, type,
// one word or lines) and the book's chapters. The player draws the page
// (ui::draw_reading); its More page opens these screens.
namespace stackchan::app::reading {

struct Prefs {
    ui::ReadColors colors = ui::ReadColors::Theme;
    bool serif = false;
    int size = 1; // S M L XL = 0..3
    bool lines = false;
};

// Loads the saved choice (media::init, an internal-RAM stack).
void load();
Prefs prefs();
// Applies at once; saved to NVS on demo_loop's next tick.
void set(const Prefs& p);

// Text: Size / Colours / Font / Show, saved as they're tapped.
screens::Screen& text_screen();
// The book's chapters: tap one to go there.
screens::Screen& chapters_screen();
// Previous restarts the chapter unless it just began (4 s), as the web player.
void step_chapter(int dir);

} // namespace stackchan::app::reading
