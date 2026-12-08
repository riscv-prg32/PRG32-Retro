/*
 * Interface between the shared PRG32-retro runtime (prg32_common.c) and one
 * target (c64/, amiga/). Everything here uses PRG32 palette indices; each
 * target maps an index to a hardware colour. Coordinates passed to the rt_*
 * drawing primitives are already clipped to the 320x200 game area.
 *
 * Written in C89 so cc65 compiles it; `int` may be 16 bits.
 */
#ifndef PRG32_RETRO_RT_H
#define PRG32_RETRO_RT_H

#include "prg32.h"

extern uint16_t rt_palette[256];
extern const uint8_t prg32_font8[96][8];

uint8_t rt_index_for_rgb565(uint16_t color);

/* Provided by the target */
void rt_hw_init(void);
void rt_clear(uint8_t idx);
void rt_rect(int x, int y, int w, int h, uint8_t idx);
/* One 8x8 glyph fully inside the game area; bit 7 of each row is leftmost. */
void rt_glyph(int x, int y, const uint8_t *rows, uint8_t fg, uint8_t bg);
/* An RGB565 sprite, w and h multiples of 8, colour 0 transparent. May be
 * partly outside the game area. */
void rt_sprite_rgb(int x, int y, int w, int h, const uint16_t *pixels);
void rt_palette_changed(uint8_t idx);
#ifdef __CC65__
/* Optional fast path: draw a whole string whose x and y are multiples of 8.
 * Returns 0 when it does not apply. Text running past column 40 is cut. */
#define RT_HAS_TEXT_ALIGNED 1
/* prg32_gfx_rect and prg32_gfx_rect_indexed are in c64_draw.s */
#define RT_HAS_ASM_RECT 1
int rt_text_aligned(int x, int y, const char *s, uint8_t fg, uint8_t bg);
#endif
/* Show the frame just drawn at the next vertical blank. */
void rt_present(void);

#endif
