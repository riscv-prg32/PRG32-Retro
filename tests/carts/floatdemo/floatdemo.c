/* Float and 64-bit test cartridge: needs the soft-float helpers on the Amiga. */
#include <stdint.h>
#include "prg32.h"

static float ang, speed = 0.75f;
static int64_t total;
static double acc = 1.0;

void floatdemo_init(void) { total = 1; }

void floatdemo_update(void) {
    ang += speed;
    if (ang > 360.0f) ang -= 360.0f;
    total = total * 3 + (int64_t)ang;
    total %= 1000000007LL;
    acc = acc * 1.01 / (1.0 + ang / 1000.0);
}

void floatdemo_draw(void) {
    int x = (int)(ang * 0.8f);
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_rect(x, 90, 16, 16, PRG32_COLOR_WHITE);
    prg32_gfx_rect(0, 120, (int)(total % 320), 4, PRG32_COLOR_RED);
    prg32_gfx_rect(0, 130, (int)(acc * 100.0) % 320, 4, PRG32_COLOR_GREEN);
}
