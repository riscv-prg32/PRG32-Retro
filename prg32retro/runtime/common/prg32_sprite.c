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

/* Tagged pointers (PRG32_SPRITE_INDEXED / _BITPLANES in prg32.h) live in
 * prg32_sprite_compact.c, which sets these when the game makes its first
 * one. A game that never does links neither the table nor the decoder of
 * compact assets (on the C64 that is about 2 KB). Before then the range is
 * empty and nothing is tagged. */
const uint8_t *rt_tag_lo, *rt_tag_hi;
const prg32_indexed_sprite_t *const *rt_tag_assets;
void (*rt_tag_draw)(int x, int y, const uint16_t *tag, uint32_t frame, uint16_t key);

#define tagged(p) ((const uint8_t *)(p) >= rt_tag_lo && (const uint8_t *)(p) < rt_tag_hi)
#define asset_of(p) (rt_tag_assets[(const uint8_t *)(p) - rt_tag_lo])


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
        rt_tag_draw(x, y, frames, frame, transparent);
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
