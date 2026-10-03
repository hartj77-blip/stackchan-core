/*******************************************************************************
 * Size: 15 px
 * Bpp: 1
 * Opts: --font DejaVuSansCondensed.ttf --size 15 --bpp 1 --format lvgl --no-compress --lv-include lgfx/Fonts/lvgl/lvgl.h -r 0x20-0x7E,0xB0,0xB7,0x2191,0x2193,0x2713,0x2026,0xD7 -o ui_luna_15.c
 ******************************************************************************/

#ifdef LV_LVGL_H_INCLUDE_SIMPLE
#include "lvgl.h"
#else
#include "lgfx/Fonts/lvgl/lvgl.h"
#endif

#ifndef UI_LUNA_15
#define UI_LUNA_15 1
#endif

#if UI_LUNA_15

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+0020 " " */
    0x0,

    /* U+0021 "!" */
    0xff, 0x30,

    /* U+0022 "\"" */
    0x99, 0x99,

    /* U+0023 "#" */
    0xa, 0x5, 0x4, 0x82, 0x47, 0xf8, 0x90, 0x50,
    0x48, 0xff, 0x12, 0x9, 0x5, 0x0,

    /* U+0024 "$" */
    0x10, 0x47, 0xf5, 0x92, 0x47, 0x87, 0x14, 0x59,
    0x7e, 0x10, 0x41, 0x0,

    /* U+0025 "%" */
    0x70, 0x91, 0x22, 0x24, 0x44, 0x88, 0xa0, 0xe4,
    0x1, 0x30, 0x69, 0x9, 0x23, 0x24, 0x44, 0x98,
    0x60,

    /* U+0026 "&" */
    0x3c, 0x22, 0x10, 0x8, 0x6, 0x3, 0x83, 0x67,
    0x12, 0x85, 0x43, 0x91, 0xc7, 0xb0,

    /* U+0027 "'" */
    0xf0,

    /* U+0028 "(" */
    0x49, 0x49, 0x24, 0x92, 0x24, 0x88,

    /* U+0029 ")" */
    0xc9, 0x12, 0x49, 0x24, 0xa4, 0xa0,

    /* U+002A "*" */
    0x10, 0x21, 0xf0, 0x87, 0xc2, 0x4, 0x0,

    /* U+002B "+" */
    0x8, 0x8, 0x8, 0x8, 0xff, 0x8, 0x8, 0x8,
    0x8, 0x8,

    /* U+002C "," */
    0x56,

    /* U+002D "-" */
    0xf0,

    /* U+002E "." */
    0xc0,

    /* U+002F "/" */
    0x10, 0x84, 0x62, 0x10, 0x8c, 0x42, 0x11, 0x88,
    0x0,

    /* U+0030 "0" */
    0x38, 0x8b, 0x14, 0x18, 0x30, 0x60, 0xc1, 0x83,
    0x8d, 0x11, 0xc0,

    /* U+0031 "1" */
    0xf3, 0xc1, 0x4, 0x10, 0x41, 0x4, 0x10, 0x41,
    0x3f,

    /* U+0032 "2" */
    0xfa, 0x30, 0x41, 0x4, 0x30, 0x84, 0x31, 0x8c,
    0x3f,

    /* U+0033 "3" */
    0xfa, 0x30, 0x41, 0xc, 0xc0, 0xc1, 0x4, 0x18,
    0xfe,

    /* U+0034 "4" */
    0xc, 0x18, 0x50, 0xa2, 0x44, 0x91, 0x22, 0xfe,
    0x8, 0x10, 0x20,

    /* U+0035 "5" */
    0x7c, 0x81, 0x2, 0x7, 0x80, 0x80, 0x81, 0x2,
    0x6, 0x17, 0xc0,

    /* U+0036 "6" */
    0x3e, 0x85, 0x4, 0xb, 0x98, 0xa0, 0xc1, 0x83,
    0x5, 0x11, 0xc0,

    /* U+0037 "7" */
    0xfc, 0x30, 0x82, 0x18, 0x61, 0x4, 0x30, 0x82,
    0x18,

    /* U+0038 "8" */
    0x7b, 0x38, 0x61, 0xcc, 0xc4, 0xe1, 0x86, 0x1c,
    0xde,

    /* U+0039 "9" */
    0x38, 0x8a, 0xc, 0x18, 0x30, 0x51, 0x9d, 0x2,
    0xa, 0x17, 0xc0,

    /* U+003A ":" */
    0xc3,

    /* U+003B ";" */
    0x50, 0x5, 0x60,

    /* U+003C "<" */
    0x1, 0x87, 0x8e, 0x1c, 0xe, 0x1, 0xc0, 0x3c,
    0x3,

    /* U+003D "=" */
    0xff, 0x0, 0x0, 0xff,

    /* U+003E ">" */
    0xc0, 0x38, 0x7, 0x80, 0x70, 0x38, 0xe1, 0xc1,
    0x80,

    /* U+003F "?" */
    0x74, 0x42, 0x11, 0x98, 0x84, 0x20, 0x8, 0x40,

    /* U+0040 "@" */
    0xf, 0x83, 0xc, 0x60, 0x24, 0x3, 0x8f, 0x99,
    0x99, 0x90, 0x99, 0x9, 0x99, 0xa8, 0xec, 0x40,
    0x6, 0x4, 0x30, 0xc0, 0xf0,

    /* U+0041 "A" */
    0xc, 0xe, 0x7, 0x2, 0x83, 0x61, 0x90, 0x88,
    0x46, 0x7f, 0x20, 0x90, 0x78, 0x10,

    /* U+0042 "B" */
    0xf9, 0x1a, 0x14, 0x28, 0x5f, 0x21, 0x41, 0x83,
    0x6, 0x1f, 0xe0,

    /* U+0043 "C" */
    0x1e, 0x61, 0x40, 0x80, 0x80, 0x80, 0x80, 0x80,
    0x80, 0x40, 0x61, 0x1e,

    /* U+0044 "D" */
    0xf8, 0x86, 0x82, 0x81, 0x81, 0x81, 0x81, 0x81,
    0x81, 0x82, 0x86, 0xf8,

    /* U+0045 "E" */
    0xfe, 0x8, 0x20, 0x83, 0xf8, 0x20, 0x82, 0x8,
    0x3f,

    /* U+0046 "F" */
    0xfc, 0x21, 0x8, 0x7e, 0x10, 0x84, 0x21, 0x0,

    /* U+0047 "G" */
    0x3e, 0x63, 0x40, 0x80, 0x80, 0x80, 0x87, 0x81,
    0x81, 0x41, 0x61, 0x3e,

    /* U+0048 "H" */
    0x83, 0x6, 0xc, 0x18, 0x3f, 0xe0, 0xc1, 0x83,
    0x6, 0xc, 0x10,

    /* U+0049 "I" */
    0xff, 0xf0,

    /* U+004A "J" */
    0x24, 0x92, 0x49, 0x24, 0x92, 0x70,

    /* U+004B "K" */
    0x87, 0x1a, 0x65, 0x8e, 0x18, 0x38, 0x58, 0x99,
    0x12, 0x34, 0x30,

    /* U+004C "L" */
    0x82, 0x8, 0x20, 0x82, 0x8, 0x20, 0x82, 0x8,
    0x3f,

    /* U+004D "M" */
    0xc1, 0xe0, 0xf8, 0xf4, 0x5a, 0x2d, 0xb6, 0x53,
    0x29, 0x9c, 0xc4, 0x60, 0x30, 0x10,

    /* U+004E "N" */
    0xc3, 0x87, 0x8d, 0x1b, 0x32, 0x64, 0xcd, 0x8b,
    0x1e, 0x1c, 0x30,

    /* U+004F "O" */
    0x3e, 0x31, 0x90, 0x50, 0x18, 0xc, 0x6, 0x3,
    0x1, 0x80, 0xa0, 0x98, 0xc7, 0xc0,

    /* U+0050 "P" */
    0xfa, 0x38, 0x61, 0x86, 0x3f, 0xa0, 0x82, 0x8,
    0x20,

    /* U+0051 "Q" */
    0x3e, 0x31, 0x90, 0x50, 0x18, 0xc, 0x6, 0x3,
    0x1, 0x80, 0xa0, 0x98, 0xc3, 0xc0, 0x20, 0x18,

    /* U+0052 "R" */
    0xf9, 0x1a, 0x14, 0x28, 0x51, 0x3e, 0x44, 0x8d,
    0xa, 0x1c, 0x10,

    /* U+0053 "S" */
    0x7f, 0x86, 0x4, 0xc, 0xf, 0xf, 0x3, 0x2,
    0x6, 0x1f, 0xc0,

    /* U+0054 "T" */
    0xff, 0x8, 0x8, 0x8, 0x8, 0x8, 0x8, 0x8,
    0x8, 0x8, 0x8, 0x8,

    /* U+0055 "U" */
    0x83, 0x6, 0xc, 0x18, 0x30, 0x60, 0xc1, 0x83,
    0x5, 0x11, 0xc0,

    /* U+0056 "V" */
    0xc0, 0xa0, 0xd0, 0x4c, 0x22, 0x31, 0x10, 0xc8,
    0x6c, 0x14, 0xa, 0x7, 0x1, 0x80,

    /* U+0057 "W" */
    0x43, 0x1a, 0x18, 0xd1, 0xc4, 0xca, 0x26, 0x51,
    0x12, 0xd8, 0x92, 0xc5, 0x94, 0x38, 0xa1, 0xc5,
    0x6, 0x38, 0x30, 0xc0,

    /* U+0058 "X" */
    0x61, 0x11, 0x8c, 0x82, 0xc1, 0xc0, 0x60, 0x70,
    0x28, 0x32, 0x11, 0x18, 0x48, 0x30,

    /* U+0059 "Y" */
    0x83, 0x8d, 0x13, 0x62, 0x82, 0x4, 0x8, 0x10,
    0x20, 0x40, 0x80,

    /* U+005A "Z" */
    0xff, 0x3, 0x6, 0x4, 0xc, 0x18, 0x18, 0x30,
    0x20, 0x60, 0xc0, 0xff,

    /* U+005B "[" */
    0xf2, 0x49, 0x24, 0x92, 0x49, 0xc0,

    /* U+005C "\\" */
    0x86, 0x10, 0x84, 0x30, 0x84, 0x21, 0x84, 0x21,
    0x0,

    /* U+005D "]" */
    0xe4, 0x92, 0x49, 0x24, 0x93, 0xc0,

    /* U+005E "^" */
    0x8, 0xe, 0xd, 0x84, 0x64, 0x10,

    /* U+005F "_" */
    0xfe,

    /* U+0060 "`" */
    0xc8, 0x80,

    /* U+0061 "a" */
    0xfa, 0x30, 0x41, 0x7e, 0x18, 0x63, 0x74,

    /* U+0062 "b" */
    0x82, 0x8, 0x2e, 0xca, 0x18, 0x61, 0x86, 0x1c,
    0xae,

    /* U+0063 "c" */
    0x3d, 0x8, 0x20, 0x82, 0x8, 0x10, 0x3c,

    /* U+0064 "d" */
    0x4, 0x10, 0x5d, 0x4e, 0x18, 0x61, 0x86, 0x14,
    0xdd,

    /* U+0065 "e" */
    0x38, 0x8a, 0xc, 0x1f, 0xf0, 0x20, 0x21, 0x3e,

    /* U+0066 "f" */
    0x3a, 0x11, 0xe4, 0x21, 0x8, 0x42, 0x10, 0x80,

    /* U+0067 "g" */
    0x75, 0x38, 0x61, 0x86, 0x18, 0x53, 0x74, 0x10,
    0x9e,

    /* U+0068 "h" */
    0x82, 0x8, 0x2e, 0xce, 0x18, 0x61, 0x86, 0x18,
    0x61,

    /* U+0069 "i" */
    0xdf, 0xf0,

    /* U+006A "j" */
    0x24, 0x12, 0x49, 0x24, 0x92, 0x70,

    /* U+006B "k" */
    0x82, 0x8, 0x23, 0x9a, 0xce, 0x38, 0xa2, 0x49,
    0xa3,

    /* U+006C "l" */
    0xff, 0xf0,

    /* U+006D "m" */
    0xb9, 0xd9, 0xce, 0x10, 0xc2, 0x18, 0x43, 0x8,
    0x61, 0xc, 0x21, 0x84, 0x20,

    /* U+006E "n" */
    0xbb, 0x38, 0x61, 0x86, 0x18, 0x61, 0x84,

    /* U+006F "o" */
    0x38, 0x8a, 0xc, 0x18, 0x30, 0x60, 0xa2, 0x38,

    /* U+0070 "p" */
    0xbb, 0x28, 0x61, 0x86, 0x18, 0x72, 0xba, 0x8,
    0x20,

    /* U+0071 "q" */
    0x75, 0x38, 0x61, 0x86, 0x18, 0x53, 0x74, 0x10,
    0x41,

    /* U+0072 "r" */
    0xbc, 0x88, 0x88, 0x88, 0x80,

    /* U+0073 "s" */
    0x7e, 0x18, 0x30, 0x78, 0x30, 0x61, 0xf8,

    /* U+0074 "t" */
    0x42, 0x11, 0xf4, 0x21, 0x8, 0x42, 0x10, 0x70,

    /* U+0075 "u" */
    0x86, 0x18, 0x61, 0x86, 0x18, 0x73, 0x74,

    /* U+0076 "v" */
    0x42, 0x42, 0x42, 0x66, 0x24, 0x24, 0x3c, 0x18,
    0x18,

    /* U+0077 "w" */
    0x88, 0xce, 0x65, 0x3a, 0xb5, 0x5a, 0xa9, 0x8c,
    0xc6, 0x63, 0x0,

    /* U+0078 "x" */
    0x42, 0x24, 0x3c, 0x18, 0x18, 0x18, 0x24, 0x66,
    0x42,

    /* U+0079 "y" */
    0x42, 0x42, 0x46, 0x24, 0x24, 0x2c, 0x18, 0x18,
    0x18, 0x10, 0x10, 0x60,

    /* U+007A "z" */
    0xfc, 0x30, 0x84, 0x30, 0x84, 0x30, 0xfc,

    /* U+007B "{" */
    0x19, 0x8, 0x42, 0x10, 0x98, 0x21, 0x8, 0x42,
    0x10, 0x60,

    /* U+007C "|" */
    0xff, 0xff,

    /* U+007D "}" */
    0xc0, 0x82, 0x8, 0x20, 0x82, 0x7, 0x20, 0x82,
    0x8, 0x20, 0x8c, 0x0,

    /* U+007E "~" */
    0x70, 0xc7, 0x80,

    /* U+00B0 "°" */
    0x69, 0x99, 0x60,

    /* U+00B7 "·" */
    0xc0,

    /* U+00D7 "×" */
    0x1, 0x85, 0x19, 0x63, 0x87, 0xb, 0x23, 0x82,
    0x0,

    /* U+2026 "…" */
    0x84, 0x30, 0x84,

    /* U+2191 "↑" */
    0x23, 0xbf, 0x52, 0x10, 0x84, 0x21, 0x8,

    /* U+2193 "↓" */
    0x21, 0x8, 0x42, 0x10, 0x95, 0xfb, 0x88,

    /* U+2713 "✓" */
    0x6, 0x8, 0x20, 0xc1, 0x14, 0x38, 0x20
};


/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 69, .box_w = 1, .box_h = 1, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 1, .adv_w = 86, .box_w = 1, .box_h = 12, .ofs_x = 2, .ofs_y = 0},
    {.bitmap_index = 3, .adv_w = 99, .box_w = 4, .box_h = 4, .ofs_x = 1, .ofs_y = 8},
    {.bitmap_index = 5, .adv_w = 181, .box_w = 9, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 19, .adv_w = 137, .box_w = 6, .box_h = 15, .ofs_x = 1, .ofs_y = -3},
    {.bitmap_index = 31, .adv_w = 205, .box_w = 11, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 48, .adv_w = 168, .box_w = 9, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 62, .adv_w = 59, .box_w = 1, .box_h = 4, .ofs_x = 1, .ofs_y = 8},
    {.bitmap_index = 63, .adv_w = 84, .box_w = 3, .box_h = 15, .ofs_x = 1, .ofs_y = -3},
    {.bitmap_index = 69, .adv_w = 84, .box_w = 3, .box_h = 15, .ofs_x = 1, .ofs_y = -3},
    {.bitmap_index = 75, .adv_w = 108, .box_w = 7, .box_h = 7, .ofs_x = 0, .ofs_y = 5},
    {.bitmap_index = 82, .adv_w = 181, .box_w = 8, .box_h = 10, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 92, .adv_w = 69, .box_w = 2, .box_h = 4, .ofs_x = 1, .ofs_y = -2},
    {.bitmap_index = 93, .adv_w = 78, .box_w = 4, .box_h = 1, .ofs_x = 1, .ofs_y = 4},
    {.bitmap_index = 94, .adv_w = 69, .box_w = 1, .box_h = 2, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 95, .adv_w = 73, .box_w = 5, .box_h = 13, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 104, .adv_w = 137, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 115, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 124, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 133, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 142, .adv_w = 137, .box_w = 7, .box_h = 12, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 153, .adv_w = 137, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 164, .adv_w = 137, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 175, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 184, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 193, .adv_w = 137, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 204, .adv_w = 73, .box_w = 1, .box_h = 8, .ofs_x = 2, .ofs_y = 0},
    {.bitmap_index = 205, .adv_w = 73, .box_w = 2, .box_h = 10, .ofs_x = 1, .ofs_y = -2},
    {.bitmap_index = 208, .adv_w = 181, .box_w = 9, .box_h = 8, .ofs_x = 1, .ofs_y = 1},
    {.bitmap_index = 217, .adv_w = 181, .box_w = 8, .box_h = 4, .ofs_x = 1, .ofs_y = 3},
    {.bitmap_index = 221, .adv_w = 181, .box_w = 9, .box_h = 8, .ofs_x = 1, .ofs_y = 1},
    {.bitmap_index = 230, .adv_w = 115, .box_w = 5, .box_h = 12, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 238, .adv_w = 216, .box_w = 12, .box_h = 14, .ofs_x = 1, .ofs_y = -3},
    {.bitmap_index = 259, .adv_w = 148, .box_w = 9, .box_h = 12, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 273, .adv_w = 148, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 284, .adv_w = 151, .box_w = 8, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 296, .adv_w = 166, .box_w = 8, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 308, .adv_w = 136, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 317, .adv_w = 124, .box_w = 5, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 325, .adv_w = 167, .box_w = 8, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 337, .adv_w = 162, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 348, .adv_w = 64, .box_w = 1, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 350, .adv_w = 64, .box_w = 3, .box_h = 15, .ofs_x = -1, .ofs_y = -3},
    {.bitmap_index = 356, .adv_w = 142, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 367, .adv_w = 120, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 376, .adv_w = 186, .box_w = 9, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 390, .adv_w = 161, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 401, .adv_w = 170, .box_w = 9, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 415, .adv_w = 130, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 424, .adv_w = 170, .box_w = 9, .box_h = 14, .ofs_x = 1, .ofs_y = -2},
    {.bitmap_index = 440, .adv_w = 150, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 451, .adv_w = 137, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 462, .adv_w = 132, .box_w = 8, .box_h = 12, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 474, .adv_w = 158, .box_w = 7, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 485, .adv_w = 148, .box_w = 9, .box_h = 12, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 499, .adv_w = 214, .box_w = 13, .box_h = 12, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 519, .adv_w = 148, .box_w = 9, .box_h = 12, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 533, .adv_w = 132, .box_w = 7, .box_h = 12, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 544, .adv_w = 148, .box_w = 8, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 556, .adv_w = 84, .box_w = 3, .box_h = 14, .ofs_x = 1, .ofs_y = -2},
    {.bitmap_index = 562, .adv_w = 73, .box_w = 5, .box_h = 13, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 571, .adv_w = 84, .box_w = 3, .box_h = 14, .ofs_x = 1, .ofs_y = -2},
    {.bitmap_index = 577, .adv_w = 181, .box_w = 9, .box_h = 5, .ofs_x = 1, .ofs_y = 7},
    {.bitmap_index = 583, .adv_w = 108, .box_w = 7, .box_h = 1, .ofs_x = 0, .ofs_y = -4},
    {.bitmap_index = 584, .adv_w = 108, .box_w = 3, .box_h = 3, .ofs_x = 1, .ofs_y = 10},
    {.bitmap_index = 586, .adv_w = 132, .box_w = 6, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 593, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 602, .adv_w = 119, .box_w = 6, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 609, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 618, .adv_w = 133, .box_w = 7, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 626, .adv_w = 76, .box_w = 5, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 634, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = -3},
    {.bitmap_index = 643, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 652, .adv_w = 60, .box_w = 1, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 654, .adv_w = 60, .box_w = 3, .box_h = 15, .ofs_x = -1, .ofs_y = -3},
    {.bitmap_index = 660, .adv_w = 125, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 669, .adv_w = 60, .box_w = 1, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 671, .adv_w = 210, .box_w = 11, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 684, .adv_w = 137, .box_w = 6, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 691, .adv_w = 132, .box_w = 7, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 699, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = -3},
    {.bitmap_index = 708, .adv_w = 137, .box_w = 6, .box_h = 12, .ofs_x = 1, .ofs_y = -3},
    {.bitmap_index = 717, .adv_w = 89, .box_w = 4, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 722, .adv_w = 113, .box_w = 6, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 729, .adv_w = 85, .box_w = 5, .box_h = 12, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 737, .adv_w = 137, .box_w = 6, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 744, .adv_w = 128, .box_w = 8, .box_h = 9, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 753, .adv_w = 177, .box_w = 9, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 764, .adv_w = 128, .box_w = 8, .box_h = 9, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 773, .adv_w = 128, .box_w = 8, .box_h = 12, .ofs_x = 0, .ofs_y = -3},
    {.bitmap_index = 785, .adv_w = 113, .box_w = 6, .box_h = 9, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 792, .adv_w = 137, .box_w = 5, .box_h = 15, .ofs_x = 2, .ofs_y = -3},
    {.bitmap_index = 802, .adv_w = 73, .box_w = 1, .box_h = 16, .ofs_x = 2, .ofs_y = -4},
    {.bitmap_index = 804, .adv_w = 137, .box_w = 6, .box_h = 15, .ofs_x = 2, .ofs_y = -3},
    {.bitmap_index = 816, .adv_w = 181, .box_w = 9, .box_h = 2, .ofs_x = 1, .ofs_y = 4},
    {.bitmap_index = 819, .adv_w = 108, .box_w = 4, .box_h = 5, .ofs_x = 1, .ofs_y = 7},
    {.bitmap_index = 822, .adv_w = 69, .box_w = 1, .box_h = 2, .ofs_x = 1, .ofs_y = 5},
    {.bitmap_index = 823, .adv_w = 181, .box_w = 7, .box_h = 10, .ofs_x = 2, .ofs_y = 0},
    {.bitmap_index = 832, .adv_w = 216, .box_w = 11, .box_h = 2, .ofs_x = 2, .ofs_y = 0},
    {.bitmap_index = 835, .adv_w = 181, .box_w = 5, .box_h = 11, .ofs_x = 3, .ofs_y = 0},
    {.bitmap_index = 842, .adv_w = 181, .box_w = 5, .box_h = 11, .ofs_x = 3, .ofs_y = 0},
    {.bitmap_index = 849, .adv_w = 181, .box_w = 7, .box_h = 8, .ofs_x = 2, .ofs_y = 1}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/

static const uint16_t unicode_list_1[] = {
    0x0, 0x7, 0x27, 0x1f76, 0x20e1, 0x20e3, 0x2663
};

/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 32, .range_length = 95, .glyph_id_start = 1,
        .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0, .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY
    },
    {
        .range_start = 176, .range_length = 9828, .glyph_id_start = 96,
        .unicode_list = unicode_list_1, .glyph_id_ofs_list = NULL, .list_length = 7, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
    }
};



/*--------------------
 *  ALL CUSTOM DATA
 *--------------------*/

#if LVGL_VERSION_MAJOR >= 8
/*Store all the custom data of the font*/
static const lv_font_fmt_txt_dsc_t font_dsc = {
#else
static lv_font_fmt_txt_dsc_t font_dsc = {
#endif
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = NULL,
    .kern_scale = 0,
    .cmap_num = 2,
    .bpp = 1,
    .kern_classes = 0,
    .bitmap_format = 0,
#if LVGL_VERSION_MAJOR >= 8
#endif
};


/*-----------------
 *  PUBLIC FONT
 *----------------*/

/*Initialize a public general font descriptor*/
#if LVGL_VERSION_MAJOR >= 8
const lv_font_t ui_luna_15 = {
#else
lv_font_t ui_luna_15 = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 17,          /*The maximum line height required by the font*/
    .base_line = 4,             /*Baseline measured from the bottom of the line*/
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = -1,
    .underline_thickness = 1,
#endif
    .dsc = &font_dsc           /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
};



#endif /*#if UI_LUNA_15*/

