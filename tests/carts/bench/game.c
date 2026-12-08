#include "prg32.h"
static char lines[6][24];
static void put_num(char *p, uint32_t v) {
    char t[12]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    *p = 0;
}
static void label(int i, const char *name, uint32_t ms) {
    char *p = lines[i];
    while (*name) *p++ = *name++;
    put_num(p, ms);
}
void bench_init(void) {
    uint32_t t; int i;
    t = prg32_ticks_ms(); for (i = 0; i < 100; ++i) prg32_gfx_rect(128, 4, 64, 8, PRG32_COLOR_CYAN);
    label(0, "RECT64x8 x100 MS ", prg32_ticks_ms() - t);
    t = prg32_ticks_ms(); for (i = 0; i < 100; ++i) prg32_gfx_rect(100 + (i & 7), 100, 8, 8, PRG32_COLOR_YELLOW);
    label(1, "RECT8x8 x100 MS ", prg32_ticks_ms() - t);
    t = prg32_ticks_ms(); for (i = 0; i < 100; ++i) prg32_gfx_text8(8, 96, "ABCDEF", PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
    label(2, "TEXT6 x100 MS ", prg32_ticks_ms() - t);
    t = prg32_ticks_ms(); for (i = 0; i < 100; ++i) prg32_gfx_clear(PRG32_COLOR_BLACK);
    label(3, "CLEAR x100 MS ", prg32_ticks_ms() - t);
    t = prg32_ticks_ms(); for (i = 0; i < 100; ++i) (void)prg32_input_read();
    label(4, "INPUT x100 MS ", prg32_ticks_ms() - t);
    t = prg32_ticks_ms(); for (i = 0; i < 100; ++i) (void)prg32_ticks_ms();
    label(5, "TICKS x100 MS ", prg32_ticks_ms() - t);
}
void bench_update(void) {}
void bench_draw(void) {
    int i;
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    for (i = 0; i < 6; ++i) prg32_gfx_text8(8, 8 + i * 16, lines[i], PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
}
