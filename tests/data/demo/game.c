#include "prg32.h"

typedef struct { int x; int y; uint16_t color; } thing_t;
static thing_t things[2];
static int total;

void demo_init(void) {
    things[0] = (thing_t){-40, 60, PRG32_COLOR_RED};
    total = 0;
    for (int i = 0; i < 2; ++i) {
        total += things[i].x;
    }
    int big = 256 * 760;        /* overflows a 16-bit int */
    total += big;
}

void demo_update(void) {
    uint32_t input = prg32_input_read();
    if (input & PRG32_BTN_LEFT) total--;
}

void demo_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_rect(things[0].x, things[0].y, 8, 8, things[0].color);
    prg32_gfx_text8(8, 8, "DEMO", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
}
