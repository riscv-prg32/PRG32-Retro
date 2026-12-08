/*
 * Compact indexed and bitplane sprites for PRG32-retro, after
 * components/prg32/prg32_sprite.c of the PRG32 firmware (MIT, Copyright (c)
 * 2026 Raffaele Montella), and the table behind PRG32-retro's tagged
 * pointers. A separate module: only games that use compact assets link it.
 */
#include "rt.h"

extern const uint8_t *rt_tag_lo, *rt_tag_hi;
extern const prg32_indexed_sprite_t *const *rt_tag_assets;
extern void (*rt_tag_draw)(int x, int y, const uint16_t *tag, uint32_t frame, uint16_t key);

static void run_flush(int x0, int x, int y, int idx) {
    if (idx >= 0 && x > x0) prg32_gfx_rect_indexed(x0, y, x - x0, 1, (uint8_t)idx);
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

/* Tagged pointers (PRG32_SPRITE_INDEXED / _BITPLANES in prg32.h): the
 * address of a byte in tag_slot, so the test is a range check that does not
 * depend on alignment. The byte holds the planar flag. Slots are reused for
 * the same asset; when all are taken, the oldest is given away again (a game
 * holding more than TAG_SLOTS distinct handles at once would see the oldest
 * one change; docs/limitations.md). */
#ifdef __CC65__
#define TAG_SLOTS 16
#else
#define TAG_SLOTS 32
#endif
static uint8_t tag_slot[TAG_SLOTS];
static const prg32_indexed_sprite_t *tag_asset[TAG_SLOTS];
static uint8_t tag_next;

static void draw_tagged(int x, int y, const uint16_t *tag, uint32_t frame, uint16_t key) {
    const uint8_t *b = (const uint8_t *)tag;
    draw_compact(x, y, tag_asset[b - tag_slot], frame, *b, 1, key);
}

const uint16_t *prg32retro_sprite_tag(const prg32_indexed_sprite_t *asset, uint8_t is_planar) {
    uint8_t i;
    rt_tag_lo = tag_slot;
    rt_tag_hi = tag_slot + TAG_SLOTS;
    rt_tag_assets = tag_asset;
    rt_tag_draw = draw_tagged;
    for (i = 0; i < TAG_SLOTS; ++i)
        if (tag_asset[i] == asset && tag_slot[i] == is_planar) goto found;
    i = tag_next;
    tag_next = (uint8_t)((i + 1) & (TAG_SLOTS - 1));
    tag_asset[i] = asset;
    tag_slot[i] = is_planar;
found:
    return (const uint16_t *)&tag_slot[i];
}
