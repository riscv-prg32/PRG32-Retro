/*
 * Host reference target of PRG32-retro: the shared runtime on a plain C
 * host, with no machine in the way. It is the oracle of the evaluation:
 * the same cartridge built for the host and run with the same input trace
 * gives the frames, the audio events and the debug text the C64 and Amiga
 * builds are compared with.
 *
 * Deterministic: the clock is simulated (1 ms per rt_idle call, so a frame
 * is exactly 33 ms), input comes from a trace file, nothing reads the wall
 * clock. Environment:
 *   PRG32_HOST_OUT     output directory (default "host-out")
 *   PRG32_HOST_FRAMES  frames to run before exiting (default 300)
 *   PRG32_HOST_DUMP    comma list of frame numbers to save as PPM, or "all"
 *   PRG32_HOST_INPUT   input trace: lines "FRAME MASK [PLAYER]" (hex mask,
 *                      held from FRAME on) or "FRAME key CODE"
 * Output: frames.txt (frame number and CRC-32 of the indexed frame plus
 * palette), frame_NNNNN.ppm, audio.log, debug.log, store/slotN.bin.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir_p(d) _mkdir(d)
#else
#define mkdir_p(d) mkdir(d, 0777)
#endif
#include "rt.h"

static uint8_t fb[PRG32_GAME_H][PRG32_GAME_W];
static uint32_t ms;
static uint32_t frames_max = 300;
static char out_dir[512] = "host-out";
static FILE *frames_txt, *audio_log, *debug_log;
static const char *dump;

/* ---- input trace ---- */
typedef struct {
    uint32_t frame;
    uint8_t kind, player;   /* kind 0: mask, 1: key */
    uint32_t value;
} ev_t;
static ev_t *events;
static size_t n_events, next_event;
static uint32_t held[2];
static uint16_t keyq[64];
static uint8_t key_head, key_tail;

static void path(char *buf, size_t n, const char *name) {
    snprintf(buf, n, "%s/%s", out_dir, name);
}

static void load_trace(const char *file) {
    FILE *f = fopen(file, "r");
    char line[128];
    size_t cap = 0;
    if (!f) {
        fprintf(stderr, "prg32-host: cannot read input trace %s\n", file);
        exit(2);
    }
    while (fgets(line, sizeof line, f)) {
        ev_t e;
        char word[16];
        unsigned long fr, v;
        unsigned pl = 0;
        memset(&e, 0, sizeof e);
        if (line[0] == '#' || sscanf(line, "%lu %15s", &fr, word) != 2) continue;
        e.frame = (uint32_t)fr;
        if (!strcmp(word, "key")) {
            if (sscanf(line, "%lu key %lu", &fr, &v) != 2) continue;
            e.kind = 1;
            e.value = (uint32_t)v;
        } else {
            if (sscanf(line, "%lu %lx %u", &fr, &v, &pl) < 2) continue;
            e.value = (uint32_t)v;
            e.player = (uint8_t)(pl & 1u);
        }
        if (n_events == cap) {
            cap = cap ? cap * 2 : 64;
            events = (ev_t *)realloc(events, cap * sizeof *events);
        }
        events[n_events++] = e;
    }
    fclose(f);
}

static void apply_input(void) {
    while (next_event < n_events && events[next_event].frame <= rt_frame_count) {
        ev_t *e = &events[next_event++];
        if (e->kind) {
            keyq[key_tail] = (uint16_t)e->value;
            key_tail = (uint8_t)((key_tail + 1u) & 63u);
        } else {
            held[e->player] = e->value;
        }
    }
}

/* ---- CRC-32 ---- */
static uint32_t crc_table[256];
static void crc_init(void) {
    uint32_t i, j, c;
    for (i = 0; i < 256; ++i) {
        for (c = i, j = 0; j < 8; ++j) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
}
static uint32_t crc32(uint32_t crc, const uint8_t *p, size_t n) {
    crc = ~crc;
    while (n--) crc = crc_table[(crc ^ *p++) & 255u] ^ (crc >> 8);
    return ~crc;
}

/* ---- display ---- */

void rt_hw_init(void) {
    const char *s;
    char p[600];
    crc_init();
    if ((s = getenv("PRG32_HOST_OUT")) && *s) snprintf(out_dir, sizeof out_dir, "%s", s);
    if ((s = getenv("PRG32_HOST_FRAMES")) && *s) frames_max = (uint32_t)strtoul(s, 0, 10);
    dump = getenv("PRG32_HOST_DUMP");
    if ((s = getenv("PRG32_HOST_INPUT")) && *s) load_trace(s);
    mkdir_p(out_dir);
    path(p, sizeof p, "store");
    mkdir_p(p);
    path(p, sizeof p, "frames.txt");
    frames_txt = fopen(p, "w");
    path(p, sizeof p, "audio.log");
    audio_log = fopen(p, "w");
    path(p, sizeof p, "debug.log");
    debug_log = fopen(p, "w");
    if (!frames_txt || !audio_log || !debug_log) {
        fprintf(stderr, "prg32-host: cannot write to %s\n", out_dir);
        exit(2);
    }
    apply_input();
}

void rt_clear(uint8_t idx) { memset(fb, idx, sizeof fb); }

void rt_rect(int x, int y, int w, int h, uint8_t idx) {
    int j;
    for (j = 0; j < h; ++j) memset(&fb[y + j][x], idx, (size_t)w);
}

void rt_glyph(int x, int y, const uint8_t *rows, uint8_t fg, uint8_t bg) {
    int i, j;
    for (j = 0; j < 8; ++j)
        for (i = 0; i < 8; ++i) fb[y + j][x + i] = (rows[j] & (0x80u >> i)) ? fg : bg;
}

void rt_sprite_rgb(int x, int y, int w, int h, const uint16_t *px, uint16_t key) {
    int i, j;
    for (j = 0; j < h; ++j)
        for (i = 0; i < w; ++i) {
            uint16_t c = px[j * w + i];
            int xx = x + i, yy = y + j;
            if (c == key || xx < 0 || yy < 0 || xx >= PRG32_GAME_W || yy >= PRG32_GAME_H) continue;
            fb[yy][xx] = rt_index_for_rgb565(c);
        }
}

void rt_palette_changed(uint8_t idx) { (void)idx; }

uint16_t rt_read_rgb565(int x, int y) { return rt_palette[fb[y][x]]; }

static int wanted(uint32_t frame) {
    char key[16];
    size_t n;
    const char *p;
    if (!dump || !*dump) return 0;
    if (!strcmp(dump, "all")) return 1;
    n = (size_t)snprintf(key, sizeof key, "%lu", (unsigned long)frame);
    for (p = dump; (p = strstr(p, key)) != 0; p += n)
        if ((p == dump || p[-1] == ',') && (p[n] == 0 || p[n] == ',')) return 1;
    return 0;
}

static void write_ppm(uint32_t frame) {
    char name[64], p[600];
    FILE *f;
    int x, y;
    snprintf(name, sizeof name, "frame_%05lu.ppm", (unsigned long)frame);
    path(p, sizeof p, name);
    if (!(f = fopen(p, "wb"))) return;
    fprintf(f, "P6\n%d %d\n255\n", PRG32_GAME_W, PRG32_GAME_H);
    for (y = 0; y < PRG32_GAME_H; ++y)
        for (x = 0; x < PRG32_GAME_W; ++x) {
            uint16_t c = rt_palette[fb[y][x]];
            uint8_t rgb[3];
            rgb[0] = (uint8_t)(((c >> 11) & 31u) * 255u / 31u);
            rgb[1] = (uint8_t)(((c >> 5) & 63u) * 255u / 63u);
            rgb[2] = (uint8_t)((c & 31u) * 255u / 31u);
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

void rt_present(void) {
    uint32_t crc = crc32(0, &fb[0][0], sizeof fb);
    uint8_t pal[512];
    int i;
    for (i = 0; i < 256; ++i) {
        pal[2 * i] = (uint8_t)rt_palette[i];
        pal[2 * i + 1] = (uint8_t)(rt_palette[i] >> 8);
    }
    crc = crc32(crc, pal, sizeof pal);
    fprintf(frames_txt, "%lu %08lx\n", (unsigned long)rt_frame_count, (unsigned long)crc);
    if (wanted(rt_frame_count)) write_ppm(rt_frame_count);
    if (rt_frame_count + 1u >= frames_max) {
        fflush(0);
        exit(0);
    }
    /* rt_frame_count is incremented after this returns: input of frame n+1. */
    {
        uint32_t f = rt_frame_count;
        rt_frame_count = f + 1u;
        apply_input();
        rt_frame_count = f;
    }
}

/* ---- input ---- */

uint32_t rt_input(uint8_t player) { return player < 2 ? held[player] : 0; }

uint16_t rt_key(void) {
    uint16_t k;
    if (key_head == key_tail) return 0;
    k = keyq[key_head];
    key_head = (uint8_t)((key_head + 1u) & 63u);
    return k;
}

int rt_mouse(int16_t *dx, int16_t *dy, uint8_t *buttons) {
    *dx = *dy = 0;
    *buttons = 0;
    return 0;
}

/* ---- time ---- */

/* @abi native: the simulated millisecond clock */
uint32_t prg32_ticks_ms(void) { return ms; }
uint32_t rt_micros(void) { return ms * 1000u; }
void rt_idle(void) { ++ms; }

/* ---- sound: logged ---- */

const uint8_t rt_voice_count = 8;
static const char *wave_name[4] = {"pulse", "triangle", "saw", "noise"};

void rt_voice_tone(uint8_t v, uint32_t hz, uint8_t wave, uint8_t vol, int8_t pan, uint32_t len) {
    fprintf(audio_log, "%lu tone %u %lu %s %u %d %lu\n", (unsigned long)ms, v, (unsigned long)hz,
            wave_name[wave & 3u], vol, pan, (unsigned long)len);
}

void rt_voice_pcm(uint8_t v, const uint8_t *data, uint32_t len, uint32_t loop_start,
                  uint32_t loop_len, uint32_t rate, uint8_t vol, int8_t pan, uint8_t fmt) {
    fprintf(audio_log, "%lu pcm %u len=%lu loop=%lu+%lu rate=%lu vol=%u pan=%d fmt=%u crc=%08lx\n",
            (unsigned long)ms, v, (unsigned long)len, (unsigned long)loop_start,
            (unsigned long)loop_len, (unsigned long)rate, vol, pan, fmt,
            (unsigned long)crc32(0, data, len * (fmt == 2 ? 2u : 1u)));
}

void rt_voice_volume(uint8_t v, uint8_t vol) {
    fprintf(audio_log, "%lu volume %u %u\n", (unsigned long)ms, v, vol);
}

void rt_voice_rate(uint8_t v, uint32_t hz) {
    fprintf(audio_log, "%lu rate %u %lu\n", (unsigned long)ms, v, (unsigned long)hz);
}

void rt_voice_off(uint8_t v) { fprintf(audio_log, "%lu off %u\n", (unsigned long)ms, v); }

int rt_voice_busy(uint8_t v) {
    (void)v;
    return 0;
}

/* ---- store: one file per slot ---- */

const uint16_t rt_store_max = 16384u + 16u;
const uint8_t rt_store_persistent = 1;

static void slot_path(char *buf, size_t n, uint8_t slot) {
    char name[32];
    snprintf(name, sizeof name, "store/slot%u.bin", slot);
    path(buf, n, name);
}

int32_t rt_store_read(uint8_t slot, uint16_t offset, uint8_t *buf, uint16_t cap) {
    char p[600];
    FILE *f;
    long size;
    slot_path(p, sizeof p, slot);
    if (!(f = fopen(p, "rb"))) return -1;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    if (offset < size) {
        fseek(f, offset, SEEK_SET);
        if (fread(buf, 1, cap, f) == 0 && cap) {
            /* short read: the caller compares lengths */
        }
    }
    fclose(f);
    return (int32_t)size;
}

int rt_store_write(uint8_t slot, const uint8_t *head, uint16_t hlen, const uint8_t *data,
                   uint16_t len) {
    char p[600];
    FILE *f;
    if ((uint32_t)hlen + len > rt_store_max) return -1;
    slot_path(p, sizeof p, slot);
    if (!(f = fopen(p, "wb"))) return -1;
    if ((hlen && fwrite(head, 1, hlen, f) != hlen) || (len && fwrite(data, 1, len, f) != len)) {
        fclose(f);
        return -1;
    }
    return fclose(f) ? -1 : 0;
}

int rt_store_delete(uint8_t slot) {
    char p[600];
    slot_path(p, sizeof p, slot);
    return remove(p) ? -1 : 0;
}

/* ---- debug ---- */

void rt_debug_putc(char c) {
    fputc(c, debug_log);
    fputc(c, stdout);
}
