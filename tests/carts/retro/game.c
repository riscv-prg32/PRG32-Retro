/* Target-behaviour probe for the emulators (assessment A6, A7, A19).
   Frame 1 draws an indexed rectangle (palette entry 9, red) and nothing ever
   clears it (A19: the framebuffer persists). Frame 20 sets entry 9 to green
   (A6: pixels already drawn change colour). A 16x16 sprite is drawn every
   frame from the same buffer, red until frame 30 and then rewritten in place
   with yellow (A7: the sprite cache sees the new pixels). After that the
   screen must show green and yellow and no red. */
#include "prg32.h"

static uint16_t sprite[256];
static uint32_t frame;

static void fill(uint16_t c) {
    int i;
    for (i = 0; i < 256; ++i) sprite[i] = c;
}

void retro_init(void) {
    prg32_palette_set(9, PRG32_COLOR_RED);
    fill(PRG32_COLOR_RED);
}

void retro_update(void) {
    ++frame;
    if (frame == 20) prg32_palette_set(9, PRG32_COLOR_GREEN);
    if (frame == 30) fill(PRG32_COLOR_YELLOW);
}

void retro_draw(void) {
    if (frame == 1) {
        prg32_gfx_clear(PRG32_COLOR_BLACK);
        prg32_gfx_rect_indexed(32, 64, 96, 64, 9);
    }
    prg32_sprite_draw_16x16(200, 96, sprite);
}
