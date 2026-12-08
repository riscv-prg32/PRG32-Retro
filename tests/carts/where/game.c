/* Where did the loader put the program? Green if its code is above chip RAM
 * (2 MB), i.e. in fast RAM; red if it is in chip RAM. Amiga memory-split test. */
#include "prg32.h"
void where_init(void) {}
void where_update(void) {}
void where_draw(void) {
    unsigned long at = (unsigned long)(void *)where_draw;
    prg32_gfx_clear(at >= 0x200000ul ? PRG32_COLOR_GREEN : PRG32_COLOR_RED);
}
