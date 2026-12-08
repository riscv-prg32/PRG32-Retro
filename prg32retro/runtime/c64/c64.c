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
 * Double buffering: buffer 0 = VIC bank 2 (screen $8000, bitmap $A000),
 * buffer 1 = VIC bank 3 (screen $C000, bitmap $E000). The bitmap of cell n
 * starts at bitmap + n*8. Each buffer keeps a list of the cells drawn since
 * its last clear, so prg32_gfx_clear() only wipes those cells.
 *
 * Input: joystick port 2 (fire = A), port 1 fire = B, keys W A S D, SPACE
 * (A), K (B), RETURN (START).
 * Sound: SID voices 1-3; note lengths are counted by the raster interrupt.
 */
#include <string.h>
#include "rt.h"

#define POKE(a, v) (*(volatile unsigned char *)(a) = (v))
#define PEEK(a) (*(volatile unsigned char *)(a))

extern const uint8_t c64_default_map[256];
extern const uint16_t c64_rgb565[16];
extern const uint16_t c64_sid_freq[128];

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

static unsigned char back;         /* buffer being drawn, 0 or 1 */
static unsigned char flags[2][CELLS];
static unsigned int lists[2][CELLS];
static unsigned int list_end[2];   /* saved _dr_lw of each buffer */
static unsigned char bgc[2];       /* background colour of each buffer */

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
}

/* ---- Drawing (inner loops in c64_draw.s) ---- */

static const unsigned char left_mask[8] = {0xFF, 0x7F, 0x3F, 0x1F, 0x0F, 0x07, 0x03, 0x01};
static const unsigned char right_mask[8] = {0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE, 0xFF};

void rt_rect(int x, int y, int w, int h, uint8_t idx) {
    /* Clipped already: 0 <= x < 320, 0 <= y < 200, so unsigned maths is safe. */
    unsigned int ux = (unsigned int)x, ux1 = ux + (unsigned int)w - 1u;
    unsigned char uy = (unsigned char)y, uy1 = (unsigned char)(uy + (unsigned char)h - 1u);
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
    cl_color = c;
    clear_cells();
    if (bgc[back] != c) {
        memset(dr_sc, c, CELLS);
        bgc[back] = c;
    }
}

/* ---- Sprites: converted once to 8x8 tiles of (mask, dominant colour) ---- */

#define SPRITE_CACHE 6
#define SPRITE_MAX_TILES 9

typedef struct {
    const uint16_t *src;
    unsigned char tw, th;
    unsigned char mask[SPRITE_MAX_TILES][8];
    unsigned char color[SPRITE_MAX_TILES];
} sprite_entry;

static sprite_entry sprites[SPRITE_CACHE];
static unsigned char sprite_next;

static sprite_entry *sprite_convert(int w, int h, const uint16_t *px) {
    unsigned char i, tx, ty, r, c, t, best;
    unsigned char counts16[16];
    uint16_t col;
    sprite_entry *e;
    for (i = 0; i < SPRITE_CACHE; ++i) {
        if (sprites[i].src == px) return &sprites[i];
    }
    e = &sprites[sprite_next];
    sprite_next = (unsigned char)((sprite_next + 1) % SPRITE_CACHE);
    e->src = px;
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
                    if (col) {
                        m |= (unsigned char)(0x80 >> c);
                        ++counts16[cmap[rt_index_for_rgb565(col)]];
                    }
                }
                e->mask[t][r] = m;
            }
            best = 1;
            for (i = 0; i < 16; ++i) {
                if (counts16[i] > counts16[best]) best = i;
            }
            e->color[t] = best;
        }
    }
    return e;
}

void rt_sprite_rgb(int x, int y, int w, int h, const uint16_t *pixels) {
    sprite_entry *e;
    unsigned char tx, ty, r, t;
    int sx, sy;
    if (x <= -w || y <= -h || x >= PRG32_GAME_W || y >= PRG32_GAME_H) return;
    e = sprite_convert(w, h, pixels);
    t = 0;
    for (ty = 0; ty < e->th; ++ty) {
        sy = y + ty * 8;
        for (tx = 0; tx < e->tw; ++tx, ++t) {
            sx = x + tx * 8;
            if (sx <= -8 || sx >= PRG32_GAME_W) continue;
            for (r = 0; r < 8; ++r) paint_row8(sx, sy + r, e->mask[t][r], e->color[t]);
        }
    }
}

/* ---- Palette ---- */

void rt_palette_changed(uint8_t idx) {
    /* Nearest VIC-II colour by squared RGB565 component distance. */
    uint16_t c = rt_palette[idx], v;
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
    cmap[idx] = best;
}

/* ---- Frame ---- */

void rt_present(void) {
    rt_dd00 = (unsigned char)((PEEK(0xDD00) & 0xFC) | banks[back]);
    rt_flip_req = 1;
    while (rt_flip_req) {
    }
    select_back((unsigned char)(back ^ 1));
}

uint32_t prg32_ticks_ms(void) {
    uint32_t t;
    do {
        t = rt_ms;
    } while (t != rt_ms);
    return t;
}

/* ---- Input ---- */

static unsigned char key_row(unsigned char row_mask) {
    unsigned char v;
    POKE(0xDC00, row_mask);
    v = PEEK(0xDC01);
    POKE(0xDC00, 0xFF);
    return (unsigned char)~v;
}

uint32_t prg32_input_read(void) {
    unsigned char j2, j1, k;
    unsigned int b = 0;
    POKE(0xDC00, 0xFF);
    j2 = (unsigned char)(~PEEK(0xDC00) & 0x1F);
    j1 = (unsigned char)(~PEEK(0xDC01) & 0x1F);
    if (j2 & 0x01) b |= PRG32_BTN_UP;
    if (j2 & 0x02) b |= PRG32_BTN_DOWN;
    if (j2 & 0x04) b |= PRG32_BTN_LEFT;
    if (j2 & 0x08) b |= PRG32_BTN_RIGHT;
    if (j2 & 0x10) b |= PRG32_BTN_A;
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
    }
    return b;
}

/* ---- Sound ---- */

static void voice_start(unsigned char v, uint16_t freq, unsigned char wave,
                        uint32_t ms) {
    unsigned int reg = 0xD400 + v * 7;
    uint32_t frames = (ms + 19ul) / 20ul;
    if (frames == 0) frames = 1;
    if (frames > 0xFFFFul) frames = 0xFFFFul;
    __asm__("sei");
    POKE(reg + 4, (unsigned char)(wave & 0xFE));  /* restart envelope */
    POKE(reg + 0, (unsigned char)(freq & 0xFF));
    POKE(reg + 1, (unsigned char)(freq >> 8));
    POKE(reg + 2, 0x00);
    POKE(reg + 3, 0x08);                          /* 50% pulse */
    POKE(reg + 5, 0x09);                          /* attack 0, decay 9 */
    POKE(reg + 6, 0xA4);                          /* sustain 10, release 4 */
    POKE(reg + 4, (unsigned char)(wave | 0x01));  /* gate on */
    rt_snd_ctrl[v] = wave;
    rt_snd_lo[v] = (unsigned char)(frames & 0xFF);
    rt_snd_hi[v] = (unsigned char)(frames >> 8);
    __asm__("cli");
}

void prg32_buzzer_tone(uint32_t hz, uint32_t ms, uint16_t duty) {
    uint32_t f;
    (void)duty;
    if (!hz || !ms) return;
    f = (hz * 1090ul) >> 6;   /* hz * 2^24 / 985248 */
    if (f > 0xFFFFul) f = 0xFFFFul;
    voice_start(0, (uint16_t)f, 0x40, ms);
}

void prg32_audio_note(uint8_t channel, uint8_t instrument, uint8_t note,
                      uint8_t volume, uint32_t duration_ms) {
    static const unsigned char waves[4] = {0x40, 0x10, 0x20, 0x40};
    (void)volume;
    if (note > 127) return;
    voice_start((unsigned char)(channel % 3), c64_sid_freq[note],
                waves[instrument & 3], duration_ms ? duration_ms : 500ul);
}

void prg32_audio_note_off(uint8_t channel) {
    unsigned char v = (unsigned char)(channel % 3);
    __asm__("sei");
    rt_snd_lo[v] = 0;
    rt_snd_hi[v] = 0;
    POKE(0xD404 + v * 7, (unsigned char)(rt_snd_ctrl[v] & 0xFE));
    __asm__("cli");
}

/* ---- Start-up ---- */

void rt_hw_init(void) {
    unsigned int i;
    pal_system = PEEK(0x02A6);   /* set by the KERNAL at power-on */
    if (!pal_system) {           /* 60 Hz: 17, 17, 16 ms */
        rt_ms_steps[0] = 17;
        rt_ms_steps[1] = 17;
        rt_ms_steps[2] = 16;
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
    back = 1;
    dr_lw = lists[1];
    select_back(1);              /* show buffer 0, draw into buffer 1 */
}
