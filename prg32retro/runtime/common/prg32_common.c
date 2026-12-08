/*
 * Target-independent core of the PRG32-retro runtime: palette, RGB565 to
 * palette-index mapping (the rules of the PRG32 framebuffer), clipping,
 * text, hitboxes, random numbers, input helpers and the init/update/draw
 * loop.
 *
 * C89 on purpose (cc65); `int` may be 16 bits.
 */
#include "rt.h"

uint16_t rt_palette[256];
uint8_t rt_cleared;
uint32_t rt_frame_count;
void (*rt_hook_frame)(void);
void (*rt_hook_audio)(void);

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

/* @abi native */
void prg32_palette_set(uint8_t index, uint16_t rgb565) {
    rt_palette[index] = rgb565;
    rt_palette_changed(index);
}

/* @abi native */
uint16_t prg32_palette_get(uint8_t index) { return rt_palette[index]; }

/* ---- Drawing ---- */

/* @abi native */
void prg32_gfx_clear_indexed(uint8_t index) {
    rt_clear(index);
    rt_cleared = 1;
}

/* @abi native */
void prg32_gfx_clear(uint16_t color) { prg32_gfx_clear_indexed(rt_index_for_rgb565(color)); }

#ifndef RT_HAS_ASM_RECT
/* @abi native */
void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w <= 0 || h <= 0 || x >= PRG32_GAME_W || y >= PRG32_GAME_H) return;
    if (w > PRG32_GAME_W - x) w = PRG32_GAME_W - x;
    if (h > PRG32_GAME_H - y) h = PRG32_GAME_H - y;
    rt_rect(x, y, w, h, index);
}

/* @abi native */
void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color) {
    prg32_gfx_rect_indexed(x, y, w, h, rt_index_for_rgb565(color));
}
#endif

/* @abi native */
void prg32_gfx_pixel_indexed(int x, int y, uint8_t index) {
    if ((unsigned)x < PRG32_GAME_W && (unsigned)y < PRG32_GAME_H)
        rt_rect(x, y, 1, 1, index);
}

/* @abi native */
void prg32_gfx_pixel(int x, int y, uint16_t color) {
    prg32_gfx_pixel_indexed(x, y, rt_index_for_rgb565(color));
}

static void glyph_clipped(int x, int y, const uint8_t *rows, uint8_t fg, uint8_t bg) {
    int r, c;
    for (r = 0; r < 8; ++r)
        for (c = 0; c < 8; ++c)
            prg32_gfx_pixel_indexed(x + c, y + r, (rows[r] & (0x80u >> c)) ? fg : bg);
}

/* @abi native */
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

/* @abi native */
void prg32_gfx_present(void) {
    /* The runtime presents after draw(); like the firmware's flush of its
     * single framebuffer, an extra call within a frame changes nothing. */
}

/* @abi native */
int prg32_gfx_snapshot_row_rgb565(int y, uint16_t *out, size_t pixels) {
    int x, n;
    if (!out || (unsigned)y >= PRG32_GAME_H) return -1;
    n = pixels > PRG32_GAME_W ? PRG32_GAME_W : (int)pixels;
    for (x = 0; x < n; ++x) out[x] = rt_read_rgb565(x, y);
    return n;
}

static uint8_t fullscreen;
/* @abi fallback: the machines show only the 320x200 game area; the flag is kept and reported back */
void prg32_gfx_set_fullscreen(int enabled) { fullscreen = (uint8_t)(enabled != 0); }
/* @abi fallback: see prg32_gfx_set_fullscreen */
int prg32_gfx_fullscreen_enabled(void) { return fullscreen; }

/* ---- Sprites shared by every target ---- */

/* @abi native */
void prg32_sprite_draw_8x8(int x, int y, const uint8_t *bits, uint16_t fg, uint16_t bg) {
    uint8_t fi, bi;
    if (!bits) return;
    fi = rt_index_for_rgb565(fg);
    bi = rt_index_for_rgb565(bg);
    if (x >= 0 && y >= 0 && x <= PRG32_GAME_W - 8 && y <= PRG32_GAME_H - 8)
        rt_glyph(x, y, bits, fi, bi);
    else
        glyph_clipped(x, y, bits, fi, bi);
}

/* @abi native */
int prg32_sprite_hitbox(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
    if (aw <= 0 || ah <= 0 || bw <= 0 || bh <= 0) return 0;
    if ((int32_t)ax + aw <= bx || (int32_t)bx + bw <= ax) return 0;
    if ((int32_t)ay + ah <= by || (int32_t)by + bh <= ay) return 0;
    return 1;
}

/* @abi native */
uint32_t prg32_sprite_anim_frame(uint32_t now_ms, uint32_t frame_count, uint32_t frame_ms) {
    if (frame_count == 0 || frame_ms == 0) return 0;
    return (now_ms / frame_ms) % frame_count;
}

/* ---- Random numbers ---- */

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

/* @abi native */
uint32_t prg32_random_number(uint32_t min, uint32_t max) {
    uint32_t span;
    if (max <= min) return min;
    span = max - min + 1ul;
    if (span == 0) return rng_next();
    return min + rng_next() % span;
}

/* ---- Input ---- */

/* @abi native */
uint32_t prg32_input_read(void) { return rt_input(0) & PRG32_INPUT_BUTTONS_MASK; }

/* @abi native */
uint32_t prg32_input_read_player(uint8_t player) {
    return player < 2 ? rt_input(player) & PRG32_INPUT_BUTTONS_MASK : 0;
}

/* @abi native */
uint32_t prg32_controller_read(void) { return rt_input(0) | rt_input(1); }

/* @abi native */
uint32_t prg32_input_read_menu(void) { return prg32_controller_read() & PRG32_INPUT_BUTTONS_MASK; }

/* @abi emulated */
void prg32_input_wait_released(uint32_t mask) {
    unsigned char stable = 0;
    while (stable < 2) {
        if ((prg32_input_read_menu() & mask) == 0) ++stable;
        else stable = 0;
        rt_wait_ms(25);
    }
}

static int32_t axis(uint32_t b, uint32_t neg, uint32_t pos) {
    int32_t v = 0;
    if (b & neg) v -= 127;
    if (b & pos) v += 127;
    return v;
}

/* @abi emulated */
int32_t prg32_input_axis_x(void) {
    return axis(prg32_controller_read(), PRG32_BTN_LEFT, PRG32_BTN_RIGHT);
}

/* @abi emulated */
int32_t prg32_input_axis_y(void) {
    return axis(prg32_controller_read(), PRG32_BTN_UP, PRG32_BTN_DOWN);
}

/* @abi fallback: digital joysticks only; returns -1 with 2048, as firmware without an analog stick */
int prg32_input_axes_raw(int *out_x, int *out_y) {
    if (out_x) *out_x = 2048;
    if (out_y) *out_y = 2048;
    return -1;
}

/* @abi fallback: digital joysticks only; returns 0, as firmware without an analog stick */
int prg32_input_has_analog(void) { return 0; }

/* @abi native */
uint16_t prg32_read_key(void) { return rt_key(); }

/* @abi native */
int prg32_read_mouse(prg32_mouse_t *m) {
    int16_t dx = 0, dy = 0;
    uint8_t b = 0;
    int present = rt_mouse(&dx, &dy, &b);
    if (!m) return present;
    m->dx = present ? dx : 0;
    m->dy = present ? dy : 0;
    m->wheel = 0;
    m->buttons = present ? b : 0;
    return present;
}

/* ---- Waiting and the frame loop ---- */

void rt_service(void) {
    if (rt_hook_audio) rt_hook_audio();
}

void rt_wait_ms(uint32_t ms) {
    uint32_t start = prg32_ticks_ms();
    while (prg32_ticks_ms() - start < ms) {
        rt_service();
        rt_idle();
    }
}

#ifdef PRG32_FPS_PROBE
/* Evaluation build only (tools/fps.py): every two seconds, one line
   "@fps <frames> <ms>" through the debug channel (the Amiga serial port).
   About 15 ms every two seconds, so the measured rate is the game's own. */
static void probe_num(uint32_t v) {
    char t[10];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) rt_debug_putc(t[--n]);
}
static void probe_line(void) {
    static uint32_t last;
    const char *p = "@fps ";
    uint32_t now = prg32_ticks_ms();
    if (rt_frame_count && now - last < 2000u) return;
    last = now;
    while (*p) rt_debug_putc(*p++);
    probe_num(rt_frame_count);
    rt_debug_putc(' ');
    probe_num(now);
    rt_debug_putc('\n');
}
#endif

void rt_show_frame(void) {
#ifdef PRG32_FPS_PROBE
    probe_line();
#endif
    if (rt_hook_frame) rt_hook_frame();
    rt_service();
    rt_present();
    rt_cleared = 0;
    ++rt_frame_count;
}

/* PRG32 runs update+draw at 30 frames per second (PRG32_FRAME_MS). */
#define FRAME_MS 33u

void PRG32_ENTRY_INIT(void);
void PRG32_ENTRY_UPDATE(void);
void PRG32_ENTRY_DRAW(void);
void rt_boot_modules(void);     /* build_config.c: modules the build always starts */

int main(void) {
    uint32_t next;
    palette_init();
    rt_hw_init();
    rng_state = 0;
    rt_boot_modules();
    PRG32_ENTRY_INIT();
    next = prg32_ticks_ms();
    for (;;) {
        PRG32_ENTRY_UPDATE();
        PRG32_ENTRY_DRAW();
        while ((int32_t)(prg32_ticks_ms() - next) < 0) {
            rt_service();
            rt_idle();
        }
        next += FRAME_MS;
        if ((int32_t)(prg32_ticks_ms() - next) > (int32_t)(4 * FRAME_MS))
            next = prg32_ticks_ms() + FRAME_MS;
        rt_show_frame();
    }
    return 0;
}
