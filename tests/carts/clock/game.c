/* Clock probe (brief 6.9). Two rows of 16 bars, bit 15 on the left, each
   between two marker bars that are always lit: prg32_ticks_ms()/10 on top,
   the raster interrupt count below (rt_frames, a C64 runtime internal; this
   probe is C64 only). tools/clock_check.py reads them from VICE screenshots. */
#include "prg32.h"

extern volatile uint32_t rt_frames;

static void row(int y, uint16_t v) {
    int i;
    for (i = 0; i < 18; ++i) {
        int lit = (i == 0 || i == 17) ? 1 : (v >> (16 - i)) & 1;
        prg32_gfx_rect(16 + i * 16, y, 10, 30, lit ? PRG32_COLOR_WHITE : PRG32_COLOR_BLACK);
    }
}

void clock_init(void) {}
void clock_update(void) {}

void clock_draw(void) {
    uint16_t frames = (uint16_t)rt_frames;     /* read together: the same instant */
    uint16_t ms = (uint16_t)(prg32_ticks_ms() / 10u);
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    row(60, ms);
    row(150, frames);
}
