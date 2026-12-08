/*
 * prg32.h for PRG32-retro targets (Commodore 64, Amiga).
 *
 * Same names, constants and signatures as the PRG32 firmware header
 * (github.com/riscv-prg32/prg32, components/prg32/include/prg32.h), limited
 * to the subset these runtimes implement. A cartridge that only calls
 * functions declared here builds unchanged; `PRG32-retro check` reports any
 * other call before the build starts.
 */
#ifndef PRG32_H
#define PRG32_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRG32_RETRO 1

#define PRG32_LCD_W 320
#define PRG32_LCD_H 240
#define PRG32_GAME_W 320
#define PRG32_GAME_H 200
#define PRG32_TEXT_COLS 40
#define PRG32_TEXT_ROWS 25

#define PRG32_BTN_LEFT (1u << 0)
#define PRG32_BTN_RIGHT (1u << 1)
#define PRG32_BTN_UP (1u << 2)
#define PRG32_BTN_DOWN (1u << 3)
#define PRG32_BTN_A (1u << 4)
#define PRG32_BTN_B (1u << 5)
#define PRG32_BTN_START (1u << 6)
#define PRG32_BTN_SELECT PRG32_BTN_START
#define PRG32_BTN_C (1u << 7)
#define PRG32_BTN_D (1u << 8)
#define PRG32_BTN_L (1u << 9)
#define PRG32_BTN_R (1u << 10)
#define PRG32_INPUT_BUTTONS_MASK 0x7ffu

#define PRG32_COLOR_BLACK 0x0000
#define PRG32_COLOR_WHITE 0xffff
#define PRG32_COLOR_RED 0xf800
#define PRG32_COLOR_GREEN 0x07e0
#define PRG32_COLOR_BLUE 0x001f
#define PRG32_COLOR_YELLOW 0xffe0
#define PRG32_COLOR_CYAN 0x07ff
#define PRG32_COLOR_MAGENTA 0xf81f

/* Runtime and input */
uint32_t prg32_ticks_ms(void);
uint32_t prg32_input_read(void);
uint32_t prg32_input_read_player(uint8_t player);
uint32_t prg32_random_number(uint32_t min, uint32_t max);

/* Graphics: 320x200 game area, 256-entry RGB565 palette */
void prg32_gfx_clear(uint16_t color);
void prg32_gfx_clear_indexed(uint8_t index);
void prg32_gfx_present(void);
void prg32_gfx_pixel(int x, int y, uint16_t color);
void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color);
void prg32_gfx_pixel_indexed(int x, int y, uint8_t index);
void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index);
void prg32_palette_set(uint8_t index, uint16_t rgb565);
uint16_t prg32_palette_get(uint8_t index);
void prg32_gfx_text8(int x, int y, const char *s, uint16_t fg, uint16_t bg);
void prg32_splash_draw_game(const char *title, const char *subtitle,
                            uint16_t bg, uint16_t fg, uint16_t accent);

/* Sprites (RGB565 pixels, colour 0x0000 transparent) */
int prg32_sprite_hitbox(int ax, int ay, int aw, int ah, int bx, int by, int bw,
                        int bh);
void prg32_sprite_draw_8x8(int x, int y, const uint8_t *bits, uint16_t fg,
                           uint16_t bg);
void prg32_sprite_draw_16x16(int x, int y, const uint16_t *rgb565);
void prg32_sprite_draw_24x24(int x, int y, const uint16_t *rgb565);
uint32_t prg32_sprite_anim_frame(uint32_t now_ms, uint32_t frame_count,
                                 uint32_t frame_ms);

/* Sound. On these targets prg32_buzzer_tone() does not block: the note
 * starts and the game continues while it plays. */
void prg32_buzzer_tone(uint32_t hz, uint32_t ms, uint16_t duty);
void prg32_audio_note(uint8_t channel, uint8_t instrument, uint8_t note,
                      uint8_t volume, uint32_t duration_ms);
void prg32_audio_note_off(uint8_t channel);

/* Debug output: accepted and ignored. */
void prg32_debug(const char *format, ...);

#ifdef __cplusplus
}
#endif

#endif
