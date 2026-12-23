// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// Julius keeps every picture and the canvas as 32-bit pixels: 52 MB, where
// the badge has 28. In this port a stored pixel is 16 bits, RGB565, the
// panel's own format: the pictures take 13.4 MB and a tile is copied to the
// canvas as it is. A colour that the game passes around (color_t) stays
// 32 bits: its top byte can hold an alpha.
//
// Force-included into the four upstream files that touch stored pixels:
// core/image.c, graphics/image.c, graphics/graphics.c and graphics/video.c,
// as patch_engine.py changes them. The headers do not change: where they
// say color_t* for canvas memory (graphics_get_pixel(), the buffers of
// graphics_save_to_buffer()), the memory behind it is pixel_t.

#pragma once

#include <stdint.h>

#include "graphics/color.h"

typedef uint16_t pixel_t;

// COLOR_SG2_TRANSPARENT (0xf700ff, 0x781f in a .555 file) as a pixel.
#define JL_TRANSPARENT 0xF01F

static inline pixel_t jl_pixel(color_t c) {
    return (pixel_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

static inline color_t jl_color(pixel_t p) {
    if (p == JL_TRANSPARENT) {
        return COLOR_SG2_TRANSPARENT;
    }
    return (color_t)((p & 0xF800) << 8 | (p & 0xE000) << 3 | (p & 0x07E0) << 5 | (p & 0x0600) >> 1 |
                     (p & 0x001F) << 3 | (p & 0x001C) >> 2);
}

// A blend with a 5-bit alpha: s is the source channels times alpha, na is
// 32 - alpha.
#define JL_BLEND_RB(s, d, na) ((((s) + ((d) & 0xF81F) * (na)) >> 5) & 0xF81F)
#define JL_BLEND_G(s, d, na)  ((((s) + ((d) & 0x07E0) * (na)) >> 5) & 0x07E0)

// core/image.c's image_data() and its two siblings, which return stored
// pixels. Only graphics/image.c calls them.
const pixel_t* jl_image_data(int id);
const pixel_t* jl_image_data_letter(int letter_id);
const pixel_t* jl_image_data_enemy(int id);

// Once a frame: lets go of the empire map (4 MB) when nothing drew it for a
// few seconds.
void jl_image_frame(void);
