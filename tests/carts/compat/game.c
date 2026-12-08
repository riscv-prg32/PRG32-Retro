/* Firmware-compatibility probe for the host target (brief 6.4; assessment A1).
   Left half: green when prg32_buzzer_tone waited for its 100 ms tone, red
   when it returned at once. Right half: a 16x16 sprite on blue whose top
   half is white (transparent on the firmware) and bottom half black (drawn). */
#include "prg32.h"

static uint16_t sprite[256];
static int blocked;

void compat_init(void) {
    uint32_t t0;
    int i;
    for (i = 0; i < 256; ++i)
        sprite[i] = i < 128 ? PRG32_COLOR_WHITE : PRG32_COLOR_BLACK;
    t0 = prg32_ticks_ms();
    prg32_buzzer_tone(440, 100, 128);
    blocked = prg32_ticks_ms() - t0 >= 100;
}

void compat_update(void) {}

void compat_draw(void) {
    prg32_gfx_clear(PRG32_COLOR_BLUE);
    prg32_gfx_rect(0, 0, 160, 200, blocked ? PRG32_COLOR_GREEN : PRG32_COLOR_RED);
    prg32_sprite_draw_16x16(200, 100, sprite);
}
