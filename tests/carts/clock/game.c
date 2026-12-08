/* Clock probe (brief 6.9). Two rows of 16 bars, bit 15 on the left, each
   between two marker bars that are always lit: prg32_ticks_ms()/10 on top,
   the raster interrupt count below (rt_frames, a C64 runtime internal; this
   probe is C64 only), and the largest prg32_ticks_ms() % 20 seen, which stays
   0 with a clock that only steps once a frame (finding A8).
   tools/clock_check.py reads them from VICE screenshots. */
#include "prg32.h"

extern volatile uint32_t rt_frames;

static void row(int y, uint16_t v) {
    int i;
    for (i = 0; i < 18; ++i) {
        int lit = (i == 0 || i == 17) ? 1 : (v >> (16 - i)) & 1;
        prg32_gfx_rect(16 + i * 16, y, 10, 30, lit ? PRG32_COLOR_WHITE : PRG32_COLOR_BLACK);
    }
}

static uint16_t max_rem;

void clock_init(void) {}
void clock_update(void) {
    uint16_t r = (uint16_t)(prg32_ticks_ms() % 20u);
    if (r > max_rem) max_rem = r;
}

void clock_draw(void) {
    uint16_t frames = (uint16_t)rt_frames;     /* read together: the same instant */
    uint16_t ms = (uint16_t)(prg32_ticks_ms() / 10u);
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    row(60, ms);
    row(110, frames);
    row(160, max_rem);
}
