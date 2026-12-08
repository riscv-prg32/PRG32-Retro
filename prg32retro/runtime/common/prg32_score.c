/* Local high scores: the firmware's rules (prg32_http_scores.c of PRG32, MIT)
 * without the upload; kept in the target store slot RT_SCORE_SLOT. */
#include <string.h>
#include "rt.h"

#define ESP_OK 0
#define ESP_FAIL (-1)
#define ESP_ERR_INVALID_ARG 0x102

/* ---- Local high scores ---- */

#ifdef __CC65__
#define SCORE_MAX 8
#else
#define SCORE_MAX 32
#endif
#define TOP_MAX 5
#define RT_SCORE_SLOT 9

static struct {
    uint8_t magic, count;
    char player[24];
    prg32_score_t s[SCORE_MAX];
} sc;
static uint8_t sc_loaded;

static void sc_load(void) {
    if (sc_loaded) return;
    sc_loaded = 1;
    if (rt_store_read(RT_SCORE_SLOT, 0, (uint8_t *)&sc, sizeof sc) != (int32_t)sizeof sc ||
        sc.magic != 0x5c || sc.count > SCORE_MAX) {
        memset(&sc, 0, sizeof sc);
        sc.magic = 0x5c;
        memcpy(sc.player, "PLAYER", 7);
    }
}

static void sc_save(void) {
    if (sizeof sc <= rt_store_max) rt_store_write(RT_SCORE_SLOT, 0, 0, (const uint8_t *)&sc, sizeof sc);
}

static void copy(char *d, size_t n, const char *s) {
    size_t i = 0;
    if (!n) return;
    if (s)
        for (; i + 1 < n && s[i]; ++i) d[i] = s[i];
    d[i] = 0;
}

static int matches(const prg32_score_t *r, const char *game) {
    return game == 0 || !game[0] || strcmp(r->game, game) == 0;
}

/* @abi emulated */
int prg32_score_player_get(char *out, size_t max_len) {
    if (!out || !max_len) return ESP_ERR_INVALID_ARG;
    sc_load();
    copy(out, max_len, sc.player);
    return ESP_OK;
}

/* @abi emulated */
int prg32_score_player_set(const char *player) {
    if (!player || !player[0]) return ESP_ERR_INVALID_ARG;
    sc_load();
    copy(sc.player, sizeof sc.player, player);
    sc_save();
    return ESP_OK;
}

/* @abi emulated */
int prg32_score_player_prompt(void) {
    char p[24];
    int len;
    sc_load();
    copy(p, sizeof p, sc.player);
    len = prg32_text_input(p, sizeof p, "PLAYER NAME");
    if (len < 0) return len;
    if (p[0]) prg32_score_player_set(p);
    return (int)strlen(sc.player);
}

/* @abi emulated: the firmware's insertion rules (top 5 per game) without upload */
int prg32_score_submit(const char *game, const char *player, uint32_t score) {
    int i, insert_at, seen = 0, rank = 0, drop_at = -1;
    if (!game || !game[0] || !player || !player[0]) return ESP_ERR_INVALID_ARG;
    sc_load();
    insert_at = sc.count;
    for (i = 0; i < sc.count; ++i) {
        if (!matches(&sc.s[i], game)) continue;
        if (score <= sc.s[i].score) {
            ++seen;
            continue;
        }
        insert_at = i;
        break;
    }
    if (seen >= TOP_MAX) return ESP_OK;
    for (i = 0; i < sc.count; ++i) {
        if (!matches(&sc.s[i], game)) continue;
        if (rank == TOP_MAX - 1) {
            drop_at = i;
            break;
        }
        ++rank;
    }
    if (drop_at >= 0) {
        memmove(&sc.s[drop_at], &sc.s[drop_at + 1], sizeof sc.s[0] * (sc.count - drop_at - 1));
        --sc.count;
        if (insert_at > drop_at) --insert_at;
    } else if (sc.count >= SCORE_MAX) {
        --sc.count;
        if (insert_at > sc.count) insert_at = sc.count;
    }
    memmove(&sc.s[insert_at + 1], &sc.s[insert_at], sizeof sc.s[0] * (sc.count - insert_at));
    copy(sc.s[insert_at].game, sizeof sc.s[0].game, game);
    copy(sc.s[insert_at].player, sizeof sc.s[0].player, player);
    sc.s[insert_at].score = score;
    ++sc.count;
    sc_save();
    return ESP_OK;
}

/* @abi emulated */
int prg32_score_submit_current_player(const char *game, uint32_t score) {
    sc_load();
    return prg32_score_submit(game, sc.player, score);
}

/* @abi fallback: no score server; 0 scores synced */
int prg32_score_sync_remote(void) { return 0; }

/* @abi emulated */
int prg32_score_count(const char *game) {
    int i, n = 0;
    sc_load();
    for (i = 0; i < sc.count; ++i) n += matches(&sc.s[i], game);
    return n;
}

/* @abi emulated */
int prg32_score_get(const char *game, int index, prg32_score_t *out) {
    int i, seen = 0;
    if (!out || index < 0) return ESP_ERR_INVALID_ARG;
    sc_load();
    for (i = 0; i < sc.count; ++i) {
        if (!matches(&sc.s[i], game)) continue;
        if (seen++ == index) {
            *out = sc.s[i];
            return ESP_OK;
        }
    }
    return ESP_FAIL;
}

/* @abi emulated */
int prg32_scoreboard_show(const char *game, const char *title) {
    const uint32_t back = PRG32_BTN_A | PRG32_BTN_B | PRG32_BTN_SELECT;
    char line[48], num[12];
    prg32_score_t s;
    int row, shown, n;
    uint32_t v;
    prg32_input_wait_released(back);
    for (;;) {
        if (prg32_input_read_menu() & back) {
            prg32_input_wait_released(back);
            return 0;
        }
        prg32_gfx_clear(PRG32_COLOR_BLACK);
        prg32_gfx_text8(8, 8, title ? title : (const char *)"SCOREBOARD", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
        prg32_gfx_text8(8, 24, game && game[0] ? game : (const char *)"ALL GAMES", PRG32_COLOR_CYAN,
                        PRG32_COLOR_BLACK);
        shown = prg32_score_count(game);
        if (!shown) prg32_gfx_text8(8, 64, "NO SCORES YET", PRG32_COLOR_YELLOW, PRG32_COLOR_BLACK);
        if (shown > TOP_MAX) shown = TOP_MAX;
        for (row = 0; row < shown; ++row) {
            if (prg32_score_get(game, row, &s) != ESP_OK) break;
            /* "%2d %-16s %lu" */
            memset(line, ' ', sizeof line);
            line[1] = (char)('1' + row);
            n = (int)strlen(s.player);
            if (n > 16) n = 16;
            memcpy(line + 3, s.player, n);
            v = s.score;
            n = 0;
            do {
                num[n++] = (char)('0' + v % 10u);
                v /= 10u;
            } while (v);
            for (v = 0; n; ++v) line[20 + v] = num[--n];
            line[20 + v] = 0;
            prg32_gfx_text8(8, 48 + row * 18, line, PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
        }
        prg32_gfx_text8(8, 184, "A / B / SELECT BACK", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
        rt_show_frame();
        rt_wait_ms(80);
    }
}
