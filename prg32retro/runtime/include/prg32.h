/*
 * prg32.h for PRG32-retro targets (Commodore 64, Amiga, host reference).
 *
 * Same names, constants, structure layouts and signatures as the PRG32
 * firmware header (github.com/riscv-prg32/PRG32,
 * components/prg32/include/prg32.h, ABI 1.17, MIT licence), so a cartridge
 * builds unchanged. Every function of the cartridge ABI table is declared;
 * docs/abi-coverage.md says how each is provided on each target (native,
 * emulated in portable code, or a documented firmware-consistent fallback).
 *
 * Deliberate differences, all invisible to a portable cartridge:
 *   - structure fields declared `int` in the firmware are int32_t here, so a
 *     16-bit-int compiler (cc65) keeps the RISC-V layout and the byte offsets
 *     PRG32_PLATFORM_ACTOR_*_OFFSET;
 *   - with cc65, which has no 64-bit integers, prg32_u64_t is 32 bits wide;
 *   - firmware-only services (setup menus, Wi-Fi management, the cartridge
 *     loader's install/stream calls) are not declared: they are not in the
 *     cartridge ABI.
 *
 * Written so cc65 (C89 with extensions), gcc and clang all accept it.
 */
#ifndef PRG32_H
#define PRG32_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRG32_RETRO 1

#if defined(__GNUC__) && !defined(__CC65__)
#define PRG32_PACKED __attribute__((packed))
#else
#define PRG32_PACKED
#endif

#if defined(__CC65__)
typedef uint32_t prg32_u64_t;   /* documented limitation: cc65 has no 64-bit type */
#else
typedef uint64_t prg32_u64_t;
#endif

#ifndef __bool_true_false_are_defined
#ifndef __cplusplus
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L && !defined(__CC65__)
#include <stdbool.h>
#else
typedef unsigned char bool;
#define true 1
#define false 0
#define __bool_true_false_are_defined 1
#endif
#endif
#endif

#include "prg32_abi.h"
#include "prg32_audio.h"
#include "prg32_metrics.h"
#include "prg32_multiplayer.h"

#define PRG32_LCD_W 320
#define PRG32_LCD_H 240
#define PRG32_GAME_W 320
#define PRG32_GAME_H 200
#define PRG32_SCOREBOARD_TOP_MAX 5
#define PRG32_TEXT_COLS 40
#define PRG32_TEXT_ROWS 25
#define PRG32_TILE_W 8
#define PRG32_TILE_H 8
#define PRG32_TILE_COLS 40
#define PRG32_TILE_ROWS 25
#define PRG32_PLAYFIELD_LAYERS 2
#define PRG32_PLAYFIELD_COLS 64
#define PRG32_PLAYFIELD_ROWS 32
#define PRG32_PARALLAX_1X 256

#define PRG32_SPRITE_BPP_1 1
#define PRG32_SPRITE_BPP_2 2
#define PRG32_SPRITE_BPP_4 4
#define PRG32_SPRITE_BPP_8 8

#define PRG32_TILE_FLAG_SOLID (1u << 0)
#define PRG32_TILE_FLAG_PLATFORM (1u << 1)
#define PRG32_TILE_FLAG_HAZARD (1u << 2)
#define PRG32_TILE_FLAG_COLLECT (1u << 3)

#define PRG32_PLATFORM_ON_GROUND (1u << 0)
#define PRG32_PLATFORM_HIT_LEFT (1u << 1)
#define PRG32_PLATFORM_HIT_RIGHT (1u << 2)
#define PRG32_PLATFORM_HIT_HEAD (1u << 3)
#define PRG32_PLATFORM_HAZARD (1u << 4)
#define PRG32_PLATFORM_COLLECT (1u << 5)

#define PRG32_PLATFORM_ACTOR_X_OFFSET 0
#define PRG32_PLATFORM_ACTOR_Y_OFFSET 4
#define PRG32_PLATFORM_ACTOR_VX_OFFSET 8
#define PRG32_PLATFORM_ACTOR_VY_OFFSET 12
#define PRG32_PLATFORM_ACTOR_W_OFFSET 16
#define PRG32_PLATFORM_ACTOR_H_OFFSET 18
#define PRG32_PLATFORM_ACTOR_STATE_OFFSET 20
#define PRG32_PLATFORM_ACTOR_LAYER_OFFSET 22
#define PRG32_PLATFORM_ACTOR_SIZE 24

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

#define PRG32_BAND_TOP 0
#define PRG32_BAND_BOTTOM 1

#define PRG32_CART_MAGIC "PRG2"
#define PRG32_CART_ABI_MAJOR 1
#define PRG32_CART_ABI_MINOR 1
#define PRG32_CART_FLAG_AUDIO_BLOCK (1u << 0)
#define PRG32_CART_FLAG_MULTIPLAYER (1u << 1)
#define PRG32_CART_FLAG_ABI_TABLE (1u << 2)
#define PRG32_CART_FLAG_RELOCATABLE (1u << 3)
#define PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE 0u
#define PRG32_IMPORT_MODEL_ABI_TABLE 1u
#define PRG32_CART_NAME_LEN 32
#define PRG32_CART_SLOT_COUNT 8
#ifndef PRG32_FIRMWARE_VERSION
#define PRG32_FIRMWARE_VERSION "retro"
#endif

typedef struct PRG32_PACKED {
  char magic[4];
  uint16_t abi_major;
  uint16_t abi_minor;
  uint16_t header_size;
  uint16_t flags;
  uint32_t load_addr;
  uint32_t code_size;
  uint32_t mem_size;
  uint32_t init_offset;
  uint32_t update_offset;
  uint32_t draw_offset;
  uint32_t payload_crc32;
  char name[PRG32_CART_NAME_LEN];
} prg32_cart_header_t;

typedef struct PRG32_PACKED {
  char magic[4];
  uint16_t abi_major;
  uint16_t abi_minor;
  uint16_t header_size;
  uint16_t flags;
  uint32_t load_addr;
  uint32_t code_size;
  uint32_t mem_size;
  uint32_t init_offset;
  uint32_t update_offset;
  uint32_t draw_offset;
  uint32_t payload_crc32;
  char name[PRG32_CART_NAME_LEN];
  uint32_t abi_hash;
  uint32_t required_features;
  uint32_t optional_features;
  uint32_t isa_flags;
  uint32_t relocation_offset;
  uint32_t relocation_count;
  uint32_t import_model;
} prg32_cart_header_v2_t;

typedef struct {
  char slot_name[8];
  char name[PRG32_CART_NAME_LEN];
  uint32_t load_addr;
  uint32_t code_size;
  uint32_t mem_size;
  uint32_t audio_size;
  uint32_t generation;
  uint16_t flags;
  uint8_t slot;
  uint8_t loaded;
  uint8_t stored;
  uint8_t audio;
} prg32_cart_info_t;

typedef struct {
  const uint16_t *frames;
  uint16_t width;
  uint16_t height;
  uint16_t frame_count;
  uint16_t frame_ms;
  uint32_t frame;
  uint32_t last_ms;
  uint16_t transparent;
} prg32_anim_sprite_t;

typedef struct {
  const uint8_t *pixels;
  const uint16_t *palette;
  uint16_t width;
  uint16_t height;
  uint16_t frame_count;
  uint16_t palette_count;
  uint8_t bits_per_pixel;
  int16_t transparent_index;
} prg32_indexed_sprite_t;

/* PRG32-retro: the firmware tags the asset's address in its low two bits,
   which relies on RISC-V alignment. cc65 does not align uint16_t arrays and
   m68k gcc aligns structures to 2 bytes, so a plain RGB565 array could look
   tagged and bit 1 of an asset's address could be lost. Here a tagged pointer
   is the address of a slot in a small table owned by the runtime
   (prg32_sprite.c), whatever the alignment. The macros stay expressions;
   they are no longer constant expressions. */
const uint16_t *prg32retro_sprite_tag(const prg32_indexed_sprite_t *asset, uint8_t planar);
#define PRG32_SPRITE_INDEXED(asset) prg32retro_sprite_tag((asset), 0)
#define PRG32_SPRITE_BITPLANES(asset) prg32retro_sprite_tag((asset), 1)  /* flag: 0 or 1 */

typedef struct {
  int32_t x;
  int32_t y;
  int32_t vx;
  int32_t vy;
  uint16_t w;
  uint16_t h;
  uint16_t state;
  uint8_t layer;
  uint8_t reserved;
} prg32_platform_actor_t;

typedef enum {
  PRG32_WIFI_MODE_OFF = 0,
  PRG32_WIFI_MODE_STA = 1,
  PRG32_WIFI_MODE_AP = 2,
  PRG32_WIFI_MODE_APSTA = 3
} prg32_wifi_mode_t;

typedef enum {
  PRG32_BAND_MODE_NONE = 0,
  PRG32_BAND_MODE_FPS = 1,
  PRG32_BAND_MODE_WIFI = 2,
  PRG32_BAND_MODE_GAME = 3,
  PRG32_BAND_MODE_DEBUG = 4,
  PRG32_BAND_MODE_CUSTOM = 5
} prg32_band_mode_t;

typedef struct {
  prg32_wifi_mode_t mode;
  char ssid[32];
  char password[64];
  char ap_ssid[32];
  char ap_password[64];
} prg32_wifi_config_t;

typedef struct {
  char *buffer;
  size_t capacity;
  size_t length;
  uint8_t cursor;
  uint8_t page;
  uint8_t shift;
  uint8_t done;
  uint8_t cancelled;
  uint32_t last_input;
} prg32_keyboard_t;

typedef struct {
  uint16_t frequency_hz;
  uint16_t duration_ms;
} prg32_note_t;

typedef struct {
  int16_t dx;
  int16_t dy;
  int8_t wheel;
  uint8_t buttons;
} prg32_mouse_t;

#define PRG32_KEY_NONE 0u
#define PRG32_KEY_BACKSPACE 8u
#define PRG32_KEY_TAB 9u
#define PRG32_KEY_ENTER 10u
#define PRG32_KEY_ESCAPE 27u
#define PRG32_KEY_DELETE 127u
#define PRG32_MOUSE_LEFT 0x01u
#define PRG32_MOUSE_RIGHT 0x02u
#define PRG32_MOUSE_MIDDLE 0x04u
#define PRG32_MOUSE_BACK 0x08u
#define PRG32_MOUSE_FORWARD 0x10u

typedef struct {
  char game[24];
  char player[24];
  uint32_t score;
} prg32_score_t;

#define PRG32_SAVE_SLOT_COUNT 9u
#define PRG32_SAVE_MAX_SIZE 16384u
#define PRG32_SAVE_APP_QUOTA 65536u
#define PRG32_SAVE_APP_ID_SIZE 64u
#define PRG32_SAVE_ERR_INVALID (-1)
#define PRG32_SAVE_ERR_NOT_FOUND (-2)
#define PRG32_SAVE_ERR_TOO_SMALL (-3)
#define PRG32_SAVE_ERR_QUOTA (-4)
#define PRG32_SAVE_ERR_FULL (-5)
#define PRG32_SAVE_ERR_IO (-6)
#define PRG32_SAVE_ERR_UNAVAILABLE (-7)
#define PRG32_SAVE_ERR_BUSY (-8)
#define PRG32_SAVE_MIN_INTERVAL_MS 1000u

typedef struct {
  uint32_t size;
  uint32_t schema;
  uint32_t sequence;
  uint32_t timestamp;
} prg32_save_info_t;

typedef struct {
  uint32_t slot_count;
  uint32_t max_size;
  uint32_t app_quota;
  uint32_t app_used;
  uint32_t free_bytes;
} prg32_save_caps_t;

/* ---- Runtime and input ---- */
uint32_t prg32_ticks_ms(void);
uint32_t prg32_input_read(void);
uint32_t prg32_input_read_player(uint8_t player);
uint32_t prg32_input_read_menu(void);
void prg32_input_wait_released(uint32_t mask);
uint32_t prg32_controller_read(void);
int32_t prg32_input_axis_x(void);
int32_t prg32_input_axis_y(void);
int prg32_input_axes_raw(int *out_x, int *out_y);
int prg32_input_has_analog(void);
uint16_t prg32_read_key(void);
int prg32_read_mouse(prg32_mouse_t *mouse);

/* ---- Basic audio ---- */
void prg32_buzzer_tone(uint32_t hz, uint32_t ms, uint16_t duty);
void prg32_buzzer_play_notes(const prg32_note_t *notes, size_t count);
void prg32_buzzer_sample_u8(const uint8_t *samples, size_t count,
                            uint32_t sample_rate);
void prg32_audio_note_off(uint8_t channel);
void prg32_audio_note(uint8_t channel, uint8_t instrument, uint8_t note,
                      uint8_t volume, uint32_t duration_ms);
void prg32_audio_notes(uint8_t channel, uint8_t instrument, uint8_t volume,
                       const prg32_midi_note_t *notes, size_t count);

/* ---- Network setup and score service (offline on these machines) ---- */
int prg32_wifi_start_mode(const prg32_wifi_config_t *config);
prg32_wifi_mode_t prg32_wifi_current_mode(void);
const char *prg32_wifi_current_ip(void);
const char *prg32_wifi_current_ssid(void);
int prg32_wifi_setup_requested(void);
int prg32_wifi_setup_run(void);
int prg32_score_player_get(char *out_player, size_t max_len);
int prg32_score_player_set(const char *player);
int prg32_score_player_prompt(void);
int prg32_score_submit(const char *game, const char *player, uint32_t score);
int prg32_score_submit_current_player(const char *game, uint32_t score);
int prg32_score_sync_remote(void);
int prg32_score_count(const char *game);
int prg32_score_get(const char *game, int index, prg32_score_t *out_score);
int prg32_scoreboard_show(const char *game, const char *title);

/* ---- Cartridge slots (one cartridge on these machines) ---- */
int prg32_cart_select_slot(uint8_t slot);
int prg32_cart_default_slot(void);
int prg32_cart_set_default_slot(int slot);
int prg32_cart_select_default(void);
int prg32_cart_stored_count(void);
int prg32_cart_get_slot_info(uint8_t slot, prg32_cart_info_t *info);

/* ---- Saves ---- */
int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size);
int prg32_save_read(uint32_t slot, void *buffer, uint32_t capacity);
int prg32_save_exists(uint32_t slot);
int prg32_save_size(uint32_t slot);
int prg32_save_delete(uint32_t slot);
int prg32_save_info(uint32_t slot, prg32_save_info_t *info);
int prg32_save_caps(prg32_save_caps_t *caps);

/* ---- Text console ---- */
void prg32_console_clear(void);
void prg32_console_putc(int ch);
void prg32_console_write(const char *s);
void prg32_console_hex32(uint32_t value);

/* ---- Immediate-mode graphics and status bands ---- */
void prg32_gfx_clear(uint16_t color);
void prg32_gfx_clear_indexed(uint8_t index);
void prg32_gfx_present(void);
void prg32_gfx_set_fullscreen(int enabled);
int prg32_gfx_fullscreen_enabled(void);
void prg32_band_set_mode(uint8_t band, prg32_band_mode_t mode);
prg32_band_mode_t prg32_band_mode(uint8_t band);
const char *prg32_band_mode_name(prg32_band_mode_t mode);
void prg32_band_set_text(uint8_t band, const char *text);
void prg32_band_set_game_info(const char *text);
void prg32_band_log(const char *message);
void prg32_band_set_colors(uint8_t band, uint16_t fg, uint16_t bg);
void prg32_band_use_default_colors(uint8_t band);
void prg32_band_load_config(void);
void prg32_band_save_config(void);
void prg32_gfx_pixel(int x, int y, uint16_t color);
void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color);
void prg32_gfx_pixel_indexed(int x, int y, uint8_t index);
void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index);
void prg32_palette_set(uint8_t index, uint16_t rgb565);
uint16_t prg32_palette_get(uint8_t index);
void prg32_gfx_text8(int x, int y, const char *s, uint16_t fg, uint16_t bg);
int prg32_gfx_snapshot_row_rgb565(int y, uint16_t *out, size_t pixels);
void prg32_splash_draw(const char *title, const char *subtitle, uint16_t bg,
                       uint16_t fg, uint16_t accent);
void prg32_splash_show(const char *title, const char *subtitle,
                       uint32_t duration_ms, uint16_t bg, uint16_t fg,
                       uint16_t accent);
void prg32_splash_draw_game(const char *title, const char *subtitle,
                            uint16_t bg, uint16_t fg, uint16_t accent);
void prg32_splash_show_game(const char *title, const char *subtitle,
                            uint32_t duration_ms, uint16_t bg, uint16_t fg,
                            uint16_t accent);
void prg32_splash_show_default(void);
void prg32_debug_overlay_draw(int enabled, int x, int y, uint32_t input_mask,
                              uint32_t frame);

/* ---- On-screen text entry ---- */
void prg32_keyboard_init(prg32_keyboard_t *keyboard, char *buffer,
                         size_t capacity);
int prg32_keyboard_update(prg32_keyboard_t *keyboard, uint32_t input_mask);
void prg32_keyboard_draw(const prg32_keyboard_t *keyboard, int x, int y);
int prg32_text_input(char *buffer, size_t capacity, const char *title);

/* ---- Tiles and scrolling playfields ---- */
void prg32_tile_clear(uint16_t color);
void prg32_tile_define(uint8_t id, const uint8_t *bitmap8x8, uint16_t fg,
                       uint16_t bg);
void prg32_tile_put(uint8_t tx, uint8_t ty, uint8_t id);
void prg32_tile_present(void);
void prg32_playfield_clear(uint8_t layer, uint8_t tile_id);
void prg32_playfield_put(uint8_t layer, uint8_t tx, uint8_t ty, uint8_t id);
uint8_t prg32_playfield_get(uint8_t layer, uint8_t tx, uint8_t ty);
void prg32_playfield_scroll(uint8_t layer, int x, int y);
void prg32_playfield_scroll_by(uint8_t layer, int dx, int dy);
void prg32_playfield_parallax(uint8_t layer, int x_q8, int y_q8);
void prg32_playfield_camera(int x, int y);
int prg32_playfield_camera_x(void);
int prg32_playfield_camera_y(void);
void prg32_playfield_draw(uint8_t layer, int transparent_zero);
void prg32_playfield_draw_dual(void);
void prg32_playfield_present(void);

/* ---- Platform collision helpers ---- */
void prg32_platform_tile_flags(uint8_t tile_id, uint8_t flags);
uint8_t prg32_platform_tile_flags_get(uint8_t tile_id);
uint8_t prg32_platform_tile_at(uint8_t layer, int pixel_x, int pixel_y);
int prg32_platform_solid_at(uint8_t layer, int pixel_x, int pixel_y);
void prg32_platform_actor_init(prg32_platform_actor_t *actor, uint8_t layer,
                               int x, int y, int w, int h);
uint16_t prg32_platform_actor_move(prg32_platform_actor_t *actor, int dx,
                                   int dy);
uint16_t prg32_platform_actor_step(prg32_platform_actor_t *actor,
                                   uint32_t input_mask, int move_speed,
                                   int jump_speed, int gravity, int max_fall);
void prg32_platform_camera_follow(const prg32_platform_actor_t *actor,
                                  int deadzone_x, int deadzone_y);

/* ---- Sprites and animation ---- */
int prg32_sprite_hitbox(int ax, int ay, int aw, int ah, int bx, int by, int bw,
                        int bh);
void prg32_sprite_draw_8x8(int x, int y, const uint8_t *bits, uint16_t fg,
                           uint16_t bg);
void prg32_sprite_draw_16x16(int x, int y, const uint16_t *rgb565);
void prg32_sprite_draw_24x24(int x, int y, const uint16_t *rgb565);
uint32_t prg32_sprite_anim_frame(uint32_t now_ms, uint32_t frame_count,
                                 uint32_t frame_ms);
void prg32_sprite_draw_frame(int x, int y, int w, int h, const uint16_t *frames,
                             uint32_t frame, uint16_t transparent);
void prg32_sprite_anim_init(prg32_anim_sprite_t *sprite, const uint16_t *frames,
                            uint16_t width, uint16_t height,
                            uint16_t frame_count, uint16_t frame_ms,
                            uint16_t transparent);
void prg32_sprite_anim_update(prg32_anim_sprite_t *sprite, uint32_t now_ms);
void prg32_sprite_anim_draw(const prg32_anim_sprite_t *sprite, int x, int y);
void prg32_sprite_draw_indexed(int x, int y,
                               const prg32_indexed_sprite_t *sprite,
                               uint32_t frame);
void prg32_sprite_draw_bitplanes(int x, int y,
                                 const prg32_indexed_sprite_t *sprite,
                                 uint32_t frame);

/* ---- Misc ---- */
uint32_t prg32_random_number(uint32_t min, uint32_t max);
void prg32_debug(const char *format, ...);

#ifdef __cplusplus
}
#endif
#endif
