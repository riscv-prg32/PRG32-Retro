/*
 * Debug overlay for PRG32-retro, after the PRG32 firmware
 * (MIT, Copyright (c) 2026 Raffaele Montella). Split from the UI module so
 * that the C64 linker pulls in only what a game calls.
 */
#include <string.h>
#include "rt.h"

static void ustr(char *out, uint32_t v) {
    char t[11];
    int n = 0;
    do {
        t[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (n) *out++ = t[--n];
    *out = 0;
}


/* ---- Debug overlay ---- */

static char *cat(char *p, const char *s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char *catnum(char *p, int32_t v) {
    if (v < 0) {
        *p++ = '-';
        v = -v;
    }
    ustr(p, (uint32_t)v);
    return p + strlen(p);
}

/* @abi emulated */
void prg32_debug_overlay_draw(int enabled, int x, int y, uint32_t input_mask, uint32_t frame) {
    char line[64], *p = line;
    static const char hex[] = "0123456789abcdef";
    int i;
    if (!enabled) return;
    p = cat(p, "X:");
    p = catnum(p, x);
    p = cat(p, " Y:");
    p = catnum(p, y);
    p = cat(p, " IN:");
    for (i = 3; i >= 0; --i) *p++ = hex[(input_mask >> (4 * i)) & 15u];
    p = cat(p, " F:");
    ustr(p, frame);
    p += strlen(p);
    p = cat(p, " T:");
    ustr(p, prg32_ticks_ms());
    prg32_gfx_rect(0, 0, PRG32_GAME_W, 8, PRG32_COLOR_BLACK);
    prg32_gfx_text8(0, 0, line, PRG32_COLOR_YELLOW, PRG32_COLOR_BLACK);
}

