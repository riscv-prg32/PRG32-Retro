/*
 * Splash screens (components/prg32/prg32_splash.c) for PRG32-retro, after the PRG32 firmware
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

static int center_x(const char *s, int width) {
    int w = (int)strlen(s) * 8;
    return w >= width ? 0 : (width - w) / 2;
}

/* ---- Splash ---- */

static void splash_common(const char *title, const char *subtitle, uint16_t bg, uint16_t fg,
                          uint16_t accent, int h, int line0, int boxes, int title_y) {
    int i, x;
    if (!title) title = "PRG32";
    if (!subtitle) subtitle = "";
    prg32_gfx_clear(bg);
    prg32_gfx_rect(0, 0, PRG32_GAME_W, 6, accent);
    prg32_gfx_rect(0, h - 6, PRG32_GAME_W, 6, accent);
    prg32_gfx_rect(34, line0, 252, 2, accent);
    prg32_gfx_rect(34, line0 + 84, 252, 2, accent);
    for (i = 0; i < 5; ++i) {
        x = 72 + i * 36;
        prg32_gfx_rect(x, boxes, 20, 20, accent);
        prg32_gfx_rect(x + 4, boxes + 4, 12, 12, bg);
    }
    x = center_x(title, PRG32_LCD_W);
    prg32_gfx_text8(x + 1, title_y + 1, title, accent, bg);
    prg32_gfx_text8(x, title_y, title, fg, bg);
    prg32_gfx_text8(center_x(subtitle, PRG32_LCD_W), title_y + 18, subtitle, fg, bg);
}

/* @abi emulated */
void prg32_splash_draw(const char *title, const char *subtitle, uint16_t bg, uint16_t fg,
                       uint16_t accent) {
    /* The full-screen (320x240) layout; rows past 199 are clipped. */
    splash_common(title, subtitle, bg, fg, accent, PRG32_LCD_H, 54, 72, 98);
}

/* @abi native */
void prg32_splash_draw_game(const char *title, const char *subtitle, uint16_t bg, uint16_t fg,
                            uint16_t accent) {
    splash_common(title, subtitle, bg, fg, accent, PRG32_GAME_H, 42, 60, 86);
}

/* @abi emulated */
void prg32_splash_show(const char *title, const char *subtitle, uint32_t duration_ms,
                       uint16_t bg, uint16_t fg, uint16_t accent) {
    prg32_splash_draw(title, subtitle, bg, fg, accent);
    rt_show_frame();
    rt_wait_ms(duration_ms);
}

/* @abi emulated */
void prg32_splash_show_game(const char *title, const char *subtitle, uint32_t duration_ms,
                            uint16_t bg, uint16_t fg, uint16_t accent) {
    prg32_splash_draw_game(title, subtitle, bg, fg, accent);
    rt_show_frame();
    rt_wait_ms(duration_ms);
}

/* @abi emulated */
void prg32_splash_show_default(void) {
    /* The firmware shows its 320x200 RGB logo (not redistributable in this
     * size here); the retro default splash is the game splash with the ABI
     * line and the same three-note welcome. */
    prg32_splash_draw_game("PRG32", "RETRO ABI 1.17", PRG32_COLOR_BLACK, PRG32_COLOR_WHITE,
                           PRG32_COLOR_CYAN);
    rt_show_frame();
    prg32_buzzer_tone(523, 120, 512);
    prg32_buzzer_tone(659, 120, 512);
    prg32_buzzer_tone(784, 660, 512);
    rt_wait_ms(900);
}

