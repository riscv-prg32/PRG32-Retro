#include "prg32.h"
static uint64_t t;
void bad_init(void) { prg32_tile_define(0, 0); }
void bad_update(void) { t++; }
void bad_draw(void) { float f = 1.5f; (void)f; }
