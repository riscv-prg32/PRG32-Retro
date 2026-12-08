/*
 * Sprites and animation for PRG32-retro, after components/prg32/prg32_sprite.c
 * of the PRG32 firmware (MIT, Copyright (c) 2026 Raffaele Montella).
 *
 * The RGB565 16x16 and 24x24 calls skip pixels equal to PRG32_COLOR_WHITE, as
 * the firmware does. Sprites whose size suits the target's cached converter
 * (multiples of 8, at most 24) go to rt_sprite_rgb; every other sprite is
 * drawn as horizontal runs of one palette index through the rectangle
 * primitive, which is exact on the Amiga and follows the cell colour rules on
 * the C64.
 */
#include "rt.h"

static void run_flush(int x0, int x, int y, int idx) {
    if (idx >= 0 && x > x0) prg32_gfx_rect_indexed(x0, y, x - x0, 1, (uint8_t)idx);
}

/* Tagged pointers (PRG32_SPRITE_INDEXED / _BITPLANES in prg32.h): the
 * address of a slot in tag_slot, so the test does not depend on alignment.
 * Slots are reused for the same asset; when all are taken, the oldest is
 * given away again (a game holding more than TAG_SLOTS distinct handles at
 * once would see the oldest one change; docs/limitations.md). */
#define TAG_SLOTS 32
static uint16_t tag_slot[TAG_SLOTS];
static const prg32_indexed_sprite_t *tag_asset[TAG_SLOTS];
static uint8_t tag_planar[TAG_SLOTS];
static uint8_t tag_next;

const uint16_t *prg32retro_sprite_tag(const prg32_indexed_sprite_t *asset, uint8_t is_planar) {
    uint8_t i;
    is_planar = is_planar ? 1 : 0;
    for (i = 0; i < TAG_SLOTS; ++i)
        if (tag_asset[i] == asset && tag_planar[i] == is_planar) return &tag_slot[i];
    i = tag_next;
    tag_next = (uint8_t)((tag_next + 1u) % TAG_SLOTS);
    tag_asset[i] = asset;
    tag_planar[i] = is_planar;
    return &tag_slot[i];
}

static int tag_of(const uint16_t *p) {
    uintptr_t a = (uintptr_t)p, lo = (uintptr_t)tag_slot;
    if (a < lo || a >= lo + sizeof tag_slot) return -1;
    return (int)((a - lo) / sizeof tag_slot[0]);
}
static int tagged(const uint16_t *p) { return tag_of(p) >= 0 && tag_asset[tag_of(p)] != 0; }
static int planar(const uint16_t *p) { return tag_planar[tag_of(p)]; }
static const prg32_indexed_sprite_t *asset_of(const uint16_t *p) { return tag_asset[tag_of(p)]; }

static void draw_compact(int x, int y, const prg32_indexed_sprite_t *s, uint32_t frame,
                         int is_planar, int cmp, uint16_t key);

/* Generic RGB565 frame: one rectangle per run of equal colour. */
static void draw_rgb_runs(int x, int y, int w, int h, const uint16_t *px, uint16_t key) {
    int r, c, run0, cur, idx, py;
    uint16_t col;
    for (r = 0; r < h; ++r) {
        py = y + r;
        if ((unsigned)py >= PRG32_GAME_H) continue;
        cur = -1;
        run0 = 0;
        for (c = 0; c < w; ++c) {
            col = px[(uint32_t)r * (uint32_t)w + (uint32_t)c];
            idx = col == key ? -1 : rt_index_for_rgb565(col);
            if (idx != cur) {
                run_flush(x + run0, x + c, py, cur);
                cur = idx;
                run0 = c;
            }
        }
        run_flush(x + run0, x + w, py, cur);
    }
}

/* @abi emulated */
void prg32_sprite_draw_frame(int x, int y, int w, int h, const uint16_t *frames,
                             uint32_t frame, uint16_t transparent) {
    const uint16_t *px;
    if (tagged(frames)) {
        draw_compact(x, y, asset_of(frames), frame, planar(frames), 1, transparent);
        return;
    }
    if (!frames || w <= 0 || h <= 0) return;
    if (x >= PRG32_GAME_W || y >= PRG32_GAME_H || x + w <= 0 || y + h <= 0) return;
    px = frames + frame * (uint32_t)w * (uint32_t)h;
    if ((w & 7) == 0 && (h & 7) == 0 && w <= 24 && h <= 24)
        rt_sprite_rgb(x, y, w, h, px, transparent);
    else
        draw_rgb_runs(x, y, w, h, px, transparent);
}

/* @abi native */
void prg32_sprite_draw_16x16(int x, int y, const uint16_t *rgb565) {
    if (rgb565) prg32_sprite_draw_frame(x, y, 16, 16, rgb565, 0, PRG32_COLOR_WHITE);
}

/* @abi native */
void prg32_sprite_draw_24x24(int x, int y, const uint16_t *rgb565) {
    if (rgb565) prg32_sprite_draw_frame(x, y, 24, 24, rgb565, 0, PRG32_COLOR_WHITE);
}

/* @abi emulated */
void prg32_sprite_anim_init(prg32_anim_sprite_t *s, const uint16_t *frames, uint16_t width,
                            uint16_t height, uint16_t frame_count, uint16_t frame_ms,
                            uint16_t transparent) {
    if (!s) return;
    s->frames = frames;
    if (tagged(frames)) {
        const prg32_indexed_sprite_t *a = asset_of(frames);
        width = a->width;
        height = a->height;
        frame_count = a->frame_count;
    }
    s->width = width;
    s->height = height;
    s->frame_count = frame_count;
    s->frame_ms = frame_ms;
    s->frame = 0;
    s->last_ms = 0;
    s->transparent = transparent;
}

/* @abi emulated */
void prg32_sprite_anim_update(prg32_anim_sprite_t *s, uint32_t now_ms) {
    uint32_t steps;
    if (!s || s->frame_count == 0 || s->frame_ms == 0) return;
    if (s->last_ms == 0) {
        s->last_ms = now_ms;
        return;
    }
    steps = (now_ms - s->last_ms) / s->frame_ms;
    if (!steps) return;
    s->frame = (s->frame + steps) % s->frame_count;
    s->last_ms += steps * s->frame_ms;
}

/* @abi emulated */
void prg32_sprite_anim_draw(const prg32_anim_sprite_t *s, int x, int y) {
    if (s) prg32_sprite_draw_frame(x, y, s->width, s->height, s->frames, s->frame, s->transparent);
}

static int compact_valid(const prg32_indexed_sprite_t *s, uint32_t frame, int is_planar) {
    uint8_t b;
    if (!s || !s->pixels || !s->palette || !s->width || !s->height ||
        frame >= s->frame_count || !s->palette_count || s->palette_count > 256)
        return 0;
    b = s->bits_per_pixel;
    if (b == 0 || b > 8 || s->palette_count > (1u << b)) return 0;
    if (!is_planar && b != 1 && b != 2 && b != 4 && b != 8) return 0;
    return s->transparent_index >= -1 && s->transparent_index < (int16_t)s->palette_count;
}

static void draw_compact(int x, int y, const prg32_indexed_sprite_t *s, uint32_t frame,
                         int is_planar, int cmp, uint16_t key) {
    uint32_t w, h, row_bytes, plane_bytes, frame_bytes, pos, bit;
    const uint8_t *data;
    uint8_t map[256];
    uint8_t skip[256 / 8];
    uint16_t i;
    int r, c, run0, cur, idx, py;
    uint8_t v, p, b;
    if (!compact_valid(s, frame, is_planar)) return;
    w = s->width;
    h = s->height;
    b = s->bits_per_pixel;
    if (x >= PRG32_GAME_W || y >= PRG32_GAME_H || x + (int32_t)w <= 0 || y + (int32_t)h <= 0)
        return;
    row_bytes = (w + 7u) / 8u;
    plane_bytes = row_bytes * h;
    frame_bytes = is_planar ? plane_bytes * b : (w * h * b + 7u) / 8u;
    data = s->pixels + frame * frame_bytes;
    for (i = 0; i < 32; ++i) skip[i] = 0;
    for (i = 0; i < s->palette_count; ++i) {
        map[i] = rt_index_for_rgb565(s->palette[i]);
        if ((s->transparent_index >= 0 && i == (uint16_t)s->transparent_index) ||
            (cmp && s->palette[i] == key))
            skip[i >> 3] |= (uint8_t)(1u << (i & 7));
    }
    for (r = 0; r < (int)h; ++r) {
        py = y + r;
        if ((unsigned)py >= PRG32_GAME_H) continue;
        cur = -1;
        run0 = 0;
        for (c = 0; c < (int)w; ++c) {
            if (is_planar) {
                uint32_t byte = (uint32_t)r * row_bytes + (uint32_t)c / 8u;
                uint8_t mask = (uint8_t)(0x80u >> (c & 7));
                v = 0;
                for (p = 0; p < b; ++p)
                    if (data[(uint32_t)p * plane_bytes + byte] & mask) v |= (uint8_t)(1u << p);
            } else {
                pos = (uint32_t)r * w + (uint32_t)c;
                if (b == 8) {
                    v = data[pos];
                } else {
                    bit = pos * b;
                    v = (uint8_t)((data[bit >> 3] >> (8u - b - (bit & 7u))) & ((1u << b) - 1u));
                }
            }
            idx = (v >= s->palette_count || (skip[v >> 3] & (1u << (v & 7)))) ? -1 : map[v];
            if (idx != cur) {
                run_flush(x + run0, x + c, py, cur);
                cur = idx;
                run0 = c;
            }
        }
        run_flush(x + run0, x + (int)w, py, cur);
    }
}

/* @abi emulated */
void prg32_sprite_draw_indexed(int x, int y, const prg32_indexed_sprite_t *s, uint32_t frame) {
    draw_compact(x, y, s, frame, 0, 0, 0);
}

/* @abi emulated */
void prg32_sprite_draw_bitplanes(int x, int y, const prg32_indexed_sprite_t *s,
                                 uint32_t frame) {
    draw_compact(x, y, s, frame, 1, 0, 0);
}
