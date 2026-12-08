/*
 * Target-independent part of the PRG32-retro runtime: palette, RGB565 to
 * palette-index mapping (the same rules as the PRG32 framebuffer), clipping,
 * text, hitboxes, random numbers and the init/update/draw loop.
 *
 * C89 on purpose (cc65); `int` may be 16 bits.
 */
#include "rt.h"

uint16_t rt_palette[256];

/* Entries 0..15: PRG32 system colours (prg32_framebuffer.c). */
static const uint16_t system_colors[16] = {
    0x0000, 0xffff, 0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f,
    0x8410, 0xc618, 0x8000, 0x0400, 0x0010, 0x8400, 0x0410, 0x8010,
};

/* r*5/31 and g*5/63 as tables: no division on the 6502. */
static uint8_t cube5_of_5bit[32];
static uint8_t cube5_of_6bit[64];

static uint16_t cube_color(uint8_t index) {
    unsigned value, r, g, b;
    unsigned long gray;
    if (index < 232) {
        value = index - 16u;
        r = value / 36u;
        g = (value / 6u) % 6u;
        b = value % 6u;
        return (uint16_t)(((r * 31u / 5u) << 11) | ((g * 63u / 5u) << 5) |
                          (b * 31u / 5u));
    }
    gray = (unsigned long)(index - 232u) * 255u / 23u;
    return (uint16_t)(((gray * 31u / 255u) << 11) |
                      ((gray * 63u / 255u) << 5) | (gray * 31u / 255u));
}

static void palette_init(void) {
    unsigned i;
    for (i = 0; i < 32; ++i) cube5_of_5bit[i] = (uint8_t)(i * 5u / 31u);
    for (i = 0; i < 64; ++i) cube5_of_6bit[i] = (uint8_t)(i * 5u / 63u);
    for (i = 0; i < 16; ++i) rt_palette[i] = system_colors[i];
    for (i = 16; i < 256; ++i) rt_palette[i] = cube_color((uint8_t)i);
}

uint8_t rt_index_for_rgb565(uint16_t color) {
    static uint16_t last_color = 0;
    static uint8_t last_index = 0;
    uint8_t i;
    if (color == last_color) return last_index;
    last_color = color;
    for (i = 0; i < 8; ++i) {
        if (system_colors[i] == color) {
            last_index = i;
            return i;
        }
    }
    last_index = (uint8_t)(16u + cube5_of_5bit[(color >> 11) & 31u] * 36u +
                           cube5_of_6bit[(color >> 5) & 63u] * 6u +
                           cube5_of_5bit[color & 31u]);
    return last_index;
}

void prg32_palette_set(uint8_t index, uint16_t rgb565) {
    rt_palette[index] = rgb565;
    rt_palette_changed(index);
}

uint16_t prg32_palette_get(uint8_t index) { return rt_palette[index]; }

/* ---- Drawing ---- */

void prg32_gfx_clear_indexed(uint8_t index) { rt_clear(index); }
void prg32_gfx_clear(uint16_t color) { rt_clear(rt_index_for_rgb565(color)); }

#ifndef RT_HAS_ASM_RECT
void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w <= 0 || h <= 0 || x >= PRG32_GAME_W || y >= PRG32_GAME_H) return;
    if (w > PRG32_GAME_W - x) w = PRG32_GAME_W - x;
    if (h > PRG32_GAME_H - y) h = PRG32_GAME_H - y;
    rt_rect(x, y, w, h, index);
}

void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color) {
    prg32_gfx_rect_indexed(x, y, w, h, rt_index_for_rgb565(color));
}
#endif

void prg32_gfx_pixel_indexed(int x, int y, uint8_t index) {
    if ((unsigned)x < PRG32_GAME_W && (unsigned)y < PRG32_GAME_H)
        rt_rect(x, y, 1, 1, index);
}

void prg32_gfx_pixel(int x, int y, uint16_t color) {
    prg32_gfx_pixel_indexed(x, y, rt_index_for_rgb565(color));
}

static void glyph_clipped(int x, int y, const uint8_t *rows, uint8_t fg,
                          uint8_t bg) {
    int r, c;
    for (r = 0; r < 8; ++r) {
        for (c = 0; c < 8; ++c) {
            prg32_gfx_pixel_indexed(x + c, y + r,
                                    (rows[r] & (0x80u >> c)) ? fg : bg);
        }
    }
}

void prg32_gfx_text8(int x, int y, const char *s, uint16_t fg, uint16_t bg) {
    uint8_t fi, bi;
    unsigned char ch;
    const uint8_t *rows;
    if (!s) return;
    fi = rt_index_for_rgb565(fg);
    bi = rt_index_for_rgb565(bg);
#ifdef RT_HAS_TEXT_ALIGNED
    if (rt_text_aligned(x, y, s, fi, bi)) return;
#endif
    while ((ch = (unsigned char)*s++) != 0) {
        if (ch < 32 || ch > 127) ch = '?';
        rows = prg32_font8[ch - 32];
        if (x >= 0 && y >= 0 && x <= PRG32_GAME_W - 8 && y <= PRG32_GAME_H - 8)
            rt_glyph(x, y, rows, fi, bi);
        else if (x > -8 && y > -8 && x < PRG32_GAME_W && y < PRG32_GAME_H)
            glyph_clipped(x, y, rows, fi, bi);
        x += 8;
    }
}

static int text_width(const char *s) {
    int n = 0;
    while (s && *s++) n += 8;
    return n;
}

void prg32_splash_draw_game(const char *title, const char *subtitle,
                            uint16_t bg, uint16_t fg, uint16_t accent) {
    prg32_gfx_clear(bg);
    prg32_gfx_rect(16, 72, PRG32_GAME_W - 32, 2, accent);
    prg32_gfx_text8((PRG32_GAME_W - text_width(title)) / 2, 84, title, fg, bg);
    prg32_gfx_text8((PRG32_GAME_W - text_width(subtitle)) / 2, 104, subtitle,
                    accent, bg);
    prg32_gfx_rect(16, 124, PRG32_GAME_W - 32, 2, accent);
}

void prg32_gfx_present(void) {
    /* The runtime presents after draw(); an extra call is harmless. */
}

/* ---- Sprites ---- */

void prg32_sprite_draw_24x24(int x, int y, const uint16_t *rgb565) {
    if (rgb565) rt_sprite_rgb(x, y, 24, 24, rgb565);
}

void prg32_sprite_draw_16x16(int x, int y, const uint16_t *rgb565) {
    if (rgb565) rt_sprite_rgb(x, y, 16, 16, rgb565);
}

void prg32_sprite_draw_8x8(int x, int y, const uint8_t *bits, uint16_t fg,
                           uint16_t bg) {
    uint8_t fi, bi;
    if (!bits) return;
    fi = rt_index_for_rgb565(fg);
    bi = rt_index_for_rgb565(bg);
    if (x >= 0 && y >= 0 && x <= PRG32_GAME_W - 8 && y <= PRG32_GAME_H - 8)
        rt_glyph(x, y, bits, fi, bi);
    else
        glyph_clipped(x, y, bits, fi, bi);
}

int prg32_sprite_hitbox(int ax, int ay, int aw, int ah, int bx, int by, int bw,
                        int bh) {
    if (aw <= 0 || ah <= 0 || bw <= 0 || bh <= 0) return 0;
    if (ax + aw <= bx || bx + bw <= ax) return 0;
    if (ay + ah <= by || by + bh <= ay) return 0;
    return 1;
}

uint32_t prg32_sprite_anim_frame(uint32_t now_ms, uint32_t frame_count,
                                 uint32_t frame_ms) {
    if (frame_count == 0 || frame_ms == 0) return 0;
    return (now_ms / frame_ms) % frame_count;
}

/* ---- Misc ---- */

static uint32_t rng_state = 0;

static uint32_t rng_next(void) {
    uint32_t x = rng_state;
    if (x == 0) x = 0x2545f491ul ^ prg32_ticks_ms();
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

uint32_t prg32_random_number(uint32_t min, uint32_t max) {
    uint32_t span;
    if (max <= min) return min;
    span = max - min + 1ul;
    if (span == 0) return rng_next();
    return min + rng_next() % span;
}

void prg32_debug(const char *format, ...) { (void)format; }

uint32_t prg32_input_read_player(uint8_t player) {
    return player == 0 ? prg32_input_read() : 0;
}

/* ---- Main loop: PRG32 runs update+draw at 30 frames per second ---- */

#define FRAME_MS 33u

void PRG32_ENTRY_INIT(void);
void PRG32_ENTRY_UPDATE(void);
void PRG32_ENTRY_DRAW(void);

int main(void) {
    uint32_t next;
    palette_init();
    rt_hw_init();
    rng_state = 0;
    PRG32_ENTRY_INIT();
    next = prg32_ticks_ms();
    for (;;) {
        PRG32_ENTRY_UPDATE();
        PRG32_ENTRY_DRAW();
        while ((int32_t)(prg32_ticks_ms() - next) < 0) {
        }
        next += FRAME_MS;
        if ((int32_t)(prg32_ticks_ms() - next) > (int32_t)(4 * FRAME_MS))
            next = prg32_ticks_ms() + FRAME_MS;
        rt_present();
    }
    return 0;
}
