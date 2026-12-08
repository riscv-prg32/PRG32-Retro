/* Keyboard probe (assessment A10): counts the keys prg32_read_key() returns
   and shows the count as 16 bars between two lit markers. A keyboard that is
   never acknowledged stops after the first key, so the count stays at 1. */
#include "prg32.h"

static uint16_t keys;

static void row(int y, uint16_t v) {
    int i;
    for (i = 0; i < 18; ++i) {
        int lit = (i == 0 || i == 17) ? 1 : (v >> (16 - i)) & 1;
        prg32_gfx_rect(16 + i * 16, y, 10, 30, lit ? PRG32_COLOR_WHITE : PRG32_COLOR_BLACK);
    }
}

void keys_init(void) {}

void keys_update(void) {
    while (prg32_read_key()) ++keys;
}

void keys_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    row(80, keys);
}
