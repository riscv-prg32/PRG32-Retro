/*
 * Interface between the shared PRG32-retro runtime (common/) and one target
 * (c64/, amiga/, host/). Everything here uses PRG32 palette indices; each
 * target maps an index to a hardware colour. Coordinates passed to the rt_*
 * drawing primitives are already clipped to the 320x200 game area.
 *
 * Written in C89 so cc65 compiles it; `int` may be 16 bits. A function
 * definition in common/ or a target is preceded by an "@abi" marker comment
 * (native, emulated or fallback) that tools/abi_coverage.py reads.
 */
#ifndef PRG32_RETRO_RT_H
#define PRG32_RETRO_RT_H

#include "prg32.h"

extern uint16_t rt_palette[256];
extern const uint8_t prg32_font8[96][8];

uint8_t rt_index_for_rgb565(uint16_t color);

/* ---- Display: provided by the target ---- */
void rt_hw_init(void);
void rt_clear(uint8_t idx);
void rt_rect(int x, int y, int w, int h, uint8_t idx);
/* One 8x8 glyph fully inside the game area; bit 7 of each row is leftmost. */
void rt_glyph(int x, int y, const uint8_t *rows, uint8_t fg, uint8_t bg);
/* An RGB565 sprite, w and h multiples of 8 and at most 24, pixels equal to
 * `key` transparent. May be partly outside the game area. */
void rt_sprite_rgb(int x, int y, int w, int h, const uint16_t *pixels, uint16_t key);
void rt_palette_changed(uint8_t idx);
/* RGB565 of what a pixel of the frame being drawn shows on this machine. */
uint16_t rt_read_rgb565(int x, int y);
/* Show the frame just drawn at the next vertical blank. */
void rt_present(void);
#ifdef __CC65__
#define RT_HAS_TEXT_ALIGNED 1
#define RT_HAS_ASM_RECT 1
int rt_text_aligned(int x, int y, const char *s, uint8_t fg, uint8_t bg);
#endif

/* ---- Input: provided by the target ---- */
uint32_t rt_input(uint8_t player);
/* Next typed ASCII key (PRG32_KEY_* codes), 0 when none. */
uint16_t rt_key(void);
/* 1 and the movement since the last call when a mouse is present. */
int rt_mouse(int16_t *dx, int16_t *dy, uint8_t *buttons);

/* ---- Time: provided by the target ---- */
/* Microseconds since start, wrapping; resolution is the target's (CIA timer). */
uint32_t rt_micros(void);

/* ---- Sound voices: provided by the target ---- */
extern const uint8_t rt_voice_count;     /* 3 SID voices, 4 Paula channels, 8 host */
#define RT_WAVE_PULSE 0
#define RT_WAVE_TRIANGLE 1
#define RT_WAVE_SAW 2
#define RT_WAVE_NOISE 3
/* Start a tone of hz on voice v; vol 0..64; ms 0 = until rt_voice_off. */
void rt_voice_tone(uint8_t v, uint32_t hz, uint8_t wave, uint8_t vol, int8_t pan,
                   uint32_t ms);
/* Start PCM on voice v. fmt: 0 = unsigned 8-bit, 1 = signed 8-bit,
 * 2 = signed 16-bit little-endian. loop_len 0 = one shot. */
void rt_voice_pcm(uint8_t v, const uint8_t *data, uint32_t len, uint32_t loop_start,
                  uint32_t loop_len, uint32_t rate_hz, uint8_t vol, int8_t pan,
                  uint8_t fmt);
void rt_voice_volume(uint8_t v, uint8_t vol);
/* Change the playback rate of PCM (or the pitch of a tone) without restarting. */
void rt_voice_rate(uint8_t v, uint32_t hz);
void rt_voice_off(uint8_t v);
int rt_voice_busy(uint8_t v);

/* ---- Persistent store for saves: provided by the target ----
 * A slot holds one record. rt_store_read copies up to cap bytes starting at
 * offset and returns the record's whole length, or -1 when absent.
 * rt_store_write replaces the record with head followed by data (head may be
 * NULL); 0 on success, -1 on an I/O error or a record over rt_store_max. */
int32_t rt_store_read(uint8_t slot, uint16_t offset, uint8_t *buf, uint16_t cap);
int rt_store_write(uint8_t slot, const uint8_t *head, uint16_t hlen, const uint8_t *data,
                   uint16_t len);
int rt_store_delete(uint8_t slot);
extern const uint16_t rt_store_max;    /* largest record kept per slot */
extern const uint8_t rt_store_persistent; /* 1 when it survives power-off */

/* Called while the runtime busy-waits. Hardware targets do nothing; the
 * host reference advances its simulated millisecond clock. */
void rt_idle(void);
/* Debug text: the host prints it, the machines keep it in rt_debug_ring. */
void rt_debug_putc(char c);

/* ---- Common services (common/) ---- */
/* Set by every full-screen clear, reset after each present. A frame that
 * ends without one tells the target the game draws incrementally, so the
 * buffers must persist like the firmware's single framebuffer. */
extern uint8_t rt_cleared;
/* Optional modules register here on first use, so a library build (cc65)
 * links only the modules a cartridge calls. */
extern void (*rt_hook_frame)(void);    /* before present: bands, overlays */
extern void (*rt_hook_audio)(void);    /* tracks, MOD, schedule: per frame and while waiting */
void rt_service(void);                 /* run the audio hook */
void rt_wait_ms(uint32_t ms);          /* blocking wait that keeps audio alive */
void rt_show_frame(void);              /* frame hook + present, for modal screens */
extern uint32_t rt_frame_count;
extern uint8_t rt_buzzer_blocking;     /* 1: prg32_buzzer_tone waits like the firmware */
/* The embedded AUD0 audio block of the cartridge, or size 0 (build-time). */
extern const uint8_t rt_audio_block[];
extern const uint32_t rt_audio_block_size;

#endif
