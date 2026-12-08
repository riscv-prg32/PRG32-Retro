/*
 * Tiles, scrolling playfields and platform collision helpers for PRG32-retro.
 *
 * A statement-level port of components/prg32/prg32_tile.c and
 * prg32_platform.c of the PRG32 firmware (MIT, Copyright (c) 2026 Raffaele
 * Montella) to C89 for cc65, with three changes that keep the observable
 * behaviour: tile colours are kept as palette indices (the firmware maps the
 * RGB565 value to the same index at draw time); tables are static, so on the
 * C64 they cost RAM only when a cartridge links this module (the runtime is a
 * library); and a tile whose cell is aligned with the 8x8 grid is drawn with
 * the target's glyph primitive, which is one cell of the C64 bitmap.
 */
#include <stddef.h>
#include <string.h>
#include "rt.h"

/* Brief 6.2: the actor layout is part of the ABI (assembly and the .prg32
 * recompiler use the offsets). A wrong offset on any compiler stops the build.
 * cc65 does not take offsetof in a constant expression; it never pads a
 * structure either, and the offsets are the packed ones, so it needs no check. */
#ifndef __CC65__
#define ACTOR_AT(f, off) typedef char actor_##f##_offset[offsetof(prg32_platform_actor_t, f) == (off) ? 1 : -1]
ACTOR_AT(x, PRG32_PLATFORM_ACTOR_X_OFFSET);
ACTOR_AT(y, PRG32_PLATFORM_ACTOR_Y_OFFSET);
ACTOR_AT(vx, PRG32_PLATFORM_ACTOR_VX_OFFSET);
ACTOR_AT(vy, PRG32_PLATFORM_ACTOR_VY_OFFSET);
ACTOR_AT(w, PRG32_PLATFORM_ACTOR_W_OFFSET);
ACTOR_AT(h, PRG32_PLATFORM_ACTOR_H_OFFSET);
ACTOR_AT(state, PRG32_PLATFORM_ACTOR_STATE_OFFSET);
ACTOR_AT(layer, PRG32_PLATFORM_ACTOR_LAYER_OFFSET);
#endif

typedef struct {
    uint8_t bits[8];
    uint8_t fg;
    uint8_t bg;
} tile_t;

static tile_t tiles[256];
static uint8_t tmap[PRG32_TILE_ROWS][PRG32_TILE_COLS];
static uint8_t tdirty[PRG32_TILE_ROWS][PRG32_TILE_COLS];
static uint8_t pf[PRG32_PLAYFIELD_LAYERS][PRG32_PLAYFIELD_ROWS][PRG32_PLAYFIELD_COLS];
static int32_t scroll_x[PRG32_PLAYFIELD_LAYERS];
static int32_t scroll_y[PRG32_PLAYFIELD_LAYERS];
static int32_t par_x[PRG32_PLAYFIELD_LAYERS] = {PRG32_PARALLAX_1X, PRG32_PARALLAX_1X};
static int32_t par_y[PRG32_PLAYFIELD_LAYERS] = {PRG32_PARALLAX_1X, PRG32_PARALLAX_1X};
static int32_t cam_x, cam_y;
static uint8_t tile_flags[256];

static int32_t floor_div8(int32_t v) {
    return v >= 0 ? v / 8 : -((-v + 7) / 8);
}

static int wrap(int32_t v, int limit) {
    int32_t w = v % limit;
    if (w < 0) w += limit;
    return (int)w;
}

static void draw_tile(uint8_t id, int x, int y, int transparent_zero) {
    const tile_t *t;
    int row, col, start;
    uint8_t bits;
    if (transparent_zero && id == 0) return;
    t = &tiles[id];
    if (t->fg != t->bg && x >= 0 && y >= 0 && x <= PRG32_GAME_W - 8 &&
        y <= PRG32_GAME_H - 8) {
        rt_glyph(x, y, t->bits, t->fg, t->bg);
        return;
    }
    prg32_gfx_rect_indexed(x, y, 8, 8, t->bg);
    if (t->fg == t->bg) return;
    for (row = 0; row < 8; ++row) {
        if ((unsigned)(y + row) >= PRG32_GAME_H) continue;
        bits = t->bits[row];
        col = 0;
        while (col < 8) {
            while (col < 8 && !(bits & (0x80u >> col))) ++col;
            start = col;
            while (col < 8 && (bits & (0x80u >> col))) ++col;
            if (col > start) prg32_gfx_rect_indexed(x + start, y + row, col - start, 1, t->fg);
        }
    }
}

/* @abi emulated */
void prg32_tile_clear(uint16_t color) {
    uint8_t i = rt_index_for_rgb565(color);
    memset(tmap, 0, sizeof tmap);
    memset(tdirty, 1, sizeof tdirty);
    memset(tiles[0].bits, 0, 8);
    tiles[0].fg = i;
    tiles[0].bg = i;
}

/* @abi emulated */
void prg32_tile_define(uint8_t id, const uint8_t *bitmap8x8, uint16_t fg, uint16_t bg) {
    unsigned char tx, ty;
    if (bitmap8x8) memcpy(tiles[id].bits, bitmap8x8, 8);
    else memset(tiles[id].bits, 0, 8);
    tiles[id].fg = rt_index_for_rgb565(fg);
    tiles[id].bg = rt_index_for_rgb565(bg);
    for (ty = 0; ty < PRG32_TILE_ROWS; ++ty)
        for (tx = 0; tx < PRG32_TILE_COLS; ++tx)
            if (tmap[ty][tx] == id) tdirty[ty][tx] = 1;
}

/* @abi emulated */
void prg32_tile_put(uint8_t tx, uint8_t ty, uint8_t id) {
    if (tx >= PRG32_TILE_COLS || ty >= PRG32_TILE_ROWS || tmap[ty][tx] == id) return;
    tmap[ty][tx] = id;
    tdirty[ty][tx] = 1;
}

/* @abi emulated */
void prg32_tile_present(void) {
    unsigned char tx, ty;
    for (ty = 0; ty < PRG32_TILE_ROWS; ++ty)
        for (tx = 0; tx < PRG32_TILE_COLS; ++tx)
            if (tdirty[ty][tx]) {
                tdirty[ty][tx] = 0;
                draw_tile(tmap[ty][tx], tx * 8, ty * 8, 0);
            }
    prg32_gfx_present();
}

/* @abi emulated */
void prg32_playfield_clear(uint8_t layer, uint8_t tile_id) {
    if (layer >= PRG32_PLAYFIELD_LAYERS) return;
    memset(pf[layer], tile_id, sizeof pf[layer]);
    scroll_x[layer] = scroll_y[layer] = 0;
    par_x[layer] = par_y[layer] = PRG32_PARALLAX_1X;
}

/* @abi emulated */
void prg32_playfield_put(uint8_t layer, uint8_t tx, uint8_t ty, uint8_t id) {
    if (layer >= PRG32_PLAYFIELD_LAYERS || tx >= PRG32_PLAYFIELD_COLS ||
        ty >= PRG32_PLAYFIELD_ROWS) return;
    pf[layer][ty][tx] = id;
}

/* @abi emulated */
uint8_t prg32_playfield_get(uint8_t layer, uint8_t tx, uint8_t ty) {
    if (layer >= PRG32_PLAYFIELD_LAYERS || tx >= PRG32_PLAYFIELD_COLS ||
        ty >= PRG32_PLAYFIELD_ROWS) return 0;
    return pf[layer][ty][tx];
}

/* @abi emulated */
void prg32_playfield_scroll(uint8_t layer, int x, int y) {
    if (layer >= PRG32_PLAYFIELD_LAYERS) return;
    scroll_x[layer] = x;
    scroll_y[layer] = y;
}

/* @abi emulated */
void prg32_playfield_scroll_by(uint8_t layer, int dx, int dy) {
    if (layer >= PRG32_PLAYFIELD_LAYERS) return;
    scroll_x[layer] += dx;
    scroll_y[layer] += dy;
}

/* @abi emulated */
void prg32_playfield_parallax(uint8_t layer, int x_q8, int y_q8) {
    if (layer >= PRG32_PLAYFIELD_LAYERS) return;
    par_x[layer] = x_q8;
    par_y[layer] = y_q8;
}

/* @abi emulated */
void prg32_playfield_camera(int x, int y) { cam_x = x; cam_y = y; }
/* @abi emulated */
int prg32_playfield_camera_x(void) { return (int)cam_x; }
/* @abi emulated */
int prg32_playfield_camera_y(void) { return (int)cam_y; }

/* @abi emulated */
void prg32_playfield_draw(uint8_t layer, int transparent_zero) {
    int32_t ox, oy, stx, sty;
    int sx, sy, row, col, offx, offy;
    if (layer >= PRG32_PLAYFIELD_LAYERS) return;
    /* camera * q8 / 256 with the firmware's 64-bit product: |camera| is a
     * playfield coordinate and q8 small, so 32 bits cannot overflow here. */
    ox = scroll_x[layer] + (cam_x * par_x[layer]) / PRG32_PARALLAX_1X;
    oy = scroll_y[layer] + (cam_y * par_y[layer]) / PRG32_PARALLAX_1X;
    stx = floor_div8(ox);
    sty = floor_div8(oy);
    offx = (int)(ox - stx * 8);
    offy = (int)(oy - sty * 8);
    for (sy = -offy, row = 0; sy < PRG32_GAME_H; sy += 8, ++row) {
        int my = wrap(sty + row, PRG32_PLAYFIELD_ROWS);
        for (sx = -offx, col = 0; sx < PRG32_GAME_W; sx += 8, ++col)
            draw_tile(pf[layer][my][wrap(stx + col, PRG32_PLAYFIELD_COLS)], sx, sy,
                      transparent_zero);
    }
}

/* @abi emulated */
void prg32_playfield_draw_dual(void) {
    prg32_playfield_draw(0, 0);
    prg32_playfield_draw(1, 1);
}

/* @abi emulated */
void prg32_playfield_present(void) {
    prg32_playfield_draw_dual();
    prg32_gfx_present();
}

/* ---- Platform helpers (prg32_platform.c) ---- */

static int32_t clampi(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* @abi emulated */
void prg32_platform_tile_flags(uint8_t tile_id, uint8_t flags) { tile_flags[tile_id] = flags; }
/* @abi emulated */
uint8_t prg32_platform_tile_flags_get(uint8_t tile_id) { return tile_flags[tile_id]; }

static uint8_t tile_at(uint8_t layer, int32_t px, int32_t py) {
    int32_t tx, ty;
    if (px < 0 || py < 0) return 0;
    tx = px / 8;
    ty = py / 8;
    if (tx >= PRG32_PLAYFIELD_COLS || ty >= PRG32_PLAYFIELD_ROWS) return 0;
    return prg32_playfield_get(layer, (uint8_t)tx, (uint8_t)ty);
}

/* @abi emulated */
uint8_t prg32_platform_tile_at(uint8_t layer, int pixel_x, int pixel_y) {
    return tile_at(layer, pixel_x, pixel_y);
}

/* @abi emulated */
int prg32_platform_solid_at(uint8_t layer, int pixel_x, int pixel_y) {
    return (tile_flags[tile_at(layer, pixel_x, pixel_y)] & PRG32_TILE_FLAG_SOLID) != 0;
}

/* @abi emulated */
void prg32_platform_actor_init(prg32_platform_actor_t *a, uint8_t layer, int x, int y,
                               int w, int h) {
    if (!a) return;
    memset(a, 0, sizeof *a);
    a->x = x;
    a->y = y;
    a->w = (uint16_t)(w > 0 ? w : 1);
    a->h = (uint16_t)(h > 0 ? h : 1);
    a->layer = layer;
}

static uint8_t flags_at(uint8_t layer, int32_t x, int32_t y) {
    return tile_flags[tile_at(layer, x, y)];
}

static uint8_t overlapping(const prg32_platform_actor_t *a) {
    uint8_t f = 0;
    int32_t x, y, x0 = a->x, y0 = a->y, x1 = a->x + a->w - 1, y1 = a->y + a->h - 1;
    for (y = y0; y <= y1; y += 8) {
        for (x = x0; x <= x1; x += 8) f |= flags_at(a->layer, x, y);
        f |= flags_at(a->layer, x1, y);
    }
    for (x = x0; x <= x1; x += 8) f |= flags_at(a->layer, x, y1);
    f |= flags_at(a->layer, x1, y1);
    return f;
}

static uint16_t state_of(uint8_t f) {
    uint16_t s = 0;
    if (f & PRG32_TILE_FLAG_HAZARD) s |= PRG32_PLATFORM_HAZARD;
    if (f & PRG32_TILE_FLAG_COLLECT) s |= PRG32_PLATFORM_COLLECT;
    return s;
}

static int hits_platform_floor(const prg32_platform_actor_t *a, int32_t prev_y) {
    int32_t old_bottom = prev_y + a->h - 1, new_bottom = a->y + a->h - 1;
    int32_t x, x0 = a->x, x1 = a->x + a->w - 1, tile_y;
    if (new_bottom < old_bottom) return 0;
    tile_y = (new_bottom / 8) * 8;
    if (old_bottom >= tile_y) return 0;
    for (x = x0; x <= x1; x += 8)
        if (flags_at(a->layer, x, new_bottom) & PRG32_TILE_FLAG_PLATFORM) return 1;
    return (flags_at(a->layer, x1, new_bottom) & PRG32_TILE_FLAG_PLATFORM) != 0;
}

/* @abi emulated */
uint16_t prg32_platform_actor_move(prg32_platform_actor_t *a, int dx, int dy) {
    uint16_t state;
    int32_t i, n, step_x, step_y, prev;
    uint8_t f;
    if (!a) return 0;
    state = (uint16_t)(a->state & (PRG32_PLATFORM_HAZARD | PRG32_PLATFORM_COLLECT));
    step_x = dx < 0 ? -1 : 1;
    step_y = dy < 0 ? -1 : 1;
    n = dx < 0 ? -(int32_t)dx : dx;
    for (i = 0; i < n; ++i) {
        a->x += step_x;
        f = overlapping(a);
        state |= state_of(f);
        if (f & PRG32_TILE_FLAG_SOLID) {
            a->x -= step_x;
            a->vx = 0;
            state |= step_x < 0 ? PRG32_PLATFORM_HIT_LEFT : PRG32_PLATFORM_HIT_RIGHT;
            break;
        }
    }
    n = dy < 0 ? -(int32_t)dy : dy;
    for (i = 0; i < n; ++i) {
        prev = a->y;
        a->y += step_y;
        f = overlapping(a);
        state |= state_of(f);
        if ((f & PRG32_TILE_FLAG_SOLID) || (step_y > 0 && hits_platform_floor(a, prev))) {
            a->y -= step_y;
            a->vy = 0;
            state |= step_y < 0 ? PRG32_PLATFORM_HIT_HEAD : PRG32_PLATFORM_ON_GROUND;
            break;
        }
    }
    state |= state_of(overlapping(a));
    a->state = state;
    return state;
}

/* @abi emulated */
uint16_t prg32_platform_actor_step(prg32_platform_actor_t *a, uint32_t input, int move_speed,
                                   int jump_speed, int gravity, int max_fall) {
    int32_t mf = max_fall;
    if (!a) return 0;
    a->vx = 0;
    if (input & PRG32_BTN_LEFT) a->vx -= move_speed;
    if (input & PRG32_BTN_RIGHT) a->vx += move_speed;
    if ((input & (PRG32_BTN_A | PRG32_BTN_UP)) && (a->state & PRG32_PLATFORM_ON_GROUND))
        a->vy = jump_speed;
    if (mf < 0) mf = -mf;
    a->vy = clampi(a->vy + gravity, -mf, mf);
    a->state = 0;
    return prg32_platform_actor_move(a, (int)a->vx, (int)a->vy);
}

/* @abi emulated */
void prg32_platform_camera_follow(const prg32_platform_actor_t *a, int dzx, int dzy) {
    int32_t cx = cam_x, cy = cam_y, dx = dzx, dy = dzy, left, top;
    if (!a) return;
    dx = clampi(dx, 0, PRG32_GAME_W / 2);
    dy = clampi(dy, 0, PRG32_GAME_H / 2);
    left = a->x - cx;
    top = a->y - cy;
    if (left < dx) cx = a->x - dx;
    else if (left + a->w > PRG32_GAME_W - dx) cx = a->x + a->w - (PRG32_GAME_W - dx);
    if (top < dy) cy = a->y - dy;
    else if (top + a->h > PRG32_GAME_H - dy) cy = a->y + a->h - (PRG32_GAME_H - dy);
    cam_x = clampi(cx, 0, PRG32_PLAYFIELD_COLS * 8 - PRG32_GAME_W);
    cam_y = clampi(cy, 0, PRG32_PLAYFIELD_ROWS * 8 - PRG32_GAME_H);
}
