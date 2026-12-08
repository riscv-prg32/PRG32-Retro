/*
 * PRG32-retro Amiga target (OCS/ECS/AGA, 68000 and up). Takes over the
 * machine: no OS calls after start-up.
 *
 * Display: 320x200 low resolution, 5 bitplanes (32 colours), centred in the
 * PAL or NTSC screen, two buffers flipped in the vertical blank. Bitplanes
 * are not interleaved: plane p of a buffer starts at p * 8000.
 * Colours: a PRG32 palette index gets its own colour register the first time
 * it is drawn; after 32 registers it shares the nearest one. prg32_palette_set
 * on an index that owns a register recolours the screen, as on the console.
 * Drawing: clears and rectangles use the blitter; text and sprites the CPU.
 * Input: joystick in port 2 (fire = A, second button = B), left mouse button
 * in port 1 = START. Emulators map cursor keys and fire keys to port 2.
 * Sound: Paula channels 0-3 playing a square wave.
 */
#include "rt.h"

#define REG16(o) (*(volatile uint16_t *)(0xdff000 + (o)))
#define REG32(o) (*(volatile uint32_t *)(0xdff000 + (o)))
#define CIAA_PRA (*(volatile uint8_t *)0xbfe001)

#define DMACONR 0x002
#define VPOSR 0x004
#define JOY1DAT 0x00c
#define POTGOR 0x016
#define INTREQR 0x01e
#define POTGO 0x034
#define BLTCON0 0x040
#define BLTCON1 0x042
#define BLTAFWM 0x044
#define BLTALWM 0x046
#define BLTCPT 0x048
#define BLTDPT 0x054
#define BLTSIZE 0x058
#define BLTCMOD 0x060
#define BLTDMOD 0x066
#define BLTADAT 0x074
#define COP1LC 0x080
#define DIWSTRT 0x08e
#define DIWSTOP 0x090
#define DDFSTRT 0x092
#define DDFSTOP 0x094
#define DMACON 0x096
#define INTENA 0x09a
#define INTREQ 0x09c
#define BPL1PT 0x0e0
#define BPLCON0 0x100
#define BPLCON1 0x102
#define BPLCON2 0x104
#define BPLCON3 0x106
#define BPL1MOD 0x108
#define BPL2MOD 0x10a
#define COLOR00 0x180
#define FMODE 0x1fc
#define AUD0 0x0a0   /* + 0x10 per channel: LC, LEN, PER, VOL */

#define PLANES 5
#define ROW_BYTES 40
#define PLANE_BYTES (ROW_BYTES * PRG32_GAME_H)
#define BUF_BYTES (PLANES * PLANE_BYTES)

extern void *rt_sysbase;
extern uint32_t rt_vbr;
extern void rt_level3(void);
extern void rt_ignore_int(void);

static uint8_t screens[2][BUF_BYTES] __attribute__((aligned(8)));
static uint16_t copper[4] __attribute__((aligned(4)));
static int8_t square[2][32] __attribute__((aligned(4)));  /* 32- and 8-sample waves */

static uint8_t back;                 /* buffer being drawn */
static uint8_t *bp;                  /* its first plane */
static volatile uint8_t front;
static volatile uint8_t flip_req;
static volatile uint32_t frames;
static uint8_t pal_system;

/* ---- Colours ---- */

static uint8_t hwmap[256];           /* PRG32 index -> colour register, 0xff none */
static uint16_t hw_owner[32];        /* PRG32 index that owns the register */
static uint16_t hw_rgb565[32];
static volatile uint16_t hw_colors[32];
static volatile uint8_t colors_dirty;
static uint8_t hw_used;

static uint16_t to_amiga(uint16_t c) {
    return (uint16_t)((((c >> 12) & 15) << 8) | (((c >> 7) & 15) << 4) | ((c >> 1) & 15));
}

static uint8_t hw_for(uint8_t idx) {
    uint8_t h = hwmap[idx], i, best;
    uint16_t c;
    uint32_t d, best_d;
    if (h != 0xff) return h;
    c = rt_palette[idx];
    for (i = 0; i < hw_used; ++i) {
        if (hw_rgb565[i] == c) {
            hwmap[idx] = i;
            return i;
        }
    }
    if (hw_used < 32) {
        i = hw_used++;
        hw_rgb565[i] = c;
        hw_owner[i] = idx;
        hw_colors[i] = to_amiga(c);
        colors_dirty = 1;
        hwmap[idx] = i;
        return i;
    }
    best = 0;
    best_d = 0xffffffffu;
    for (i = 0; i < 32; ++i) {
        int dr = (int)((c >> 11) & 31) - (int)((hw_rgb565[i] >> 11) & 31);
        int dg = (int)((c >> 5) & 63) / 2 - (int)((hw_rgb565[i] >> 5) & 63) / 2;
        int db = (int)(c & 31) - (int)(hw_rgb565[i] & 31);
        d = (uint32_t)(dr * dr * 3 + dg * dg * 4 + db * db * 2);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    hwmap[idx] = best;
    return best;
}

void rt_palette_changed(uint8_t idx) {
    uint8_t h = hwmap[idx];
    if (h == 0xff) return;
    if (hw_owner[h] == idx) {
        hw_rgb565[h] = rt_palette[idx];
        hw_colors[h] = to_amiga(rt_palette[idx]);
        colors_dirty = 1;
    } else {
        hwmap[idx] = 0xff;   /* choose again on the next draw */
    }
}

/* ---- Blitter ---- */

static void blit_wait(void) {
    (void)REG16(DMACONR);
    while (REG16(DMACONR) & 0x4000) {
    }
}

void rt_clear(uint8_t idx) {
    uint8_t h = hw_for(idx), p;
    blit_wait();
    REG16(BLTCON1) = 0;
    REG16(BLTAFWM) = 0xffff;
    REG16(BLTALWM) = 0xffff;
    REG16(BLTDMOD) = 0;
    if (h == 0) {
        REG16(BLTCON0) = 0x0100;            /* D only, D = 0 */
        REG32(BLTDPT) = (uint32_t)bp;
        REG16(BLTSIZE) = (uint16_t)(((PLANES * PRG32_GAME_H) << 6) | (ROW_BYTES / 2));
        return;
    }
    for (p = 0; p < PLANES; ++p) {
        blit_wait();
        REG16(BLTCON0) = 0x01f0;            /* D = A, A from BLTADAT */
        REG16(BLTADAT) = (h >> p) & 1 ? 0xffff : 0;
        REG32(BLTDPT) = (uint32_t)(bp + p * PLANE_BYTES);
        REG16(BLTSIZE) = (uint16_t)((PRG32_GAME_H << 6) | (ROW_BYTES / 2));
    }
}

void rt_rect(int x, int y, int w, int h, uint8_t idx) {
    uint8_t hw = hw_for(idx), p;
    int x1 = x + w - 1;
    int wx0 = x >> 4, words = (x1 >> 4) - wx0 + 1;
    uint16_t fwm = (uint16_t)(0xffffu >> (x & 15));
    uint16_t lwm = (uint16_t)(0xffffu << (15 - (x1 & 15)));
    uint8_t *dst = bp + y * ROW_BYTES + wx0 * 2;
    uint16_t size = (uint16_t)((h << 6) | words);
    uint16_t mod = (uint16_t)(ROW_BYTES - words * 2);
    blit_wait();
    REG16(BLTCON1) = 0;
    REG16(BLTAFWM) = fwm;
    REG16(BLTALWM) = lwm;
    REG16(BLTCMOD) = mod;
    REG16(BLTDMOD) = mod;
    for (p = 0; p < PLANES; ++p) {
        blit_wait();
        /* C and D on; A is the constant BLTADAT, masked at the edges. */
        REG16(BLTCON0) = (hw >> p) & 1 ? 0x03fa : 0x030a;  /* D=A|C : D=~A&C */
        REG16(BLTADAT) = 0xffff;
        REG32(BLTCPT) = (uint32_t)dst;
        REG32(BLTDPT) = (uint32_t)dst;
        REG16(BLTSIZE) = size;
        dst += PLANE_BYTES;
    }
}

/* ---- CPU drawing ---- */

void rt_glyph(int x, int y, const uint8_t *rows, uint8_t fg, uint8_t bg) {
    uint8_t f = hw_for(fg), b = hw_for(bg), p, r, sh = (uint8_t)(x & 7);
    uint8_t *base = bp + y * ROW_BYTES + (x >> 3);
    blit_wait();
    for (p = 0; p < PLANES; ++p, base += PLANE_BYTES) {
        uint8_t fb = (f >> p) & 1, bb = (b >> p) & 1;
        uint8_t *q = base;
        for (r = 0; r < 8; ++r, q += ROW_BYTES) {
            uint8_t g = rows[r];
            uint8_t v = (uint8_t)((fb ? g : 0) | (bb ? (uint8_t)~g : 0));
            if (sh == 0) {
                q[0] = v;
            } else {
                uint16_t m = (uint16_t)(0xff00u >> sh);
                uint16_t val = (uint16_t)(((uint16_t)v << 8) >> sh);
                q[0] = (uint8_t)((q[0] & ~(m >> 8)) | (val >> 8));
                q[1] = (uint8_t)((q[1] & ~(m & 0xff)) | (val & 0xff));
            }
        }
    }
}

/* Sprites: converted once to per-plane 32-bit rows (left aligned). */
#define SPRITE_CACHE 8
typedef struct {
    const uint16_t *src;
    uint8_t w, h;
    uint32_t mask[24];
    uint32_t bits[24][PLANES];
} sprite_entry;
static sprite_entry sprites[SPRITE_CACHE];
static uint8_t sprite_next;

static sprite_entry *sprite_convert(int w, int h, const uint16_t *px) {
    int i, r, c, p;
    sprite_entry *e;
    for (i = 0; i < SPRITE_CACHE; ++i) {
        if (sprites[i].src == px) return &sprites[i];
    }
    e = &sprites[sprite_next];
    sprite_next = (uint8_t)((sprite_next + 1) % SPRITE_CACHE);
    e->src = px;
    e->w = (uint8_t)(w > 24 ? 24 : w);
    e->h = (uint8_t)(h > 24 ? 24 : h);
    for (r = 0; r < e->h; ++r) {
        uint32_t m = 0, bits[PLANES] = {0, 0, 0, 0, 0};
        for (c = 0; c < e->w; ++c) {
            uint16_t col = px[r * w + c];
            if (col) {
                uint8_t hc = hw_for(rt_index_for_rgb565(col));
                uint32_t bit = 0x80000000u >> c;
                m |= bit;
                for (p = 0; p < PLANES; ++p) {
                    if ((hc >> p) & 1) bits[p] |= bit;
                }
            }
        }
        e->mask[r] = m;
        for (p = 0; p < PLANES; ++p) e->bits[r][p] = bits[p];
    }
    return e;
}

void rt_sprite_rgb(int x, int y, int w, int h, const uint16_t *pixels) {
    sprite_entry *e;
    int r, p, b, col, py, byte0, sh;
    if (x <= -w || y <= -h || x >= PRG32_GAME_W || y >= PRG32_GAME_H) return;
    e = sprite_convert(w, h, pixels);
    byte0 = ((x + 64) >> 3) - 8;
    sh = x - byte0 * 8;
    blit_wait();
    for (r = 0; r < e->h; ++r) {
        uint32_t m;
        py = y + r;
        if (py < 0 || py >= PRG32_GAME_H) continue;
        m = e->mask[r] >> sh;
        if (!m) continue;
        for (p = 0; p < PLANES; ++p) {
            uint8_t *row = bp + p * PLANE_BYTES + py * ROW_BYTES;
            uint32_t d = e->bits[r][p] >> sh;
            for (b = 0; b < 4; ++b) {
                uint8_t mb = (uint8_t)(m >> (24 - 8 * b));
                col = byte0 + b;
                if (!mb || col < 0 || col >= ROW_BYTES) continue;
                row[col] = (uint8_t)((row[col] & ~mb) | ((uint8_t)(d >> (24 - 8 * b)) & mb));
            }
        }
    }
}

/* ---- Frame ---- */

void rt_vblank(void) {
    uint8_t i;
    uint8_t *f;
    ++frames;
    if (flip_req) {
        front = (uint8_t)(front ^ 1);
        flip_req = 0;
    }
    f = screens[front];
    for (i = 0; i < PLANES; ++i) REG32(BPL1PT + i * 4) = (uint32_t)(f + i * PLANE_BYTES);
    if (colors_dirty) {
        colors_dirty = 0;
        for (i = 0; i < 32; ++i) REG16(COLOR00 + i * 2) = hw_colors[i];
    }
    {
        extern void rt_sound_tick(void);
        rt_sound_tick();
    }
}

void rt_present(void) {
    blit_wait();
    flip_req = 1;
    while (flip_req) {
    }
    back = (uint8_t)(back ^ 1);
    bp = screens[back];
}

uint32_t prg32_ticks_ms(void) {
    uint32_t f = frames;
    return pal_system ? f * 20u : f * 50u / 3u;
}

/* ---- Input ---- */

uint32_t prg32_input_read(void) {
    uint16_t j = REG16(JOY1DAT);
    uint32_t b = 0;
    if (j & 0x0002) b |= PRG32_BTN_RIGHT;
    if (j & 0x0200) b |= PRG32_BTN_LEFT;
    if (((j >> 1) ^ j) & 0x0001) b |= PRG32_BTN_DOWN;
    if (((j >> 1) ^ j) & 0x0100) b |= PRG32_BTN_UP;
    if (!(CIAA_PRA & 0x80)) b |= PRG32_BTN_A;
    if (!(REG16(POTGOR) & 0x4000)) b |= PRG32_BTN_B;
    if (!(CIAA_PRA & 0x40)) b |= PRG32_BTN_START;
    return b;
}

/* ---- Sound ---- */

static volatile uint16_t snd_frames[4];

void rt_sound_tick(void) {
    uint8_t c;
    for (c = 0; c < 4; ++c) {
        if (snd_frames[c] && --snd_frames[c] == 0) REG16(DMACON) = (uint16_t)(1u << c);
    }
}

static void voice_start(uint8_t c, uint32_t hz, uint8_t vol, uint32_t ms) {
    uint32_t clock = pal_system ? 3546895u : 3579545u;
    uint32_t period;
    uint16_t base = (uint16_t)(AUD0 + c * 0x10);
    int8_t *wave = square[0];
    uint16_t len = 32;
    uint32_t fr = (ms + 19u) / 20u;
    if (!hz) return;
    period = clock / (hz * 32u);
    if (period < 124) {
        wave = square[1];
        len = 8;
        period = clock / (hz * 8u);
        if (period < 124) period = 124;
    }
    if (period > 65535u) period = 65535u;
    REG16(DMACON) = (uint16_t)(1u << c);            /* stop, then restart */
    REG32(base + 0) = (uint32_t)wave;
    REG16(base + 4) = (uint16_t)(len / 2);
    REG16(base + 6) = (uint16_t)period;
    REG16(base + 8) = vol > 64 ? 64 : vol;
    snd_frames[c] = (uint16_t)(fr ? (fr > 65535u ? 65535u : fr) : 1);
    REG16(DMACON) = (uint16_t)(0x8200u | (1u << c));
}

void prg32_buzzer_tone(uint32_t hz, uint32_t ms, uint16_t duty) {
    uint32_t vol = duty ? (duty > 1023u ? 64u : (duty * 64u + 1022u) / 1023u) : 48u;
    if (!ms) return;
    voice_start(0, hz, (uint8_t)vol, ms);
}

void prg32_audio_note(uint8_t channel, uint8_t instrument, uint8_t note,
                      uint8_t volume, uint32_t duration_ms) {
    /* 440 * 2^((note-69)/12) from a one-octave table */
    static const uint16_t octave[12] = {8372, 8870, 9397, 9956, 10548, 11175,
                                        11840, 12544, 13290, 14080, 14917, 15804};
    uint32_t hz;
    int o;
    (void)instrument;
    if (note > 127) return;
    o = note / 12;
    hz = octave[note % 12];            /* octave 10 (MIDI 120..131), Hz */
    hz >>= (10 - o);
    if (!hz) hz = 1;
    voice_start((uint8_t)(channel & 3), hz, (uint8_t)((volume + 3u) / 4u),
                duration_ms ? duration_ms : 500u);
}

void prg32_audio_note_off(uint8_t channel) {
    uint8_t c = (uint8_t)(channel & 3);
    snd_frames[c] = 0;
    REG16(DMACON) = (uint16_t)(1u << c);
}

/* ---- Start-up ---- */

void rt_hw_init(void) {
    int i;
    void **vectors = (void **)rt_vbr;
    pal_system = *((volatile uint8_t *)rt_sysbase + 530) != 60;   /* VBlankFrequency */

    REG16(INTENA) = 0x7fff;
    REG16(INTREQ) = 0x7fff;
    REG16(INTREQ) = 0x7fff;
    REG16(DMACON) = 0x7fff;
    for (i = 25; i <= 31; ++i) vectors[i] = (void *)rt_ignore_int;   /* levels 1-7 */
    vectors[27] = (void *)rt_level3;

    for (i = 0; i < 256; ++i) hwmap[i] = 0xff;
    hw_used = 0;
    hw_for(0);                         /* black is colour 0 (border) */
    for (i = 0; i < 16; ++i) {
        square[0][i] = 100;
        square[0][i + 16] = -100;
    }
    for (i = 0; i < 4; ++i) {
        square[1][i] = 100;
        square[1][i + 4] = -100;
    }

    REG16(FMODE) = 0;
    REG16(BPLCON0) = 0x5200;           /* 5 planes, colour */
    REG16(BPLCON1) = 0;
    REG16(BPLCON2) = 0x0024;
    REG16(BPLCON3) = 0x0c00;
    REG16(BPL1MOD) = 0;
    REG16(BPL2MOD) = 0;
    if (pal_system) {
        REG16(DIWSTRT) = 0x4881;       /* lines 72..271: centred in 256 */
        REG16(DIWSTOP) = 0x10c1;
    } else {
        REG16(DIWSTRT) = 0x3081;       /* lines 48..247 */
        REG16(DIWSTOP) = 0xf8c1;
    }
    REG16(DDFSTRT) = 0x0038;
    REG16(DDFSTOP) = 0x00d0;
    for (i = 0; i < 8; ++i) {          /* blank sprites */
        REG32(0x140 + i * 8 + 4) = 0;
    }
    copper[0] = 0xffff;                /* an empty copper list (WAIT forever) */
    copper[1] = 0xfffe;
    REG32(COP1LC) = (uint32_t)copper;
    REG16(POTGO) = 0xff00;
    for (i = 0; i < 4; ++i) REG16(AUD0 + i * 0x10 + 8) = 0;

    front = 0;
    back = 1;
    bp = screens[1];
    colors_dirty = 1;
    REG16(DMACON) = 0x8000 | 0x0200 | 0x0100 | 0x0040;   /* DMA, bitplanes, blitter */
    REG16(INTENA) = 0xc020;            /* master + VERTB */
    __asm__ volatile("move.w #0x2000,%%sr" ::: "memory");
}

/* gcc may emit calls to these. Weak: a cartridge may define its own. */
__attribute__((weak)) void *memset(void *s, int c, size_t n) {
    uint8_t *p = s;
    while (n--) *p++ = (uint8_t)c;
    return s;
}

__attribute__((weak)) void *memcpy(void *d, const void *s, size_t n) {
    uint8_t *a = d;
    const uint8_t *b = s;
    while (n--) *a++ = *b++;
    return d;
}

__attribute__((weak)) void *memmove(void *d, const void *s, size_t n) {
    uint8_t *a = d;
    const uint8_t *b = s;
    if (a < b) {
        while (n--) *a++ = *b++;
    } else {
        a += n;
        b += n;
        while (n--) *--a = *--b;
    }
    return d;
}

__attribute__((weak)) size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}
