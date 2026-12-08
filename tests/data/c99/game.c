/* C99 constructs that cc65 lacks; c89.py must rewrite every one (brief 6.13). */
#include <stdbool.h>
#include "prg32.h"

typedef struct { int x, y; } point_t;
typedef struct { const char *name; point_t pos; int hp; bool alive; } mob_t;
enum { LEVELS = 4 };

static mob_t hero = { .pos = { .y = 7 }, .name = "hero", .alive = 5 };
static int table[LEVELS] = { [2] = 20, [0] = 1 };
static mob_t mobs[2] = { [1].hp = 3, [1].pos.x = 9 };
static _Bool flag;

static inline bool positive(int v) { return v; }
static void set(bool b) { flag = b; }

static int score;

void c99_init(void) {
    int n = 0;
    flag = 42;
    flag &= 6;
    set(score + 2);
    switch (score) {
    case 0: {
        int k = 3;
        n += k;
        break;
    }
    default:
        n = 1;
    }
    score = n + table[2] + hero.pos.y + mobs[1].pos.x + positive(-4) + hero.alive;
}

void c99_update(void) {
    int i;
    for (int j = 0; j < 2; ++j) score += j;
    i = 1;
    int late = i + 1;
    if (late) goto done;
    score = 0;
done:
    score++;
}

void c99_draw(void) {
    prg32_gfx_clear(score & 15);
}
