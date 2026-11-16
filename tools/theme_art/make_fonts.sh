#!/bin/sh
# Generate the UI theme fonts (components/ui_theme/fonts/*.c) with lv_font_conv.
#   make_fonts.sh FONTS_DIR        (FONTS_DIR from fetch_fonts.sh)
# The output is LVGL-format C that M5GFX draws through lgfx::LVGLfont, made
# to compile against M5GFX's LVGL shim (no glyph cache, M5GFX's version test).
set -e
F=$(cd "${1:-fonts}" && pwd)
OUT=$(cd "$(dirname "$0")/../../components/ui_theme/fonts" && pwd)
INC="lgfx/Fonts/lvgl/lvgl.h"
LAT="0x20-0x7E,0xB0,0xB7,0x2191,0x2193,0x2713,0x2026,0xD7"
TRM="0x20-0x7E,0xB0,0xB7,0xB9,0xB2,0xB3,0x2074-0x2076,0x25A0,0x25C0,0x25B6,0x25B2,0x2191,0x2193,0x2500-0x2503,0x250C,0x2510,0x2514,0x2518,0x251C,0x2524,0x2550,0x2551,0x2588,0x258C,0x2590,0x2591-0x2593,0x25CF,0x25CB,0x2665,0x266A,0x2016,0x2026"
CLK="0x20,0x2E,0x30-0x3A,0x41,0x4D,0x50"
gen() { # name ttf size bpp range
    (cd "$F" && npx -y lv_font_conv@1.5.2 --font "$2" --size "$3" --bpp "$4" --format lvgl --no-compress \
        --lv-include "$INC" -r "$5" -o "$OUT/$1.c")
    # No local paths in the header comment (the repo is public).
    sed -i -E 's#(-o )[^ ]*/(ui_[a-z0-9_]+\.c)#\1\2#' "$OUT/$1.c"
    sed -i -e '/lv_font_fmt_txt_glyph_cache_t cache;/d' -e '/\.cache = &cache/d' \
        -e 's/#if LV_VERSION_CHECK(8, 0, 0)/#if LVGL_VERSION_MAJOR >= 8/' "$OUT/$1.c"
}
# Sizes for a 2" 320x240 screen read from a desk away: body text at least
# 13-15 px, values 22-26 px. (Desktop sizes - Aqua's 13 pt, XP's 8 pt Tahoma -
# are far too small here.)
gen ui_aqua_15 DejaVuSans.ttf 15 4 "$LAT"
gen ui_aqua_13 DejaVuSans.ttf 13 4 "$LAT"
gen ui_aqua_b15 DejaVuSans-Bold.ttf 15 4 "$LAT"
gen ui_aqua_b13 DejaVuSans-Bold.ttf 13 4 "$LAT"
gen ui_aqua_b26 DejaVuSans-Bold.ttf 26 4 "0x20-0x7E,0xB0"
gen ui_luna_13 DejaVuSansCondensed.ttf 13 1 "$LAT"
gen ui_luna_15 DejaVuSansCondensed.ttf 15 1 "$LAT"
gen ui_luna_b13 DejaVuSansCondensed-Bold.ttf 13 1 "$LAT"
gen ui_luna_b24 DejaVuSansCondensed-Bold.ttf 24 1 "0x20-0x7E,0xB0"
gen ui_luna_title FiraSans-Bold.ttf 16 4 "0x20-0x7E,0xB0,0x2026"
gen ui_term_16 unscii-16.ttf 16 1 "$TRM"
gen ui_term_32 unscii-16.ttf 32 1 "0x20-0x7E,0xB0,0x25A0,0x25B6,0x25C0,0x2016,0x2665"
# Clock digits (time and AM / PM only).
gen ui_aqua_clock DejaVuSans.ttf 64 4 "$CLK"
gen ui_luna_clock DejaVuSansCondensed-Bold.ttf 44 4 "$CLK"
# The read-along player's one big word (condensed: long words still fit).
gen ui_word_44 DejaVuSansCondensed-Bold.ttf 44 4 "0x20-0x7E"
gen ui_term_48 unscii-16.ttf 48 1 "0x20-0x7E"
# The read-along reading page: the reader's size ladder 22 / 30 / 44 / 60 / 80
# in Sans (the word font above is its 44) and Serif (to 60). The big ones are
# 2 bpp: at that size four shades of edge look the same and take half the flash.
gen ui_read_sans_22 DejaVuSansCondensed-Bold.ttf 22 4 "0x20-0x7E"
gen ui_read_sans_30 DejaVuSansCondensed-Bold.ttf 30 4 "0x20-0x7E"
gen ui_read_sans_60 DejaVuSansCondensed-Bold.ttf 60 2 "0x20-0x7E"
gen ui_read_sans_80 DejaVuSansCondensed-Bold.ttf 80 2 "0x20-0x7E"
gen ui_read_serif_22 DejaVuSerifCondensed-Bold.ttf 22 4 "0x20-0x7E"
gen ui_read_serif_30 DejaVuSerifCondensed-Bold.ttf 30 4 "0x20-0x7E"
gen ui_read_serif_44 DejaVuSerifCondensed-Bold.ttf 44 2 "0x20-0x7E"
gen ui_read_serif_60 DejaVuSerifCondensed-Bold.ttf 60 2 "0x20-0x7E"
ls -la "$OUT"
