/* The performance broker of PRG32 (prg32_performance.c, MIT) on the
 * target microsecond timer, with static sample storage. */
#include <string.h>
#include "rt.h"

static void copy(char *d, size_t n, const char *s) {
    size_t i = 0;
    if (!n) return;
    if (s)
        for (; i + 1 < n && s[i]; ++i) d[i] = s[i];
    d[i] = 0;
}

/* ---- Performance broker ---- */

#ifdef __CC65__
#define PERF_KEEP 32
#define PERF_CASES 4
#else
#define PERF_KEEP 512
#define PERF_CASES 12
#endif
#define PERF_BUDGET_US 33333u

typedef struct {
    uint32_t index, mode, frames, missed, min, max, mean, p50, p95, p99, update, draw, present;
} perf_case_t;

static struct {
    uint32_t state, count, sequence;
    int32_t active;
    char name[40];
    uint32_t started, ended, kept;
    uint32_t values[PERF_KEEP];
    uint32_t tot_frame, tot_update, tot_draw, tot_present, expected;
    perf_case_t r[PERF_CASES];
    prg32_performance_summary_t summary;
} pf;

/* @abi emulated: the target's microsecond timer (CIA on the machines) */
prg32_u64_t prg32_perf_now_us(void) { return (prg32_u64_t)rt_micros(); }

/* @abi emulated */
int prg32_perf_begin(const prg32_perf_suite_desc_t *suite) {
    uint32_t seq;
    if (!suite || suite->abi_version != PRG32_PERF_ABI_VERSION ||
        suite->struct_size < sizeof *suite || !suite->name || pf.state == PRG32_PERF_STATE_RUNNING)
        return -1;
    seq = pf.sequence + 1u;
    memset(&pf, 0, sizeof pf);
    pf.sequence = seq;
    pf.active = -1;
    pf.state = PRG32_PERF_STATE_RUNNING;
    copy(pf.name, sizeof pf.name, suite->name);
    pf.started = rt_micros();
    return 0;
}

/* @abi emulated: percentiles from the first PERF_KEEP samples of a case */
int prg32_perf_case_begin(const prg32_perf_case_desc_t *desc, uint32_t expected) {
    perf_case_t *r;
    if (!desc || desc->abi_version != PRG32_PERF_ABI_VERSION || desc->struct_size < sizeof *desc ||
        !desc->name || !expected || pf.state != PRG32_PERF_STATE_RUNNING || pf.active >= 0 ||
        pf.count >= PERF_CASES)
        return -1;
    r = &pf.r[pf.count];
    memset(r, 0, sizeof *r);
    r->index = desc->case_index;
    r->mode = desc->color_mode;
    pf.active = (int32_t)pf.count;
    pf.kept = 0;
    pf.expected = expected;
    pf.tot_frame = pf.tot_update = pf.tot_draw = pf.tot_present = 0;
    return 0;
}

/* @abi emulated */
int prg32_perf_record(const prg32_perf_sample_t *s) {
    perf_case_t *r;
    uint32_t total;
    if (!s || s->abi_version != PRG32_PERF_ABI_VERSION || s->struct_size < sizeof *s ||
        pf.active < 0)
        return -1;
    r = &pf.r[pf.active];
    if (r->frames >= pf.expected) return -2;
    total = s->frame_total_us ? s->frame_total_us : s->update_us + s->draw_us + s->present_us;
    if (pf.kept < PERF_KEEP) pf.values[pf.kept++] = total;
    if (!r->frames || total < r->min) r->min = total;
    if (total > r->max) r->max = total;
    ++r->frames;
    pf.tot_frame += total;
    pf.tot_update += s->update_us;
    pf.tot_draw += s->draw_us;
    pf.tot_present += s->present_us;
    if (total > PERF_BUDGET_US) ++r->missed;
    return 0;
}

static uint32_t pct(uint32_t n, uint32_t p) {
    uint32_t rank = (n * p + 99u) / 100u;
    if (!rank) rank = 1;
    if (rank > n) rank = n;
    return n ? pf.values[rank - 1u] : 0;
}

/* @abi emulated */
int prg32_perf_case_end(void) {
    perf_case_t *r;
    uint32_t i, j, x;
    if (pf.state != PRG32_PERF_STATE_RUNNING || pf.active < 0) return -1;
    r = &pf.r[pf.active];
    if (!r->frames) {
        pf.active = -1;
        return -2;
    }
    for (i = 1; i < pf.kept; ++i) {
        x = pf.values[i];
        for (j = i; j && pf.values[j - 1] > x; --j) pf.values[j] = pf.values[j - 1];
        pf.values[j] = x;
    }
    r->mean = pf.tot_frame / r->frames;
    r->p50 = pct(pf.kept, 50);
    r->p95 = pct(pf.kept, 95);
    r->p99 = pct(pf.kept, 99);
    r->update = pf.tot_update / r->frames;
    r->draw = pf.tot_draw / r->frames;
    r->present = pf.tot_present / r->frames;
    pf.summary.frames += r->frames;
    ++pf.count;
    pf.active = -1;
    return 0;
}

static void make_summary(void) {
    prg32_performance_summary_t *s = &pf.summary;
    uint32_t i, ft = 0, ut = 0, dt = 0, pt = 0, f;
    char *p;
    copy(s->board_id, sizeof s->board_id, "prg32-retro");
#if defined(__CC65__)
    copy(s->target, sizeof s->target, "c64");
#elif defined(__m68k__) || defined(__mc68000__)
    copy(s->target, sizeof s->target, "amiga");
#else
    copy(s->target, sizeof s->target, "host");
#endif
    copy(s->display_backend, sizeof s->display_backend, "retro");
    copy(s->game_name, sizeof s->game_name, pf.name);
    copy(s->wifi_mode, sizeof s->wifi_mode, "off");
    copy(s->run_id, sizeof s->run_id, "perf-retro-");
    p = s->run_id + strlen(s->run_id);
    f = pf.sequence;
    *p++ = (char)('0' + f % 10u);
    *p = 0;
    s->started_at_device_us = pf.started;
    s->duration_us = pf.ended - pf.started;
    s->frame_us_min = 0xffffffffu;
    for (i = 0; i < pf.count; ++i) {
        perf_case_t *r = &pf.r[i];
        if (r->index + 1u > s->screen_count) s->screen_count = r->index + 1u;
        ft += r->mean * r->frames;
        ut += r->update * r->frames;
        dt += r->draw * r->frames;
        pt += r->present * r->frames;
        s->missed_deadlines += r->missed;
        if (r->min < s->frame_us_min) s->frame_us_min = r->min;
        if (r->max > s->frame_us_max) s->frame_us_max = r->max;
    }
    if (s->frames) {
        s->frame_us_mean = ft / s->frames;
        s->fps_mean_x100 = s->frame_us_mean ? 100000000u / s->frame_us_mean : 0;
        s->update_us_mean = ut / s->frames;
        s->draw_us_mean = dt / s->frames;
        s->present_us_mean = pt / s->frames;
    }
    if (s->frame_us_min == 0xffffffffu) s->frame_us_min = 0;
}

/* @abi emulated */
int prg32_perf_end(void) {
    if (pf.state != PRG32_PERF_STATE_RUNNING || pf.active >= 0) return -1;
    pf.ended = rt_micros();
    make_summary();
    pf.state = PRG32_PERF_STATE_COMPLETE;
    return 0;
}

/* @abi emulated */
int prg32_perf_abort(void) {
    if (pf.state != PRG32_PERF_STATE_RUNNING) return -1;
    pf.active = -1;
    pf.ended = rt_micros();
    pf.state = PRG32_PERF_STATE_ABORTED;
    return 0;
}

/* @abi emulated: heap figures are 0 (static memory only on these machines) */
int prg32_perf_get_state(prg32_perf_state_t *out) {
    if (!out || out->abi_version != PRG32_PERF_ABI_VERSION || out->struct_size < sizeof *out)
        return -1;
    out->state = pf.state;
    out->case_count = pf.count;
    out->active_case = pf.state == PRG32_PERF_STATE_RUNNING ? pf.active : -1;
    out->baseline_free_bytes = out->baseline_largest_block = 0;
    out->peak_free_bytes = out->peak_largest_block = 0;
    out->after_free_bytes = out->after_largest_block = 0;
    return 0;
}

/* @abi emulated */
int prg32_perf_get_summary(prg32_performance_summary_t *out) {
    if (!out || pf.state != PRG32_PERF_STATE_COMPLETE) return -1;
    *out = pf.summary;
    return 0;
}
