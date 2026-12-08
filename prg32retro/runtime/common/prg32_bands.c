/*
 * Status bands. The bands are the 20-pixel strips above and below the game
 * area of the 320x240 PRG32 LCD; the C64 and Amiga screens show exactly the
 * 320x200 game area, so the band calls keep and report their state but draw
 * nothing (a documented fallback); prg32_band_log lines go to the debug output for PRG32-retro, after the PRG32 firmware
 * (MIT, Copyright (c) 2026 Raffaele Montella). Split from the UI module so
 * that the C64 linker pulls in only what a game calls.
 */
#include <string.h>
#include "rt.h"

/* ---- Status bands (state only, see the file comment) ---- */

static uint8_t band_mode[2];
static uint16_t band_fg[2] = {PRG32_COLOR_WHITE, PRG32_COLOR_WHITE};
static uint16_t band_bg[2] = {PRG32_COLOR_BLACK, PRG32_COLOR_BLACK};

/* @abi fallback: no band area on a 320x200 screen; the mode is kept and reported */
void prg32_band_set_mode(uint8_t band, prg32_band_mode_t mode) {
    if (band < 2 && (unsigned)mode <= PRG32_BAND_MODE_CUSTOM) band_mode[band] = (uint8_t)mode;
}

/* @abi fallback: returns the mode set with prg32_band_set_mode (NONE at start) */
prg32_band_mode_t prg32_band_mode(uint8_t band) {
    return band < 2 ? (prg32_band_mode_t)band_mode[band] : PRG32_BAND_MODE_NONE;
}

/* @abi native */
const char *prg32_band_mode_name(prg32_band_mode_t mode) {
    switch (mode) {
    case PRG32_BAND_MODE_FPS: return "FPS";
    case PRG32_BAND_MODE_WIFI: return "WIFI";
    case PRG32_BAND_MODE_GAME: return "GAME";
    case PRG32_BAND_MODE_DEBUG: return "DEBUG";
    case PRG32_BAND_MODE_CUSTOM: return "CUSTOM";
    default: return "OFF";
    }
}

/* @abi fallback: no band area; the text is accepted and not shown */
void prg32_band_set_text(uint8_t band, const char *text) { (void)band; (void)text; }
/* @abi fallback: no band area; the text is accepted and not shown */
void prg32_band_set_game_info(const char *text) { (void)text; }

/* @abi fallback: no band area; the message goes to the debug output */
void prg32_band_log(const char *message) {
    if (!message) return;
    while (*message) rt_debug_putc(*message++);
    rt_debug_putc('\n');
}

/* @abi fallback: no band area; the colours are kept */
void prg32_band_set_colors(uint8_t band, uint16_t fg, uint16_t bg) {
    if (band < 2) {
        band_fg[band] = fg;
        band_bg[band] = bg;
    }
}

/* @abi fallback: no band area; restores the kept colours to white on black */
void prg32_band_use_default_colors(uint8_t band) {
    prg32_band_set_colors(band, PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
}

/* @abi fallback: no stored band configuration on these machines; no effect */
void prg32_band_load_config(void) {}
/* @abi fallback: no stored band configuration on these machines; no effect */
void prg32_band_save_config(void) {}

