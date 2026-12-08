/*
 * PRG32-retro Commodore 64 target (cc65, C89).
 *
 * Display: VIC-II hires bitmap, 320x200, exactly the PRG32 game area.
 * Each 8x8 cell has one foreground and one background colour (screen
 * matrix nibbles), so drawing follows these rules:
 *   - a draw that covers a whole cell sets the cell background to its
 *     colour and clears the cell's pixels;
 *   - a partial draw in the cell's background colour clears pixels;
 *   - any other partial draw sets pixels and makes its colour the cell's
 *     foreground (the familiar C64 "colour clash").
 * Buffers: 0 = VIC bank 2 (screen $8000, bitmap $A000), 1 = VIC bank 3
 * (screen $C000, bitmap $E000). Each keeps a list of the cells drawn since
 * its last clear, so a clear only wipes those cells.
 *
 * Persistence (finding A19): the PRG32 framebuffer keeps its pixels from
 * one frame to the next. The target starts single-buffered (drawing into
 * the buffer shown) and becomes double-buffered after two frames in a row
 * that start with a full clear. In double-buffered mode, a frame whose
 * first drawing is not a full clear first copies the shown buffer into the
 * one being drawn, and the target goes back to single-buffered mode.
 *
 * Input: joystick port 2 (fire = A), port 1 fire = B, keys W A S D, SPACE
 * (A), K (B), RETURN (START); joystick port 1 is player 2. Typed keys go to
 * prg32_read_key.
 * Time: the raster interrupt adds 20 ms (PAL) or 17/17/16 ms (NTSC) per
 * frame; the raster line gives the milliseconds in between (finding A8).
 * Sound: SID voices 1-3; note lengths are counted by the raster interrupt.
 * Saves: one sequential file per slot on the boot drive, through the KERNAL
 * (banked in only for the transfer).
 */
#include <string.h>
#include "rt.h"

#define POKE(a, v) (*(volatile unsigned char *)(a) = (v))
#define PEEK(a) (*(volatile unsigned char *)(a))

extern const uint8_t c64_default_map[256];
extern const uint16_t c64_rgb565[16];

/* c64_irq.s */
void rt_irq_install(void);
extern volatile uint32_t rt_frames;
extern volatile uint32_t rt_ms;
extern unsigned char rt_ms_steps[3];
extern volatile unsigned char rt_flip_req;
extern volatile unsigned char rt_dd00;
extern volatile unsigned char rt_snd_lo[3];
extern volatile unsigned char rt_snd_hi[3];
extern volatile unsigned char rt_snd_ctrl[3];

#define CELLS 1000

uint8_t cmap[256];                 /* PRG32 index -> C64 colour (used by c64_draw.s) */
static unsigned char pal_system;   /* 1 = PAL, 0 = NTSC */
static unsigned int frame_lines;   /* 312 PAL, 263 NTSC */

static unsigned char back;         /* buffer being drawn, 0 or 1 */
static unsigned char front;        /* buffer shown */
/* The cell tables live between the screens (c64.cfg HIBSS). */
#pragma bss-name (push, "HIBSS")
static unsigned char flags[2][CELLS];
static unsigned int lists[2][CELLS];
static unsigned int list_end[2];   /* saved _dr_lw of each buffer */
static unsigned char bgc[2];       /* background colour of each buffer */
static unsigned char single = 1;   /* draw into the shown buffer */
static unsigned char clear_streak;
unsigned char c64_fresh;           /* no drawing yet in this frame (read by c64_draw.s) */
/* Palette indices drawn into each buffer since its last clear (A6). */
static unsigned char c64_used[2][256];
#pragma bss-name (pop)
unsigned char *dr_used;            /* c64_used of the buffer being drawn (c64_draw.s) */

static unsigned char *const bitmaps[2] = {(unsigned char *)0xA000,
                                          (unsigned char *)0xE000};
static unsigned char *const screens[2] = {(unsigned char *)0x8000,
                                          (unsigned char *)0xC000};
static const unsigned char banks[2] = {0x01, 0x00}; /* $DD00 bits: bank 2, 3 */
static unsigned int mul40[25];

/* c64_draw.s */
extern unsigned char *dr_bm, *dr_sc, *dr_fl;
extern unsigned int *dr_lb, *dr_lw;
extern unsigned int p_cell;
extern unsigned char p_r0, p_r1, p_mask, p_ci;
extern unsigned char rc_cx0, rc_cx1, rc_cy0, rc_cy1, rc_ry0, rc_ry1, rc_lm, rc_rm;
extern const uint8_t *gl_rows;
extern unsigned char gl_color, cl_color;
void paint1(void);
void rect_cells(void);
void glyph_cell(void);
void clear_cells(void);

static void select_back(unsigned char b) {
    list_end[back] = (unsigned int)dr_lw;
    back = b;
    dr_bm = bitmaps[b];
    dr_sc = screens[b];
    dr_fl = flags[b];
    dr_lb = lists[b];
    dr_lw = (unsigned int *)list_end[b];
    dr_used = c64_used[b];
}

/* The first drawing of a frame in double-buffered mode, when it is not a
 * full clear: make the buffer being drawn a copy of the one shown. */
void c64_first_draw(void) {
    unsigned int used;
    c64_fresh = 0;
    if (single) return;
    list_end[back] = (unsigned int)dr_lw;
    memcpy(bitmaps[back], bitmaps[front], 8000);
    memcpy(screens[back], screens[front], CELLS);
    memcpy(flags[back], flags[front], CELLS);
    used = list_end[front] - (unsigned int)lists[front];
    memcpy(lists[back], lists[front], used);
    list_end[back] = (unsigned int)lists[back] + used;
    dr_lw = (unsigned int *)list_end[back];
    bgc[back] = bgc[front];
    memcpy(c64_used[back], c64_used[front], 256);
}

/* ---- Drawing (inner loops in c64_draw.s) ---- */

static const unsigned char left_mask[8] = {0xFF, 0x7F, 0x3F, 0x1F, 0x0F, 0x07, 0x03, 0x01};
static const unsigned char right_mask[8] = {0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE, 0xFF};

void rt_rect(int x, int y, int w, int h, uint8_t idx) {
    /* Clipped already: 0 <= x < 320, 0 <= y < 200, so unsigned maths is safe. */
    unsigned int ux = (unsigned int)x, ux1 = ux + (unsigned int)w - 1u;
    unsigned char uy = (unsigned char)y, uy1 = (unsigned char)(uy + (unsigned char)h - 1u);
    if (c64_fresh) c64_first_draw();
    dr_used[idx] = 1;
    p_ci = cmap[idx];
    rc_cx0 = (unsigned char)(ux >> 3);
    rc_cx1 = (unsigned char)(ux1 >> 3);
    rc_cy0 = (unsigned char)(uy >> 3);
    rc_cy1 = (unsigned char)(uy1 >> 3);
    rc_ry0 = (unsigned char)(uy & 7);
    rc_ry1 = (unsigned char)(uy1 & 7);
    rc_lm = left_mask[(unsigned char)ux & 7];
    rc_rm = right_mask[(unsigned char)ux1 & 7];
    rect_cells();
}

/* Text whose cells line up with the 8x8 grid: the whole string in assembly. */
extern const char *tx_str;
void text_cells(void);

int rt_text_aligned(int x, int y, const char *s, uint8_t fg, uint8_t bg) {
    if ((((unsigned char)x | (unsigned char)y) & 7) != 0 || x < 0 || y < 0 ||
        x >= PRG32_GAME_W || y > PRG32_GAME_H - 8)
        return 0;
    if (c64_fresh) c64_first_draw();
    dr_used[fg] = dr_used[bg] = 1;
    rc_cx0 = (unsigned char)((unsigned int)x >> 3);
    p_cell = mul40[(unsigned char)y >> 3] + rc_cx0;
    gl_color = (unsigned char)((cmap[fg] << 4) | cmap[bg]);
    tx_str = s;
    text_cells();
    return 1;
}

/* Paint one row of up to 8 pixels starting at (x, y); x may be negative. */
static void paint_row8(int x, int y, unsigned char bits, unsigned char ci) {
    int cxl;
    unsigned char sh;
    if (!bits || y < 0 || y >= PRG32_GAME_H) return;
    cxl = ((x + 64) >> 3) - 8;   /* floor(x / 8) without signed shifts */
    sh = (unsigned char)(x - (cxl << 3));
    p_ci = ci;
    p_r0 = p_r1 = (unsigned char)(y & 7);
    if (cxl >= 0 && cxl < 40) {
        p_mask = (unsigned char)(bits >> sh);
        if (p_mask) {
            p_cell = mul40[y >> 3] + (unsigned int)cxl;
            paint1();
        }
    }
    if (sh && cxl + 1 >= 0 && cxl + 1 < 40) {
        p_mask = (unsigned char)(bits << (8 - sh));
        if (p_mask) {
            p_cell = mul40[y >> 3] + (unsigned int)(cxl + 1);
            paint1();
        }
    }
}

void rt_glyph(int x, int y, const uint8_t *rows, uint8_t fg, uint8_t bg) {
    unsigned char r, f = cmap[fg];
    if (c64_fresh) c64_first_draw();
    dr_used[fg] = dr_used[bg] = 1;
    if (((x | y) & 7) == 0) {
        p_cell = mul40[y >> 3] + (unsigned int)(x >> 3);
        gl_rows = rows;
        gl_color = (unsigned char)((f << 4) | cmap[bg]);
        glyph_cell();
        return;
    }
    rt_rect(x, y, 8, 8, bg);
    for (r = 0; r < 8; ++r) paint_row8(x, y + r, rows[r], f);
}

void rt_clear(uint8_t idx) {
    unsigned char c = cmap[idx];
    c64_fresh = 0;                  /* a full clear: nothing to keep */
    cl_color = c;
    memset(dr_used, 0, 256);
    dr_used[idx] = 1;
    clear_cells();
    if (bgc[back] != c) {
        memset(dr_sc, c, CELLS);
        bgc[back] = c;
    }
}

/* ---- Sprites: converted once to 8x8 tiles of (mask, dominant colour) ----
 * The cache is keyed by the pixel pointer, size, key colour and a hash of
 * 32 sampled pixels, so a buffer rewritten in place is converted again
 * (finding A7); least recently used entry replaced. */

#define SPRITE_CACHE 6
#define SPRITE_MAX_TILES 9

typedef struct {
    const uint16_t *src;
    uint16_t key, hash;
    unsigned char tw, th, age;
    unsigned char mask[SPRITE_MAX_TILES][8];
    unsigned char color[SPRITE_MAX_TILES];
    unsigned char index[SPRITE_MAX_TILES];   /* a palette index of that colour */
} sprite_entry;

static sprite_entry sprites[SPRITE_CACHE];
static unsigned char sprite_clock;

static uint16_t sample_hash(const uint16_t *px, unsigned int n) {
    uint16_t h = (uint16_t)n;
    unsigned int i, step = n >> 5;
    if (!step) step = 1;
    /* h*31 + p: rotate-and-xor would cancel, because the 16 rotations repeat
       within 32 samples and a uniform fill hashed the same in any colour. */
    for (i = 0; i < n; i += step) h = (uint16_t)((h << 5) - h + px[i]);
    return h;
}

static sprite_entry *sprite_convert(int w, int h, const uint16_t *px, uint16_t key) {
    unsigned char i, tx, ty, r, c, t, best, oldest = 0;
    unsigned char counts16[16], idx16[16];
    uint16_t col, hash = sample_hash(px, (unsigned int)w * (unsigned int)h);
    sprite_entry *e;
    ++sprite_clock;
    for (i = 0; i < SPRITE_CACHE; ++i) {
        e = &sprites[i];
        if (e->src == px && e->key == key && e->hash == hash && e->tw == (w >> 3)) {
            e->age = sprite_clock;
            return e;
        }
        if ((unsigned char)(sprite_clock - e->age) > (unsigned char)(sprite_clock - sprites[oldest].age))
            oldest = i;
    }
    e = &sprites[oldest];
    e->src = px;
    e->key = key;
    e->hash = hash;
    e->age = sprite_clock;
    e->tw = (unsigned char)(w >> 3);
    e->th = (unsigned char)(h >> 3);
    if (e->tw * e->th > SPRITE_MAX_TILES) e->th = (unsigned char)(SPRITE_MAX_TILES / e->tw);
    t = 0;
    for (ty = 0; ty < e->th; ++ty) {
        for (tx = 0; tx < e->tw; ++tx, ++t) {
            memset(counts16, 0, sizeof counts16);
            for (r = 0; r < 8; ++r) {
                unsigned char m = 0;
                const uint16_t *row = px + (unsigned int)(ty * 8 + r) * (unsigned int)w + tx * 8;
                for (c = 0; c < 8; ++c) {
                    col = row[c];
                    if (col != key) {
                        unsigned char pi = rt_index_for_rgb565(col);
                        m |= (unsigned char)(0x80 >> c);
                        ++counts16[cmap[pi]];
                        idx16[cmap[pi]] = pi;
                    }
                }
                e->mask[t][r] = m;
            }
            best = 0;
            for (i = 1; i < 16; ++i) {
                if (counts16[i] > counts16[best]) best = i;
            }
            e->color[t] = best;
            e->index[t] = idx16[best];
        }
    }
    return e;
}

void rt_sprite_rgb(int x, int y, int w, int h, const uint16_t *pixels, uint16_t key) {
    sprite_entry *e;
    unsigned char tx, ty, r, t;
    int sx, sy;
    if (x <= -w || y <= -h || x >= PRG32_GAME_W || y >= PRG32_GAME_H) return;
    if (c64_fresh) c64_first_draw();
    e = sprite_convert(w, h, pixels, key);
    t = 0;
    for (ty = 0; ty < e->th; ++ty) {
        sy = y + ty * 8;
        for (tx = 0; tx < e->tw; ++tx, ++t) {
            sx = x + tx * 8;
            if (sx <= -8 || sx >= PRG32_GAME_W) continue;
            dr_used[e->index[t]] = 1;
            for (r = 0; r < 8; ++r) paint_row8(sx, sy + r, e->mask[t][r], e->color[t]);
        }
    }
}

/* ---- Palette ---- */

/* Nearest VIC-II colour by squared RGB565 component distance. */
static unsigned char nearest(uint16_t c) {
    uint16_t v;
    int r = (c >> 11) & 31, g = (c >> 6) & 31, b = c & 31, dr, dg, db;
    unsigned int d, best_d = 0xFFFF;
    unsigned char i, best = 0;
    for (i = 0; i < 16; ++i) {
        v = c64_rgb565[i];
        dr = r - ((v >> 11) & 31);
        dg = g - ((v >> 6) & 31);
        db = b - (v & 31);
        d = (unsigned int)(dr * dr) + (unsigned int)(dg * dg) + (unsigned int)(db * db);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

/* A changed palette entry recolours what is on screen (finding A6). The
 * screen holds VIC-II colours, not palette indices, so a buffer is
 * recoloured (old colour's nibbles to the new colour) when the entry was
 * drawn into it since its last clear and no other entry drawn there shares
 * its old colour; otherwise the pixels keep their colour until redrawn
 * (docs/runtime-c64.md). */
void rt_palette_changed(uint8_t idx) {
    unsigned char old = cmap[idx], nu = nearest(rt_palette[idx]), b, v;
    unsigned int n, i;
    unsigned char *sc;
    cmap[idx] = nu;
    if (old == nu) return;
    for (b = 0; b < 2; ++b) {
        if (!c64_used[b][idx]) continue;
        for (i = 0; i < 256; ++i)
            if (i != idx && c64_used[b][i] && cmap[i] == old) break;
        if (i < 256) continue;
        sc = screens[b];
        for (n = 0; n < CELLS; ++n) {
            v = sc[n];
            if ((v >> 4) == old) v = (unsigned char)((v & 0x0F) | (nu << 4));
            if ((v & 0x0F) == old) v = (unsigned char)((v & 0xF0) | nu);
            sc[n] = v;
        }
        if (bgc[b] == old) bgc[b] = nu;
    }
}

uint16_t rt_read_rgb565(int x, int y) {
    unsigned int cell = mul40[(unsigned char)y >> 3] + ((unsigned int)x >> 3);
    unsigned char bits = bitmaps[back][cell * 8u + ((unsigned char)y & 7)];
    unsigned char sc = screens[back][cell];
    return c64_rgb565[(bits & (0x80 >> ((unsigned char)x & 7))) ? sc >> 4 : sc & 0x0F];
}

/* ---- Frame ---- */

void rt_present(void) {
    if (single) {
        clear_streak = rt_cleared ? (unsigned char)(clear_streak + 1) : 0;
        if (clear_streak >= 2) {
            single = 0;                       /* next frame into the hidden buffer */
            select_back((unsigned char)(front ^ 1));
        }
    } else {
        rt_dd00 = (unsigned char)((PEEK(0xDD00) & 0xFC) | banks[back]);
        rt_flip_req = 1;
        while (rt_flip_req) {
        }
        front = back;
        if (!rt_cleared) {
            single = 1;                       /* incremental drawing: keep one buffer */
            clear_streak = 0;
        } else {
            select_back((unsigned char)(front ^ 1));
        }
    }
    c64_fresh = 1;
}

/* @abi native: raster interrupt milliseconds plus the raster position (1 ms steps) */
uint32_t prg32_ticks_ms(void) {
    uint32_t t;
    unsigned int line;
    do {
        t = rt_ms;
        line = PEEK(0xD012) | ((PEEK(0xD011) & 0x80) << 1);
    } while (t != rt_ms);
    line = line >= 251u ? line - 251u : line + frame_lines - 251u;
    return t + ((line * 131u) >> 11);         /* 15.6 lines a millisecond */
}

uint32_t rt_micros(void) {
    uint32_t t;
    unsigned int line;
    do {
        t = rt_ms;
        line = PEEK(0xD012) | ((PEEK(0xD011) & 0x80) << 1);
    } while (t != rt_ms);
    line = line >= 251u ? line - 251u : line + frame_lines - 251u;
    return t * 1000ul + (uint32_t)line * 64u;  /* one raster line is 63.5 us */
}

void rt_idle(void) {}

/* ---- Input ---- */

static unsigned char key_row(unsigned char row_mask) {
    unsigned char v;
    POKE(0xDC00, row_mask);
    v = PEEK(0xDC01);
    POKE(0xDC00, 0xFF);
    return (unsigned char)~v;
}

static unsigned char port1(void) {
    POKE(0xDC00, 0xFF);
    return (unsigned char)(~PEEK(0xDC01) & 0x1F);
}

static uint32_t joy_bits(unsigned char j) {
    uint32_t b = 0;
    if (j & 0x01) b |= PRG32_BTN_UP;
    if (j & 0x02) b |= PRG32_BTN_DOWN;
    if (j & 0x04) b |= PRG32_BTN_LEFT;
    if (j & 0x08) b |= PRG32_BTN_RIGHT;
    if (j & 0x10) b |= PRG32_BTN_A;
    return b;
}

uint32_t rt_input(uint8_t player) {
    unsigned char j1, k;
    uint32_t b;
    j1 = port1();
    if (player == 1) return joy_bits(j1);
    if (player) return 0;
    POKE(0xDC00, 0xFF);
    b = joy_bits((unsigned char)(~PEEK(0xDC00) & 0x1F));
    if (j1 & 0x10) b |= PRG32_BTN_B;
    if (j1 == 0) {  /* port 1 shares lines with the keyboard */
        k = key_row(0xFD);              /* row 1: W A S */
        if (k & 0x02) b |= PRG32_BTN_UP;
        if (k & 0x04) b |= PRG32_BTN_LEFT;
        if (k & 0x20) b |= PRG32_BTN_DOWN;
        if (key_row(0xFB) & 0x04) b |= PRG32_BTN_RIGHT;  /* D */
        if (key_row(0x7F) & 0x10) b |= PRG32_BTN_A;      /* SPACE */
        if (key_row(0xEF) & 0x20) b |= PRG32_BTN_B;      /* K */
        if (key_row(0xFE) & 0x02) b |= PRG32_BTN_START;  /* RETURN */
        if (key_row(0xFE) & 0x10) b |= PRG32_BTN_SELECT; /* F1 */
    }
    return b;
}

/* The keyboard matrix as ASCII: [row][bit], unshifted then shifted; 0 for
 * keys that type nothing (shift, CTRL, C=, cursor and function keys). */
static const char keys_plain[64] = {
    8, 10, 0, 0, 0, 0, 0, 0,                 /* DEL RETURN CRSR-R F7 F1 F3 F5 CRSR-D */
    '3', 'w', 'a', '4', 'z', 's', 'e', 0,
    '5', 'r', 'd', '6', 'c', 'f', 't', 'x',
    '7', 'y', 'g', '8', 'b', 'h', 'u', 'v',
    '9', 'i', 'j', '0', 'm', 'k', 'o', 'n',
    '+', 'p', 'l', '-', '.', ':', '@', ',',
    '#', '*', ';', 0, 0, '=', '^', '/',      /* pound HOME RSHIFT */
    '1', '_', 0, '2', ' ', 0, 'q', 27        /* left-arrow CTRL C= RUN/STOP */
};
static const char keys_shift[64] = {
    127, 10, 0, 0, 0, 0, 0, 0,
    '#', 'W', 'A', '$', 'Z', 'S', 'E', 0,
    '%', 'R', 'D', '&', 'C', 'F', 'T', 'X',
    '\'', 'Y', 'G', '(', 'B', 'H', 'U', 'V',
    ')', 'I', 'J', '0', 'M', 'K', 'O', 'N',
    '+', 'P', 'L', '-', '>', '[', '@', '<',
    '#', '*', ']', 0, 0, '=', '^', '?',
    '!', '_', 0, '"', ' ', 0, 'Q', 27
};
static unsigned char key_prev[8];

uint16_t rt_key(void) {
    unsigned char row, bit, now, shift;
    if (port1()) return 0;
    shift = (unsigned char)((key_row(0xFD) & 0x80) || (key_row(0xBF) & 0x10));
    for (row = 0; row < 8; ++row) {
        now = key_row((unsigned char)~(1u << row));
        if (row == 1) now &= 0x7F;               /* left shift */
        if (row == 6) now &= (unsigned char)~0x10; /* right shift */
        if (row == 7) now &= (unsigned char)~0x24; /* CTRL, C= */
        bit = (unsigned char)(now & (unsigned char)~key_prev[row]);
        key_prev[row] = now;
        if (bit) {
            unsigned char b = 0;
            while (!(bit & 1)) {
                bit >>= 1;
                ++b;
            }
            b = (unsigned char)((shift ? keys_shift : keys_plain)[row * 8 + b]);
            if (b) return b;
        }
    }
    return 0;
}

/* @abi fallback: no mouse is detected on the C64 (a 1351 cannot be told from paddles) */
int rt_mouse(int16_t *dx, int16_t *dy, uint8_t *buttons) {
    *dx = *dy = 0;
    *buttons = 0;
    return 0;
}

/* ---- Sound: SID ---- */

const uint8_t rt_voice_count = 3;
static uint32_t sid_clock = 985248ul;
static const unsigned char wave_bits[4] = {0x40, 0x10, 0x20, 0x80};

static uint16_t sid_freq(uint32_t hz) {
    /* hz * 2^24 / clock: (hz << 10) / (clock >> 14) keeps 32 bits up to 4 MHz. */
    uint32_t f = (hz << 10) / (sid_clock >> 14);
    return (uint16_t)(f > 0xFFFFul ? 0xFFFFul : f);
}

/* Interrupt state is kept (PHP/PLP), not forced on (finding A5). */
static void voice_start(unsigned char v, uint16_t freq, unsigned char wave, unsigned char vol,
                        uint32_t ms) {
    unsigned int reg = 0xD400 + v * 7;
    uint32_t frames = ms ? (ms + 19ul) / 20ul : 0;
    if (ms && !frames) frames = 1;
    if (frames > 0xFFFFul) frames = 0xFFFFul;
    __asm__("php");
    __asm__("sei");
    POKE(reg + 4, (unsigned char)(wave & 0xFE));  /* restart envelope */
    POKE(reg + 0, (unsigned char)(freq & 0xFF));
    POKE(reg + 1, (unsigned char)(freq >> 8));
    POKE(reg + 2, 0x00);
    POKE(reg + 3, 0x08);                          /* 50% pulse */
    POKE(reg + 5, 0x00);                          /* attack 0, decay 0 */
    POKE(reg + 6, (unsigned char)(((vol > 63 ? 15 : vol >> 2) << 4) | 0x04)); /* sustain, release */
    POKE(reg + 4, (unsigned char)(wave | 0x01));  /* gate on */
    rt_snd_ctrl[v] = wave;
    rt_snd_lo[v] = (unsigned char)(frames & 0xFF);
    rt_snd_hi[v] = (unsigned char)(frames >> 8);
    __asm__("plp");
}

void rt_voice_tone(uint8_t v, uint32_t hz, uint8_t wave, uint8_t vol, int8_t pan, uint32_t ms) {
    (void)pan;
    if (v >= 3) return;
    voice_start(v, sid_freq(hz), wave_bits[wave & 3u], vol, ms);
}

/* PCM on the SID (an approximation, docs/runtime-c64.md): a looping sample
 * plays its loop's fundamental as a triangle, a one-shot sample a noise
 * burst of its length at a pitch from its rate. */
void rt_voice_pcm(uint8_t v, const uint8_t *data, uint32_t len, uint32_t loop_start,
                  uint32_t loop_len, uint32_t rate, uint8_t vol, int8_t pan, uint8_t fmt) {
    (void)data;
    (void)loop_start;
    (void)pan;
    (void)fmt;
    if (v >= 3 || !rate) return;
    if (loop_len) voice_start(v, sid_freq(rate / loop_len), 0x10, vol, 0);
    else voice_start(v, sid_freq(rate >> 3), 0x80, vol, (len * 1000ul) / rate + 1u);
}

void rt_voice_volume(uint8_t v, uint8_t vol) {
    if (v < 3) POKE(0xD406 + v * 7, (unsigned char)(((vol > 63 ? 15 : vol >> 2) << 4) | 0x04));
}

void rt_voice_rate(uint8_t v, uint32_t hz) {
    uint16_t f;
    if (v >= 3) return;
    f = sid_freq(rt_snd_ctrl[v] == 0x80 ? hz >> 3 : hz);
    __asm__("php");
    __asm__("sei");
    POKE(0xD400 + v * 7, (unsigned char)(f & 0xFF));
    POKE(0xD401 + v * 7, (unsigned char)(f >> 8));
    __asm__("plp");
}

void rt_voice_off(uint8_t v) {
    if (v >= 3) return;
    __asm__("php");
    __asm__("sei");
    rt_snd_lo[v] = 0;
    rt_snd_hi[v] = 0;
    POKE(0xD404 + v * 7, (unsigned char)(rt_snd_ctrl[v] & 0xFE));
    __asm__("plp");
}

int rt_voice_busy(uint8_t v) { return v < 3 && (rt_snd_lo[v] | rt_snd_hi[v]) != 0; }

/* ---- Debug text: a ring in RAM, readable from the VICE monitor ---- */

#pragma bss-name (push, "HIBSS")
char rt_debug_ring[256];
#pragma bss-name (pop)
unsigned char rt_debug_head;

void rt_debug_putc(char c) { rt_debug_ring[rt_debug_head++] = c; }

/* ---- Start-up ---- */

void rt_hw_init(void) {
    unsigned int i;
    memset((void *)0x8400, 0, 0x1C00);   /* HIBSS and HIBSS2: not cleared by the */
    memset((void *)0xC400, 0, 0x0C00);   /* cc65 start-up code */
    pal_system = PEEK(0x02A6);   /* set by the KERNAL at power-on */
    frame_lines = 312;
    if (!pal_system) {           /* 60 Hz: 17, 17, 16 ms */
        rt_ms_steps[0] = 17;
        rt_ms_steps[1] = 17;
        rt_ms_steps[2] = 16;
        frame_lines = 263;
        sid_clock = 1022727ul;
    }
    for (i = 0; i < 256; ++i) cmap[i] = c64_default_map[i];
    for (i = 0; i < 25; ++i) mul40[i] = i * 40;
    rt_irq_install();            /* ROMs out from here on */
    for (i = 0; i < 2; ++i) {
        memset(bitmaps[i], 0, 8000);
        memset(screens[i], 0, CELLS);
        list_end[i] = (unsigned int)lists[i];
        bgc[i] = 0;
    }
    memset(flags, 0, sizeof flags);
    POKE(0xD020, 0);             /* black border */
    POKE(0xD015, 0);             /* no hardware sprites */
    POKE(0xDD02, (unsigned char)(PEEK(0xDD02) | 0x03));
    POKE(0xDD00, (unsigned char)((PEEK(0xDD00) & 0xFC) | banks[0]));
    POKE(0xD018, 0x08);          /* screen at +$0000, bitmap at +$2000 */
    POKE(0xD016, 0xC8);          /* hires, 40 columns */
    POKE(0xD011, 0x3B);          /* bitmap mode, 25 rows, display on */
    for (i = 0; i < 0x18; ++i) POKE(0xD400 + i, 0);
    POKE(0xD418, 0x0F);          /* SID master volume */
    front = 0;
    back = 1;
    dr_lw = lists[1];
    select_back(0);              /* single-buffered: draw into the buffer shown */
    c64_fresh = 1;
}
