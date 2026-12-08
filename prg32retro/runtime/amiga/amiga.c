/*
 * PRG32-retro Amiga target (OCS/ECS/AGA, 68000 and up). Takes over the
 * machine: no OS calls after start-up, except the way back to AmigaDOS.
 *
 * Display: 320x200 low resolution, 5 bitplanes (32 colours), centred in the
 * PAL or NTSC screen. Bitplanes are not interleaved: plane p of a buffer
 * starts at p * 8000. Persistence (finding A19) as on the C64: one buffer
 * shown and drawn until two frames in a row start with a full clear, then
 * two buffers flipped in the vertical blank; a frame that starts drawing
 * without a clear first gets a blitter copy of the shown buffer.
 * Colours: a PRG32 palette index gets its own colour register the first time
 * it is drawn; after 32 registers it shares the nearest one. prg32_palette_set
 * on an index that owns a register recolours the screen, as on the console.
 * Drawing: clears and rectangles use the blitter; text and sprites the CPU.
 * Input: joystick in port 2 (fire = A, second button = B), left mouse button
 * in port 1 = START; joystick in port 1 is player 2. Keyboard through the
 * CIA-A serial port with the handshake (finding A10): cursor keys, SPACE (A),
 * K (B), RETURN (START), and typed ASCII for prg32_read_key; the mouse in
 * port 1 for prg32_read_mouse.
 * Time: vertical blank count plus the beam position (1 ms steps, A8).
 * Sound: Paula channels 0-3: tone wave tables and PCM (converted to signed
 * 8-bit in chip RAM when needed).
 * Saves: kept in RAM for the session (no OS after the takeover).
 * Exit (finding A11): started from AmigaDOS, CTRL+ESC restores the system
 * and returns to the shell; from the boot disk it does nothing.
 */
#include "rt.h"

#define REG16(o) (*(volatile uint16_t *)(0xdff000 + (o)))
#define REG32(o) (*(volatile uint32_t *)(0xdff000 + (o)))
#define CIAA_PRA (*(volatile uint8_t *)0xbfe001)
#define CIAA_SDR (*(volatile uint8_t *)0xbfec01)
#define CIAA_ICR (*(volatile uint8_t *)0xbfed01)
#define CIAA_CRA (*(volatile uint8_t *)0xbfee01)

#define DMACONR 0x002
#define VPOSR 0x004
#define VHPOSR 0x006
#define JOY0DAT 0x00a
#define JOY1DAT 0x00c
#define ADKCONR 0x010
#define POTGOR 0x016
#define INTENAR 0x01c
#define INTREQR 0x01e
#define SERDATR 0x018
#define SERDAT 0x030
#define SERPER 0x032
#define POTGO 0x034
#define BLTCON0 0x040
#define BLTCON1 0x042
#define BLTAFWM 0x044
#define BLTALWM 0x046
#define BLTCPT 0x048
#define BLTAPT 0x050
#define BLTDPT 0x054
#define BLTSIZE 0x058
#define BLTCMOD 0x060
#define BLTAMOD 0x064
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
#define ADKCON 0x09e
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
extern uint8_t rt_from_os_keep;
extern void rt_level3(void);
extern void rt_level2(void);
extern void rt_ignore_int(void);
extern void rt_return_to_os(void);

/* Everything a DMA channel reads (bitplanes, the copper list, Paula's
 * waveforms and sample pool) lives in one chip RAM block that crt0 allocates
 * from exec before the takeover; code, data and bss go wherever the loader put
 * them, which is fast RAM when the machine has some (finding: chip/fast split).
 * A 512 KB chip-only machine gets everything in chip RAM, as before. */
#define POOL 32768u
#define CHIP_COPPER (2u * BUF_BYTES)
#define CHIP_WAVES (CHIP_COPPER + 8u)
#define CHIP_NOISE (CHIP_WAVES + 4u * 32u)
#define CHIP_SILENCE (CHIP_NOISE + 256u)
#define CHIP_POOL (CHIP_SILENCE + 8u)
const uint32_t rt_chip_bytes = CHIP_POOL + POOL;
extern uint8_t *rt_chip_keep;
/* Chip RAM ends at 2 MB; fast RAM (Zorro, CPU card, A500 "slow" RAM at
 * $C00000) is above it and invisible to the custom chips. */
#define IN_CHIP(p) ((uint32_t)(p) < 0x200000u)

static uint8_t (*screens)[BUF_BYTES];
static uint16_t *copper;

static uint8_t back;                 /* buffer being drawn */
static uint8_t *bp;                  /* its first plane */
static volatile uint8_t front;       /* buffer shown */
static volatile uint8_t flip_req;
static volatile uint32_t frames;
static uint8_t pal_system;
static uint8_t single = 1, clear_streak, fresh = 1;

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

/* A frame drawing without a clear in double-buffered mode: start from a
 * copy of the shown buffer, one blit per plane. */
static void first_draw(void) {
    uint8_t p;
    fresh = 0;
    if (single) return;
    for (p = 0; p < PLANES; ++p) {
        blit_wait();
        REG16(BLTCON0) = 0x09f0;            /* A and D, D = A */
        REG16(BLTCON1) = 0;
        REG16(BLTAFWM) = 0xffff;
        REG16(BLTALWM) = 0xffff;
        REG16(BLTAMOD) = 0;
        REG16(BLTDMOD) = 0;
        REG32(BLTAPT) = (uint32_t)(screens[front] + p * PLANE_BYTES);
        REG32(BLTDPT) = (uint32_t)(bp + p * PLANE_BYTES);
        REG16(BLTSIZE) = (uint16_t)((PRG32_GAME_H << 6) | (ROW_BYTES / 2));
    }
}

void rt_clear(uint8_t idx) {
    uint8_t h = hw_for(idx), p;
    fresh = 0;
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
    uint8_t *dst;
    uint16_t size = (uint16_t)((h << 6) | words);
    uint16_t mod = (uint16_t)(ROW_BYTES - words * 2);
    if (fresh) first_draw();
    dst = bp + y * ROW_BYTES + wx0 * 2;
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
    uint8_t *base;
    if (fresh) first_draw();
    base = bp + y * ROW_BYTES + (x >> 3);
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

/* Sprites: converted once to per-plane 32-bit rows (left aligned). The
 * cache is keyed by pointer, size, key colour and a hash of all pixels
 * (finding A7); the least recently used entry is replaced. */
#define SPRITE_CACHE 12
typedef struct {
    const uint16_t *src;
    uint16_t key;
    uint32_t hash, age;
    uint8_t w, h;
    uint32_t mask[24];
    uint32_t bits[24][PLANES];
} sprite_entry;
static sprite_entry sprites[SPRITE_CACHE];
static uint32_t sprite_clock;

static uint32_t pixel_hash(const uint16_t *px, int n) {
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i < n; ++i) h = (h ^ px[i]) * 16777619u;
    return h;
}

static sprite_entry *sprite_convert(int w, int h, const uint16_t *px, uint16_t key) {
    int i, r, c, p, oldest = 0;
    uint32_t hash = pixel_hash(px, w * h);
    sprite_entry *e;
    ++sprite_clock;
    for (i = 0; i < SPRITE_CACHE; ++i) {
        e = &sprites[i];
        if (e->src == px && e->key == key && e->hash == hash && e->w == w && e->h == h) {
            e->age = sprite_clock;
            return e;
        }
        if (e->age < sprites[oldest].age) oldest = i;
    }
    e = &sprites[oldest];
    e->src = px;
    e->key = key;
    e->hash = hash;
    e->age = sprite_clock;
    e->w = (uint8_t)(w > 24 ? 24 : w);
    e->h = (uint8_t)(h > 24 ? 24 : h);
    for (r = 0; r < e->h; ++r) {
        uint32_t m = 0, bits[PLANES] = {0, 0, 0, 0, 0};
        for (c = 0; c < e->w; ++c) {
            uint16_t col = px[r * w + c];
            if (col != key) {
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

void rt_sprite_rgb(int x, int y, int w, int h, const uint16_t *pixels, uint16_t key) {
    sprite_entry *e;
    int r, p, b, col, py, byte0, sh;
    if (x <= -w || y <= -h || x >= PRG32_GAME_W || y >= PRG32_GAME_H) return;
    if (fresh) first_draw();
    e = sprite_convert(w, h, pixels, key);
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

uint16_t rt_read_rgb565(int x, int y) {
    const uint8_t *q = bp + y * ROW_BYTES + (x >> 3);
    uint8_t bit = (uint8_t)(0x80 >> (x & 7)), p, reg = 0;
    blit_wait();
    for (p = 0; p < PLANES; ++p, q += PLANE_BYTES)
        if (*q & bit) reg |= (uint8_t)(1u << p);
    return hw_rgb565[reg];
}

/* ---- Frame and time ---- */

static volatile uint16_t snd_frames[4];
static uint8_t key_down[128];
static void exit_to_os(void);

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
    for (i = 0; i < 4; ++i) {
        if (snd_frames[i] && --snd_frames[i] == 0) REG16(DMACON) = (uint16_t)(1u << i);
    }
}

void rt_present(void) {
    blit_wait();
    if (single) {
        clear_streak = rt_cleared ? (uint8_t)(clear_streak + 1) : 0;
        if (clear_streak >= 2) {
            single = 0;
            back = (uint8_t)(front ^ 1);
            bp = screens[back];
        }
    } else {
        flip_req = 1;
        while (flip_req) {
        }
        if (!rt_cleared) {
            single = 1;                 /* incremental drawing: draw into the shown buffer */
            clear_streak = 0;
            back = front;
        } else {
            back = (uint8_t)(front ^ 1);
        }
        bp = screens[back];
    }
    fresh = 1;
    if (rt_from_os_keep && key_down[0x45] && key_down[0x63]) exit_to_os();   /* CTRL+ESC */
}

/* The beam line since the vertical blank: VPOSR bit 0 and VHPOSR bits 15-8. */
static void now(uint32_t *f, uint32_t *line) {
    uint32_t a;
    do {
        a = frames;
        *line = ((uint32_t)(REG16(VPOSR) & 1u) << 8) | (REG16(VHPOSR) >> 8);
    } while (a != frames);
    *f = a;
}

/* @abi native: vertical blanks plus the beam line (one line is 64 us) */
uint32_t prg32_ticks_ms(void) {
    uint32_t f, line;
    now(&f, &line);
    return (pal_system ? f * 20u : f * 50u / 3u) + (line * 64u) / 1000u;
}

uint32_t rt_micros(void) {
    uint32_t f, line;
    now(&f, &line);
    return (pal_system ? f * 20000u : f * 50000u / 3u) + line * 64u;
}

void rt_idle(void) {}

/* ---- Input ---- */

static uint32_t joy(uint16_t j) {
    uint32_t b = 0;
    if (j & 0x0002) b |= PRG32_BTN_RIGHT;
    if (j & 0x0200) b |= PRG32_BTN_LEFT;
    if (((j >> 1) ^ j) & 0x0001) b |= PRG32_BTN_DOWN;
    if (((j >> 1) ^ j) & 0x0100) b |= PRG32_BTN_UP;
    return b;
}

uint32_t rt_input(uint8_t player) {
    uint32_t b;
    if (player == 1) {
        b = joy(REG16(JOY0DAT));
        if (!(CIAA_PRA & 0x40)) b |= PRG32_BTN_A;
        return b;
    }
    if (player) return 0;
    b = joy(REG16(JOY1DAT));
    if (!(CIAA_PRA & 0x80)) b |= PRG32_BTN_A;
    if (!(REG16(POTGOR) & 0x4000)) b |= PRG32_BTN_B;
    if (!(CIAA_PRA & 0x40)) b |= PRG32_BTN_START;
    /* Keyboard: cursor keys, SPACE, K, RETURN, F1 (SELECT). */
    if (key_down[0x4c]) b |= PRG32_BTN_UP;
    if (key_down[0x4d]) b |= PRG32_BTN_DOWN;
    if (key_down[0x4f]) b |= PRG32_BTN_LEFT;
    if (key_down[0x4e]) b |= PRG32_BTN_RIGHT;
    if (key_down[0x40]) b |= PRG32_BTN_A;
    if (key_down[0x27]) b |= PRG32_BTN_B;
    if (key_down[0x44]) b |= PRG32_BTN_START;
    if (key_down[0x50]) b |= PRG32_BTN_SELECT;
    return b;
}

/* Raw key codes of the Amiga keyboard (US layout) as ASCII. */
static const char key_plain[0x50] = {
    '`', '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\\', 0, '0',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 0, '1', '2', '3',
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', 0, 0, '4', '5', '6',
    0, 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '.', '7', '8', '9',
    ' ', 8, 9, 10, 10, 27, 127, 0, 0, 0, '-', 0, 0, 0, 0, 0};
static const char key_shift[0x50] = {
    '~', '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '|', 0, '0',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 0, '1', '2', '3',
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', 0, 0, '4', '5', '6',
    0, 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '.', '7', '8', '9',
    ' ', 8, 9, 10, 10, 27, 127, 0, 0, 0, '-', 0, 0, 0, 0, 0};
static volatile uint16_t keyq[32];
static volatile uint8_t key_head, key_tail;

/* Level 2 interrupt: a key code arrived on the CIA-A serial port. It must
 * be acknowledged by holding KDAT low (serial port as output) for at least
 * 85 us, or the keyboard stops sending (finding A10). */
void rt_ports(void) {
    uint8_t icr = CIAA_ICR, raw, code, line0;
    if (!(icr & 0x08)) return;
    raw = CIAA_SDR;
    CIAA_CRA |= 0x40;                       /* handshake: KDAT low */
    code = (uint8_t)~raw;
    code = (uint8_t)((code >> 1) | (code << 7));
    if ((code & 0x7f) < 0x78) {
        uint8_t k = (uint8_t)(code & 0x7f);
        key_down[k] = (uint8_t)!(code & 0x80);
        if (!(code & 0x80) && k < 0x50) {
            uint8_t shift = key_down[0x60] || key_down[0x61] || key_down[0x62];
            char c = (shift ? key_shift : key_plain)[k];
            if (c && (uint8_t)(key_tail + 1u - key_head) <= 31u) {
                keyq[key_tail & 31u] = (uint8_t)c;
                ++key_tail;
            }
        }
    }
    line0 = (uint8_t)(REG16(VHPOSR) >> 8);  /* at least 2 lines = 128 us */
    while ((uint8_t)((REG16(VHPOSR) >> 8) - line0) < 3u) {
    }
    CIAA_CRA &= (uint8_t)~0x40;
}

uint16_t rt_key(void) {
    uint16_t k;
    if (key_head == key_tail) return 0;
    k = keyq[key_head & 31u];
    ++key_head;
    return k;
}

static uint16_t mouse_last;
static uint8_t mouse_seen;

/* The mouse in port 1: JOY0DAT counters; left = CIA-A /FIR0, right = POTGOR DATLY. */
int rt_mouse(int16_t *dx, int16_t *dy, uint8_t *buttons) {
    uint16_t m = REG16(JOY0DAT);
    if (!mouse_seen) {
        mouse_last = m;
        mouse_seen = 1;
    }
    *dx = (int16_t)(int8_t)((m & 0xff) - (mouse_last & 0xff));
    *dy = (int16_t)(int8_t)((m >> 8) - (mouse_last >> 8));
    mouse_last = m;
    *buttons = (uint8_t)((!(CIAA_PRA & 0x40) ? PRG32_MOUSE_LEFT : 0) |
                         (!(REG16(POTGOR) & 0x0400) ? PRG32_MOUSE_RIGHT : 0));
    return 1;
}

/* ---- Sound: Paula ---- */

const uint8_t rt_voice_count = 4;
static int8_t (*waves)[32];          /* pulse, triangle, saw, (noise) */
static int8_t *noise;
static int8_t *silence;
static int8_t *pool;
static uint32_t pool_used;
static struct {
    const uint8_t *src;
    uint32_t len;
    uint8_t fmt;
    int8_t *dst;
} conv[16];
static uint8_t conv_next;

static uint32_t paula_clock(void) { return pal_system ? 3546895u : 3579545u; }

static uint16_t period_for(uint32_t rate) {
    uint32_t p = rate ? paula_clock() / rate : 65535u;
    if (p < 124u) p = 124u;
    if (p > 65535u) p = 65535u;
    return (uint16_t)p;
}

static void wait_lines(uint8_t n) {
    uint8_t l0 = (uint8_t)(REG16(VHPOSR) >> 8);
    while ((uint8_t)((REG16(VHPOSR) >> 8) - l0) < n) {
    }
}

/* Start channel c on [data, data+len), then latch [loop, loop+loop_len) or
 * silence for what plays after the first pass. */
static void paula_start(uint8_t c, const int8_t *data, uint32_t len, const int8_t *loop,
                        uint32_t loop_len, uint16_t period, uint8_t vol, uint32_t ms) {
    uint16_t base = (uint16_t)(AUD0 + c * 0x10);
    uint32_t fr = ms ? (ms * (pal_system ? 50u : 60u) + 999u) / 1000u : 0;
    len &= ~1u;
    if (len < 2) return;
    if (len > 131070u) len = 131070u;
    REG16(DMACON) = (uint16_t)(1u << c);            /* stop, then restart */
    REG32(base + 0) = (uint32_t)data;
    REG16(base + 4) = (uint16_t)(len / 2);
    REG16(base + 6) = period;
    REG16(base + 8) = vol > 64 ? 64 : vol;
    snd_frames[c] = (uint16_t)(fr > 65535u ? 65535u : fr);
    REG16(DMACON) = (uint16_t)(0x8200u | (1u << c));
    wait_lines(3);                                   /* the first pass is latched */
    loop_len &= ~1u;
    if (loop && loop_len >= 2) {
        REG32(base + 0) = (uint32_t)loop;
        REG16(base + 4) = (uint16_t)(loop_len > 131070u ? 65535u : loop_len / 2);
    } else {
        REG32(base + 0) = (uint32_t)silence;
        REG16(base + 4) = 1;
    }
}

void rt_voice_tone(uint8_t v, uint32_t hz, uint8_t wave, uint8_t vol, int8_t pan, uint32_t ms) {
    const int8_t *w;
    uint32_t len = 32, rate;
    (void)pan;
    if (v >= 4 || !hz) return;
    wave &= 3u;
    w = wave == RT_WAVE_NOISE ? noise : waves[wave];
    if (wave == RT_WAVE_NOISE) len = 256;
    rate = hz * (wave == RT_WAVE_NOISE ? 8u : 32u);
    if (paula_clock() / rate < 124u && wave != RT_WAVE_NOISE) {
        len = 8;                                     /* high notes: 8-sample cycle */
        rate = hz * 8u;
        w = waves[wave] + 0;                         /* first 8 bytes approximate the cycle */
    }
    paula_start(v, w, len, w, len, period_for(rate), vol, ms);
}

/* PCM in Paula's format: signed 8-bit at an even chip RAM address. Other
 * formats, odd addresses and samples in fast RAM are converted (copied) once
 * into a chip RAM pool. */
static const int8_t *as_paula(const uint8_t *data, uint32_t len, uint8_t fmt) {
    uint32_t i, n;
    int8_t *d;
    if (fmt == 1 && !((uint32_t)data & 1u) && IN_CHIP(data)) return (const int8_t *)data;
    for (i = 0; i < 16; ++i)
        if (conv[i].src == data && conv[i].len == len && conv[i].fmt == fmt) return conv[i].dst;
    n = (len + 1u) & ~1u;
    if (pool_used + n > POOL) pool_used = 0;         /* reuse the pool from the start */
    if (n > POOL) n = POOL;
    d = pool + pool_used;
    for (i = 0; i < n && i < len; ++i)
        d[i] = fmt == 2 ? (int8_t)data[2 * i + 1] : fmt == 1 ? (int8_t)data[i]
                                                            : (int8_t)(data[i] ^ 0x80u);
    if (len & 1u) d[len] = 0;
    conv[conv_next].src = data;
    conv[conv_next].len = len;
    conv[conv_next].fmt = fmt;
    conv[conv_next].dst = d;
    conv_next = (uint8_t)((conv_next + 1u) & 15u);
    pool_used += n;
    return d;
}

void rt_voice_pcm(uint8_t v, const uint8_t *data, uint32_t len, uint32_t loop_start,
                  uint32_t loop_len, uint32_t rate, uint8_t vol, int8_t pan, uint8_t fmt) {
    const int8_t *d;
    (void)pan;
    if (v >= 4 || !data || !len || !rate) return;
    d = as_paula(data, len, fmt);
    if (len > POOL && d >= pool && d < pool + POOL) len = POOL;
    paula_start(v, d, len, loop_len ? d + loop_start : 0, loop_len, period_for(rate), vol,
                loop_len ? 0 : (len * 1000u) / rate + 1u);
}

void rt_voice_volume(uint8_t v, uint8_t vol) {
    if (v < 4) REG16(AUD0 + v * 0x10 + 8) = vol > 64 ? 64 : vol;
}

void rt_voice_rate(uint8_t v, uint32_t hz) {
    if (v < 4) REG16(AUD0 + v * 0x10 + 6) = period_for(hz);
}

void rt_voice_off(uint8_t v) {
    if (v >= 4) return;
    snd_frames[v] = 0;
    REG16(DMACON) = (uint16_t)(1u << v);
}

int rt_voice_busy(uint8_t v) { return v < 4 && (REG16(DMACONR) & (1u << v)) != 0; }

/* ---- Saves: RAM for the session ---- */

#define SLOTS 10
const uint16_t rt_store_max = 4096u + 16u;
const uint8_t rt_store_persistent = 0;
static uint8_t store[SLOTS][4096u + 16u];
static int32_t store_len[SLOTS] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};

int32_t rt_store_read(uint8_t slot, uint16_t offset, uint8_t *buf, uint16_t cap) {
    int32_t n, i;
    if (slot >= SLOTS || store_len[slot] < 0) return -1;
    n = store_len[slot];
    for (i = 0; i < cap && offset + i < n; ++i) buf[i] = store[slot][offset + i];
    return n;
}

int rt_store_write(uint8_t slot, const uint8_t *head, uint16_t hlen, const uint8_t *data,
                   uint16_t len) {
    uint32_t i;
    if (slot >= SLOTS || (uint32_t)hlen + len > rt_store_max) return -1;
    for (i = 0; i < hlen; ++i) store[slot][i] = head[i];
    for (i = 0; i < len; ++i) store[slot][hlen + i] = data[i];
    store_len[slot] = (int32_t)hlen + len;
    return 0;
}

int rt_store_delete(uint8_t slot) {
    if (slot >= SLOTS) return -1;
    store_len[slot] = -1;
    return 0;
}

/* ---- Debug text: a RAM ring and the serial port (9600 baud) ---- */

char rt_debug_ring[256];
uint8_t rt_debug_head;

void rt_debug_putc(char c) {
    uint32_t spin = 20000;
    rt_debug_ring[rt_debug_head++] = c;
    while (!(REG16(SERDATR) & 0x2000) && --spin) {
    }
    REG16(SERDAT) = (uint16_t)(0x100u | (uint8_t)c);
}

/* ---- Bus and address errors (68000) ---- */

extern void rt_bus_error(void);
extern void rt_address_error(void);
extern void _start(void);

static void put_hex(uint32_t v) {
    int i;
    for (i = 28; i >= 0; i -= 4) rt_debug_putc("0123456789abcdef"[(v >> i) & 15u]);
}

static void put_str(const char *s) {
    while (*s) rt_debug_putc(*s++);
}

/* Called by crt0.s with the vector (2 bus, 3 address), the access address
 * and the PC. Reports "@fault V ADDR PC OFFSET" (OFFSET: the PC in the
 * linked image, for addr2line or nm), shows a red screen and stops: a 68000
 * cannot read a word or a long at an odd address, which a 68020 allows. */
void rt_fault(uint32_t vec, uint32_t addr, uint32_t pc) {
    put_str(vec == 3 ? "@fault address " : "@fault bus ");
    put_hex(addr);
    rt_debug_putc(' ');
    put_hex(pc);
    rt_debug_putc(' ');
    put_hex(pc - (uint32_t)_start);
    rt_debug_putc('\n');
    REG16(INTENA) = 0x7fff;
    REG16(DMACON) = 0x7fff;
    for (;;) REG16(COLOR00) = 0x0f00;
}

/* ---- Start-up and exit ---- */

static uint16_t os_intena, os_dmacon, os_adkcon;
static void *os_vectors[8];
static void *os_fault_vectors[2];
static uint8_t fault_vectors_set;

void rt_hw_init(void) {
    int i;
    void **vectors = (void **)rt_vbr;
    uint32_t seed = 0x1234567u;
    screens = (uint8_t (*)[BUF_BYTES])rt_chip_keep;
    copper = (uint16_t *)(rt_chip_keep + CHIP_COPPER);
    waves = (int8_t (*)[32])(rt_chip_keep + CHIP_WAVES);
    noise = (int8_t *)(rt_chip_keep + CHIP_NOISE);
    silence = (int8_t *)(rt_chip_keep + CHIP_SILENCE);
    pool = (int8_t *)(rt_chip_keep + CHIP_POOL);
    pal_system = *((volatile uint8_t *)rt_sysbase + 530) != 60;   /* VBlankFrequency */

    os_intena = REG16(INTENAR);
    os_dmacon = REG16(DMACONR);
    os_adkcon = REG16(ADKCONR);
    REG16(INTENA) = 0x7fff;
    REG16(INTREQ) = 0x7fff;
    REG16(INTREQ) = 0x7fff;
    REG16(DMACON) = 0x7fff;
    for (i = 0; i < 7; ++i) {
        os_vectors[i] = vectors[25 + i];
        vectors[25 + i] = (void *)rt_ignore_int;   /* levels 1-7 */
    }
    vectors[26] = (void *)rt_level2;
    vectors[27] = (void *)rt_level3;
    if (!(*((volatile uint8_t *)rt_sysbase + 297) & 1u)) {   /* AttnFlags: a 68000 */
        os_fault_vectors[0] = vectors[2];
        os_fault_vectors[1] = vectors[3];
        vectors[2] = (void *)rt_bus_error;
        vectors[3] = (void *)rt_address_error;
        fault_vectors_set = 1;
    }

    for (i = 0; i < 256; ++i) hwmap[i] = 0xff;
    hw_used = 0;
    hw_for(0);                         /* black is colour 0 (border) */
    for (i = 0; i < 32; ++i) {
        waves[RT_WAVE_PULSE][i] = (int8_t)(i < 16 ? 100 : -100);
        waves[RT_WAVE_TRIANGLE][i] = (int8_t)(i < 16 ? -120 + i * 15 : 120 - (i - 16) * 15);
        waves[RT_WAVE_SAW][i] = (int8_t)(-124 + i * 8);
    }
    for (i = 0; i < 256; ++i) {
        seed = seed * 1103515245u + 12345u;
        noise[i] = (int8_t)(seed >> 16);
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
    REG16(ADKCON) = 0x00ff;            /* no audio modulation */
    REG16(SERPER) = pal_system ? 368 : 371;   /* 9600 baud */
    for (i = 0; i < 4; ++i) REG16(AUD0 + i * 0x10 + 8) = 0;

    front = 0;
    back = 0;                          /* single-buffered at start */
    bp = screens[0];
    colors_dirty = 1;
    (void)CIAA_ICR;
    CIAA_ICR = 0x88;                   /* serial port (keyboard) interrupt on */
    CIAA_CRA &= (uint8_t)~0x40;        /* serial port as input */
    REG16(DMACON) = 0x8000 | 0x0200 | 0x0100 | 0x0040;   /* DMA, bitplanes, blitter */
    REG16(INTENA) = 0xc028;            /* master + VERTB + PORTS */
    __asm__ volatile("move.w #0x2000,%%sr" ::: "memory");
}

static void exit_to_os(void) {
    int i;
    void **vectors = (void **)rt_vbr;
    __asm__ volatile("move.w #0x2700,%%sr" ::: "memory");
    blit_wait();
    REG16(INTENA) = 0x7fff;
    REG16(DMACON) = 0x7fff;
    REG16(INTREQ) = 0x7fff;
    for (i = 0; i < 7; ++i) vectors[25 + i] = os_vectors[i];
    if (fault_vectors_set) {
        vectors[2] = os_fault_vectors[0];
        vectors[3] = os_fault_vectors[1];
    }
    REG16(ADKCON) = 0x7fff;
    REG16(ADKCON) = (uint16_t)(0x8000u | os_adkcon);
    REG16(DMACON) = (uint16_t)(0x8000u | os_dmacon);
    REG16(INTENA) = (uint16_t)(0xc000u | os_intena);
    rt_return_to_os();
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

__attribute__((weak)) int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    for (; n; --n, ++x, ++y)
        if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}

__attribute__((weak)) int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (uint8_t)*a - (uint8_t)*b;
}
