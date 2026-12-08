/*
 * Text console (components/prg32/prg32_console.c) for PRG32-retro, after the PRG32 firmware
 * (MIT, Copyright (c) 2026 Raffaele Montella). Split from the UI module so
 * that the C64 linker pulls in only what a game calls.
 */
#include <string.h>
#include "rt.h"

/* ---- Text console (40x25, green on black) ---- */

static char ctext[PRG32_TEXT_ROWS][PRG32_TEXT_COLS];
static unsigned char cx, cy, cinit;

static void cchar(unsigned char x, unsigned char y) {
    char s[2];
    s[0] = ctext[y][x];
    s[1] = 0;
    prg32_gfx_text8(x * 8, y * 8, s, PRG32_COLOR_GREEN, PRG32_COLOR_BLACK);
}

static void credraw(void) {
    unsigned char x, y;
    for (y = 0; y < PRG32_TEXT_ROWS; ++y)
        for (x = 0; x < PRG32_TEXT_COLS; ++x) cchar(x, y);
}

static void cscroll(void) {
    memmove(ctext[0], ctext[1], (PRG32_TEXT_ROWS - 1) * PRG32_TEXT_COLS);
    memset(ctext[PRG32_TEXT_ROWS - 1], ' ', PRG32_TEXT_COLS);
    cy = PRG32_TEXT_ROWS - 1;
    credraw();
}

static void cready(void) {
    if (!cinit) {
        memset(ctext, ' ', sizeof ctext);
        cinit = 1;
    }
}

/* @abi emulated */
void prg32_console_clear(void) {
    memset(ctext, ' ', sizeof ctext);
    cinit = 1;
    cx = cy = 0;
    prg32_gfx_clear(PRG32_COLOR_BLACK);
}

static void cput(int ch) {
    ctext[cy][cx] = (char)ch;
    cchar(cx, cy);
    if (++cx >= PRG32_TEXT_COLS) {
        cx = 0;
        if (++cy >= PRG32_TEXT_ROWS) cscroll();
    }
}

/* @abi emulated */
void prg32_console_putc(int ch) {
    cready();
    if (ch == 127) ch = '\b';
    rt_debug_putc((char)ch);          /* the firmware mirrors the console to its UART */
    if (ch == '\r') { cx = 0; return; }
    if (ch == '\n') {
        cx = 0;
        if (++cy >= PRG32_TEXT_ROWS) cscroll();
        return;
    }
    if (ch == '\b') {
        if (cx > 0) --cx;
        ctext[cy][cx] = ' ';
        cchar(cx, cy);
        return;
    }
    if (ch == '\t') {
        /* No recursion: the C64 runtime is built with static locals (-Cl). */
        do cput(' ');
        while (cx & 3);
        return;
    }
    cput(ch < 32 || ch > 126 ? '?' : ch);
}

/* @abi emulated */
void prg32_console_write(const char *s) {
    if (!s) return;
    while (*s) prg32_console_putc((unsigned char)*s++);
}

/* @abi emulated */
void prg32_console_hex32(uint32_t v) {
    static const char hex[] = "0123456789abcdef";
    char b[11];
    int i;
    b[0] = '0';
    b[1] = 'x';
    for (i = 0; i < 8; ++i) b[2 + i] = hex[(v >> (28 - 4 * i)) & 15u];
    b[10] = 0;
    prg32_console_write(b);
}

