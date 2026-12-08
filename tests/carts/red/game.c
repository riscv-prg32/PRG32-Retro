/* A full red screen: the first program of the AmigaDOS exit test (A11). */
#include "prg32.h"
void red_init(void) {}
void red_update(void) {}
void red_draw(void) { prg32_gfx_clear(PRG32_COLOR_RED); }
