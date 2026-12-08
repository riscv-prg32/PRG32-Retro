#include "prg32.h"
static uint32_t frames, start;
static int bx = 10, by = 10, dx = 2, dy = 1;
static char buf[24];
static void put_num(char *p, uint32_t v) {
    char t[12]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    *p = 0;
}
void fps_init(void) { start = prg32_ticks_ms(); }
void fps_update(void) {
    bx += dx; by += dy;
    if (bx < 0 || bx > 312) dx = -dx;
    if (by < 0 || by > 192) dy = -dy;
    frames++;
}
void fps_draw(void) {
    uint32_t el = prg32_ticks_ms() - start;
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_rect(128, 4, 64, 8, PRG32_COLOR_CYAN);
    prg32_gfx_rect(128, 188, 64, 8, PRG32_COLOR_WHITE);
    prg32_gfx_rect(bx, by, 8, 8, PRG32_COLOR_YELLOW);
    buf[0] = 'F'; buf[1] = ' '; put_num(buf + 2, frames);
    prg32_gfx_text8(8, 96, buf, PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
    buf[0] = 'M'; buf[1] = ' '; put_num(buf + 2, el);
    prg32_gfx_text8(8, 112, buf, PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
}
