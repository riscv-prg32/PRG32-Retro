/*
 * The PRG32 audio engine (components/prg32_audio of PRG32, MIT) as a
 * logical model driving the machine's sound voices.
 *
 * The logical engine is the firmware's: six voices (its default
 * CONFIG_PRG32_AUDIO_MAX_VOICES), the same allocation, stealing, reserves,
 * buses, loss counters, handles, note durations, tracker, scheduled calls
 * and MOD timing, all on the engine millisecond clock. Every observable
 * return value therefore matches the firmware on every target.
 *
 * What is heard is mapped onto the hardware voices (rt_voice_count: 3 SID,
 * 4 Paula, 8 host). A logical voice that starts takes a free hardware voice,
 * or the one of the oldest sounding logical voice (the SID voice-reduction
 * policy); it is silent, though still playing for the ABI, when it has none.
 * PCM goes to the hardware as it is (Paula and the host play it; the C64
 * backend approximates it, see runtime-c64.md). A synth instrument becomes a
 * hardware tone of its waveform; its envelope is reduced to the sustain
 * level and a release time. The MOD player implements ProTracker rows,
 * speed and tempo, sample offsets, volume slides, portamento, pattern break
 * and position jump, fine slides and note cut; the other effects are read
 * and ignored (documented in abi-coverage.md).
 *
 * With cc65 a voice handle carries a 7-bit generation (int is 16 bits).
 */
#include <string.h>
#include "rt.h"

#define AV 6u            /* logical voices */
#ifdef __CC65__
#define AS 32u           /* samples (64 on the firmware; C64 memory) */
#else
#define AS 64u           /* samples */
#endif
#define AI 32u           /* instruments */
#define AT 16u           /* tracks */
#define ENGINE_RATE 22050u
#define PITCH_BASE 1024u
#define TRACK_CH AV            /* AV < 8 */
#define NO_HW 0xffu
#ifdef __CC65__
#define GEN_MASK 0x7fu
#else
#define GEN_MASK 0x7fffffu
#endif
#define REFUSED (-2)

typedef struct {
    const uint8_t *data;
    uint32_t length, loop_start, loop_end;
    uint16_t base_note;
    uint8_t flags, present, fmt;   /* fmt: rt_voice_pcm format */
} smp_t;

typedef struct {
    uint16_t sample_id;
    uint8_t default_volume;
    int8_t default_pan;
    uint8_t attack, decay, sustain, release, present;
} ins_t;

typedef struct {
    uint8_t active, bus, synth, mod, hw, wave;
    uint8_t volume;
    int8_t pan;
    uint16_t sample_id;
    uint32_t generation, order;
    int32_t duration_left;   /* -1: none */
    int32_t end_left;        /* one-shot PCM: ms left; -1: loops or tone */
    int32_t release_left;    /* synth in release: ms left; -1: not releasing */
    int32_t fade_left;       /* synth with sustain 0: ms until silent; -1: none */
    uint8_t sustain, rel;
    uint32_t hz;             /* tone or PCM rate */
    const smp_t *smp;
} voice_t;

typedef struct {
    uint8_t used, kind, channel, instrument, note, volume, bus;
    int8_t pan;
    uint16_t sample_id, pitch, bpm;
    uint32_t due, order, duration;
} sched_t;

enum { SK_NOTE, SK_OFF, SK_SAMPLE, SK_CHVOL, SK_CHPAN, SK_BUSVOL, SK_TEMPO };

#ifdef __CC65__
#pragma bss-name (push, "HIBSS2")   /* C64: between the screens (c64.cfg) */
#endif
static struct {
    uint8_t ready, shut, master, mix_mode;
    uint8_t bus_volume[2], reserve[2];
    uint8_t chvol[2][AV];
    int8_t chpan[2][AV];
    uint8_t chbus[AV];
    uint32_t loss[PRG32_AUDIO_LOSS_KINDS];
    voice_t v[AV];
    uint32_t order;
    smp_t s[AS];
    ins_t ins[AI];
    const uint8_t *track_ev[AT];
    uint32_t track_n[AT];
    /* tracker */
    uint8_t tr_active;
    uint16_t tr_id, tempo;
    uint32_t tr_index, tr_accum, tr_delta;
    /* schedule */
    sched_t q[PRG32_AUDIO_SCHEDULE_SLOTS];
    uint8_t q_count;
    uint32_t q_order;
    uint32_t clock, last_ticks;
    uint8_t hw_owner[8];
} A;
#ifdef __CC65__
#pragma bss-name (pop)
#endif

/* ---- helpers ---- */

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)le16(p) | ((uint32_t)le16(p + 2) << 16);
}
static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

static int8_t clamp_pan(int8_t pan) {
    if (pan < PRG32_AUDIO_PAN_LEFT) return PRG32_AUDIO_PAN_LEFT;
    if (pan > PRG32_AUDIO_PAN_RIGHT) return PRG32_AUDIO_PAN_RIGHT;
    return pan;
}

static uint8_t *mixvol(uint8_t bus) {
    return A.chvol[A.mix_mode == PRG32_AUDIO_MIX_PER_BUS && bus == PRG32_AUDIO_BUS_SFX];
}
static int8_t *mixpan(uint8_t bus) {
    return A.chpan[A.mix_mode == PRG32_AUDIO_MIX_PER_BUS && bus == PRG32_AUDIO_BUS_SFX];
}

/* Hz of MIDI note n (A4 = 69 = 440 Hz), from the octave-10 table. */
static uint32_t note_hz(uint8_t n) {
    static const uint16_t top[12] = {16744u >> 1, 17740u >> 1, 18795u >> 1, 19912u >> 1,
                                     21096u >> 1, 22351u >> 1, 23680u >> 1, 25088u >> 1,
                                     26580u >> 1, 28160u >> 1, 29834u >> 1, 31609u >> 1};
    /* top[] is octave 9 (notes 120..131) in Hz / 2 ... scaled back below. */
    uint32_t hz = (uint32_t)top[n % 12u] * 2u;
    uint8_t oct = (uint8_t)(n / 12u);
    return oct >= 10u ? hz << (oct - 10u) : (hz + (1u << (9u - oct))) >> (10u - oct);
}

static uint16_t note_pitch(uint8_t note, uint16_t base) {
    static const uint16_t r[12] = {1024, 1085, 1149, 1218, 1290, 1367,
                                   1448, 1534, 1625, 1722, 1825, 1933};
    int d = (int)note - (int)base, oct = d / 12, semi = d % 12;
    uint32_t p;
    if (semi < 0) {
        semi += 12;
        --oct;
    }
    p = r[semi];
    while (oct > 0) {
        p <<= 1;
        --oct;
    }
    while (oct < 0 && p > 1) {
        p >>= 1;
        ++oct;
    }
    return (uint16_t)(p > 65535u ? 65535u : p);
}

static uint32_t pcm_rate(uint16_t pitch) {
    if (!pitch) pitch = PITCH_BASE;
    return ((uint32_t)ENGINE_RATE * pitch) / PITCH_BASE;
}

static uint32_t env_ms(uint8_t value) {
    return value ? 1u + ((uint32_t)value * value * 2000u) / 65025u : 0;
}

/* ---- hardware mapping ---- */

static uint8_t hw_volume(uint8_t i) {
    voice_t *v = &A.v[i];
    uint32_t g = ((uint32_t)v->volume * mixvol(v->bus)[i]) >> 8;
    uint32_t bv = A.bus_volume[v->bus];
    g = (g * (bv + (bv >> 7))) >> 8;
    if (v->synth) g = (g * (v->release_left >= 0 ? (uint32_t)v->sustain / 2u : v->sustain)) / 255u;
    g = g * A.master / 96u;
    if (g > 255u) g = 255u;
    return (uint8_t)(g >> 2);
}

static void hw_free(uint8_t i) {
    uint8_t h = A.v[i].hw;
    if (h != NO_HW) {
        rt_voice_off(h);
        A.hw_owner[h] = NO_HW;
        A.v[i].hw = NO_HW;
    }
}

static void voice_end(uint8_t i) {
    hw_free(i);
    A.v[i].active = 0;
}

static void hw_sound(uint8_t i) {
    voice_t *v = &A.v[i];
    uint8_t h, best = NO_HW, n = rt_voice_count > 8u ? 8u : rt_voice_count;
    uint32_t oldest = 0;
    if (v->hw == NO_HW) {
        for (h = 0; h < n; ++h)
            if (A.hw_owner[h] == NO_HW) break;
        if (h == n) {
            for (h = 0; h < n; ++h) {
                voice_t *o = &A.v[A.hw_owner[h]];
                if (best == NO_HW || (int32_t)(o->order - oldest) < 0) {
                    best = h;
                    oldest = o->order;
                }
            }
            if (best == NO_HW) return;
            h = best;
            A.v[A.hw_owner[h]].hw = NO_HW;
        }
        A.hw_owner[h] = i;
        v->hw = h;
    }
    h = v->hw;
    if (v->synth) {
        rt_voice_tone(h, v->hz, v->wave, hw_volume(i), v->pan, 0);
    } else {
        const smp_t *s = v->smp;
        uint8_t loop = (s->flags & PRG32_AUDIO_SAMPLE_LOOP) && s->loop_end > s->loop_start;
        rt_voice_pcm(h, s->data, s->length, loop ? s->loop_start : 0,
                     loop ? s->loop_end - s->loop_start : 0, v->hz, hw_volume(i), v->pan, s->fmt);
    }
}

static void hw_update_volume(uint8_t i) {
    if (A.v[i].hw != NO_HW) rt_voice_volume(A.v[i].hw, hw_volume(i));
}

/* ---- engine state ---- */

static void restore_defaults(void) {
    static const uint8_t wave[30] = {128, 166, 202, 231, 250, 255, 246, 224, 192, 154,
                                     114, 76,  44,  20,  6,   0,   6,   20,  44,  76,
                                     114, 154, 192, 224, 246, 255, 250, 231, 202, 166};
    smp_t *s = &A.s[62];
    memset(s, 0, sizeof *s);
    s->data = wave;
    s->length = 30;
    s->loop_end = 30;
    s->base_note = 60;
    s->flags = PRG32_AUDIO_SAMPLE_LOOP;
    s->present = 1;
    memset(&A.ins[0], 0, sizeof A.ins[0]);
    A.ins[0].sample_id = 62;
    A.ins[0].default_volume = 150;
    A.ins[0].sustain = 255;
    A.ins[0].present = 1;
    A.ins[31] = A.ins[0];
}

static void mod_stop_now(void);
static void service(void);

static void load_block(const uint8_t *b, uint32_t size) {
    uint16_t ns, ni, nt, i;
    uint32_t so, io, to, eo, dO, bs, cap;
    if (size < 40 || memcmp(b, "AUD0", 4) || le16(b + 4) != 1 || le16(b + 6) < 40) return;
    ns = le16(b + 8);
    ni = le16(b + 10);
    nt = le16(b + 12);
    so = le32(b + 16);
    io = le32(b + 20);
    to = le32(b + 24);
    eo = le32(b + 28);
    dO = le32(b + 32);
    bs = le32(b + 36);
    if (bs > size || ns > AS || ni > AI || nt > AT || so + ns * 20u > bs || io + ni * 8u > bs ||
        to + nt * 8u > bs || dO > bs || eo > dO)
        return;
    for (i = 0; i < ns; ++i) {
        const uint8_t *d = b + so + i * 20u;
        smp_t *s = &A.s[i];
        uint32_t bytes;
        s->length = le32(d + 4);
        s->flags = d[18];
        bytes = s->length * ((s->flags & PRG32_AUDIO_SAMPLE_PCM16) ? 2u : 1u);
        if (le32(d) > bs - dO || bytes > bs - dO - le32(d)) {
            memset(A.s, 0, sizeof A.s);
            restore_defaults();
            return;
        }
        s->data = b + dO + le32(d);
        s->loop_start = le32(d + 8);
        s->loop_end = le32(d + 12);
        s->base_note = le16(d + 16);
        s->fmt = (s->flags & PRG32_AUDIO_SAMPLE_PCM16) ? 2 : 0;
        s->present = s->length > 0;
    }
    for (i = 0; i < ni; ++i) {
        const uint8_t *d = b + io + i * 8u;
        ins_t *n = &A.ins[i];
        n->sample_id = le16(d);
        n->default_volume = d[2];
        n->default_pan = (int8_t)d[3];
        n->attack = d[4];
        n->decay = d[5];
        n->sustain = d[6];
        n->release = d[7];
        n->present = 1;
    }
    cap = (dO - eo) / 4u;
    for (i = 0; i < nt; ++i) {
        const uint8_t *d = b + to + i * 8u;
        if (le32(d) > cap || le32(d + 4) > cap - le32(d)) {
            memset(A.track_n, 0, sizeof A.track_n);
            return;
        }
        A.track_ev[i] = b + eo + le32(d) * 4u;
        A.track_n[i] = le32(d + 4);
    }
}

static void engine_reset(void) {
    uint8_t i;
    for (i = 0; i < 8u; ++i) {
        if (i < rt_voice_count) rt_voice_off(i);
        A.hw_owner[i] = NO_HW;
    }
    memset(&A, 0, sizeof A);
    memset(A.hw_owner, NO_HW, sizeof A.hw_owner);
    A.master = 96;
    A.tempo = 120;
    A.bus_volume[0] = A.bus_volume[1] = 255;
    for (i = 0; i < AV; ++i) {
        A.chvol[0][i] = A.chvol[1][i] = 255;
        A.chbus[i] = PRG32_AUDIO_BUS_SFX;
        A.v[i].hw = NO_HW;
    }
    restore_defaults();
    if (rt_audio_block_size) load_block(rt_audio_block, rt_audio_block_size);
    A.last_ticks = prg32_ticks_ms();
    A.ready = 1;
    rt_hook_audio = service;
}

static uint8_t ok(void) {
    if (!A.ready && !A.shut) engine_reset();
    return A.ready;
}

/* ---- voices ---- */

static uint8_t bus_voices(uint8_t bus) {
    uint8_t i, n = 0;
    for (i = 0; i < AV; ++i) n += A.v[i].active && A.v[i].bus == bus;
    return n;
}
static uint8_t free_voices(void) {
    uint8_t i, n = 0;
    for (i = 0; i < AV; ++i) n += !A.v[i].active;
    return n;
}
static uint8_t owed(uint8_t bus) {
    uint8_t p = bus_voices(bus);
    return A.reserve[bus] > p ? (uint8_t)(A.reserve[bus] - p) : 0;
}
static uint8_t may_cut(uint8_t i, uint8_t bus) {
    return A.v[i].bus == bus || bus_voices(A.v[i].bus) > A.reserve[A.v[i].bus];
}

static int alloc_voice(uint8_t bus, uint8_t *stolen) {
    uint8_t i, below;
    if (free_voices() > owed((uint8_t)(1u - bus)))
        for (i = 0; i < AV; ++i)
            if (!A.v[i].active) return i;
    below = bus_voices(bus) < A.reserve[bus];
    for (i = 0; i < AV; ++i)
        if (A.v[i].active && may_cut(i, bus) && !(below && A.v[i].bus == bus)) {
            *stolen = 1;
            return i;
        }
    return REFUSED;
}

static uint8_t channel_allowed(uint8_t c, uint8_t bus) {
    if (!A.v[c].active) return free_voices() > owed((uint8_t)(1u - bus));
    return may_cut(c, bus);
}

static int start_voice(int channel, uint16_t sample_id, uint8_t volume, uint16_t pitch,
                       int8_t pan, const ins_t *ins, uint8_t note, uint8_t bus) {
    uint8_t synth = ins != 0 && PRG32_AUDIO_IS_SYNTH_ID(sample_id), stolen = 0;
    int c;
    voice_t *v;
    uint32_t gen;
    if (!ok()) return -1;
    if (!synth && (sample_id >= AS || !A.s[sample_id].present)) {
        ++A.loss[PRG32_AUDIO_LOSS_DROPPED];
        return -1;
    }
    pan = clamp_pan(pan);
    c = channel >= 0 ? channel : alloc_voice(bus, &stolen);
    if (c == REFUSED) {
        ++A.loss[PRG32_AUDIO_LOSS_RESERVED];
        return REFUSED;
    }
    if (c < 0 || c >= (int)AV) {
        ++A.loss[PRG32_AUDIO_LOSS_DROPPED];
        return -1;
    }
    if (channel >= 0 && !channel_allowed((uint8_t)c, bus)) {
        ++A.loss[PRG32_AUDIO_LOSS_RESERVED];
        return REFUSED;
    }
    v = &A.v[c];
    if (stolen) ++A.loss[PRG32_AUDIO_LOSS_STOLEN];
    else if (v->active && v->bus != bus) ++A.loss[PRG32_AUDIO_LOSS_OVERRIDDEN];
    gen = (v->generation + 1u) & GEN_MASK;
    {
        uint8_t hw = v->hw;
        memset(v, 0, sizeof *v);
        v->hw = hw;
    }
    v->generation = gen ? gen : 1u;
    v->active = 1;
    v->bus = bus;
    v->sample_id = sample_id;
    v->volume = volume;
    v->pan = pan;
    v->synth = synth;
    v->order = ++A.order;
    v->duration_left = -1;
    v->end_left = -1;
    v->release_left = -1;
    if (synth) {
        static const uint8_t wave[4] = {RT_WAVE_TRIANGLE, RT_WAVE_SAW, RT_WAVE_PULSE, RT_WAVE_NOISE};
        v->wave = wave[sample_id & 3u];
        v->hz = note_hz(note);
        v->rel = ins->release;
        v->sustain = ins->sustain;
        v->fade_left = -1;
        if (!ins->sustain && (ins->attack || ins->decay)) {
            /* Heard through attack and decay, then silent but still playing. */
            v->sustain = 255;
            v->fade_left = (int32_t)(env_ms(ins->attack) + env_ms(ins->decay));
        }
    } else {
        const smp_t *s = &A.s[sample_id];
        v->smp = s;
        v->hz = pcm_rate(pitch);
        if (!((s->flags & PRG32_AUDIO_SAMPLE_LOOP) && s->loop_end > s->loop_start))
            v->end_left = (int32_t)((s->length * 1000u + v->hz - 1u) / v->hz);
    }
    mixvol(bus)[c] = volume;
    mixpan(bus)[c] = pan;
    hw_sound((uint8_t)c);
    return c;
}

static void release(uint8_t i, uint8_t rel) {
    voice_t *v = &A.v[i];
    if (!v->active) return;
    if (v->synth && rel && v->release_left < 0) {
        v->release_left = (int32_t)env_ms(rel);
        hw_update_volume(i);
        return;
    }
    if (!v->synth || v->release_left < 0) voice_end(i);
}

static void note_off_now(uint8_t c) {
    if (A.v[c].synth) release(c, A.v[c].rel);
    else voice_end(c);
}

static int note_start(uint8_t c, uint8_t instrument, uint8_t note, uint8_t volume, int8_t pan,
                      uint8_t bus) {
    const ins_t *n;
    uint16_t base = 60;
    if (!ok()) return -1;
    if (instrument >= AI || !A.ins[instrument].present) {
        ++A.loss[PRG32_AUDIO_LOSS_DROPPED];
        return -1;
    }
    n = &A.ins[instrument];
    if (pan == PRG32_AUDIO_PAN_CENTER) pan = n->default_pan;
    if (n->sample_id < AS && A.s[n->sample_id].present) base = A.s[n->sample_id].base_note;
    return start_voice(c, n->sample_id, volume ? volume : n->default_volume,
                       note_pitch(note, base), pan, n, note, bus);
}

static uint8_t cart_bus(uint8_t c) { return c < AV ? A.chbus[c] : PRG32_AUDIO_BUS_SFX; }
static int8_t chan_pan(uint8_t c, uint8_t bus) { return c < AV ? mixpan(bus)[c] : 0; }

/* ---- calls: setup ---- */

/* @abi emulated: the engine starts with the cartridge; the config is ignored */
bool prg32_audio_init(const prg32_audio_config_t *config) {
    (void)config;
    A.shut = 0;
    if (!A.ready) engine_reset();
    return true;
}

/* @abi emulated */
void prg32_audio_shutdown(void) {
    uint8_t i;
    if (!A.ready) return;
    for (i = 0; i < AV; ++i) voice_end(i);
    A.ready = 0;
    A.shut = 1;
}

/* @abi emulated: mono on the C64, stereo on the Amiga and the host */
prg32_audio_mode_t prg32_audio_get_mode(void) {
#ifdef __CC65__
    return PRG32_AUDIO_MODE_MONO;
#else
    return PRG32_AUDIO_MODE_STEREO;
#endif
}

/* ---- calls: samples and notes ---- */

/* @abi emulated */
int prg32_audio_play_sample(uint16_t id, uint8_t volume, uint16_t pitch) {
    return prg32_audio_play_sample_pan(id, volume, pitch, PRG32_AUDIO_PAN_CENTER);
}

/* @abi emulated */
int prg32_audio_play_sample_pan(uint16_t id, uint8_t volume, uint16_t pitch, int8_t pan) {
    int c = start_voice(-1, id, volume, pitch, pan, 0, 60, PRG32_AUDIO_BUS_SFX);
    return c < 0 ? -1 : c;
}

/* @abi emulated */
void prg32_audio_stop_channel(int channel) {
    if (channel >= 0 && channel < (int)AV && ok()) voice_end((uint8_t)channel);
}

/* @abi emulated */
void prg32_audio_stop_all(void) {
    uint8_t i;
    if (!ok()) return;
    for (i = 0; i < AV; ++i) voice_end(i);
    memset(A.q, 0, sizeof A.q);
    A.q_count = 0;
    mod_stop_now();
}

/* @abi emulated */
void prg32_audio_note_on(uint8_t c, uint8_t instrument, uint8_t note, uint8_t volume) {
    if (!ok()) return;
    prg32_audio_note_on_pan(c, instrument, note, volume, chan_pan(c, cart_bus(c)));
}

/* @abi emulated */
void prg32_audio_note_on_pan(uint8_t c, uint8_t instrument, uint8_t note, uint8_t volume,
                             int8_t pan) {
    if (!ok()) return;
    note_start(c, instrument, note, volume, pan, cart_bus(c));
}

/* @abi emulated */
void prg32_audio_note_off(uint8_t c) {
    if (c < AV && ok()) note_off_now(c);
}

/* @abi emulated */
void prg32_audio_note(uint8_t c, uint8_t instrument, uint8_t note, uint8_t volume,
                      uint32_t duration_ms) {
    uint8_t bus;
    if (!ok()) return;
    bus = cart_bus(c);
    if (note_start(c, instrument, note, volume, chan_pan(c, bus), bus) == REFUSED) return;
    if (c < AV) A.v[c].duration_left = (int32_t)duration_ms;
}

/* @abi emulated: waits on the engine clock between notes */
void prg32_audio_notes(uint8_t c, uint8_t instrument, uint8_t volume,
                       const prg32_midi_note_t *notes, size_t count) {
    size_t i;
    if (!notes) return;
    for (i = 0; i < count; ++i) {
        if (notes[i].note) prg32_audio_note(c, instrument, notes[i].note, volume, notes[i].duration_ms);
        else prg32_audio_note_off(c);
        rt_wait_ms(notes[i].duration_ms);
    }
}

/* ---- calls: mix ---- */

/* @abi emulated */
void prg32_audio_set_master_volume(uint8_t volume) {
    uint8_t i;
    if (!ok()) return;
    A.master = volume;
    for (i = 0; i < AV; ++i) hw_update_volume(i);
}

/* @abi emulated */
void prg32_audio_set_channel_volume(uint8_t c, uint8_t volume) {
    if (c >= AV || !ok()) return;
    mixvol(A.chbus[c])[c] = volume;
    hw_update_volume(c);
}

static void set_pan_bus(uint8_t c, int8_t pan, uint8_t bus) {
    if (c >= AV) return;
    pan = clamp_pan(pan);
    mixpan(bus)[c] = pan;
    if (A.mix_mode == PRG32_AUDIO_MIX_SHARED || A.v[c].bus == bus) A.v[c].pan = pan;
}

/* @abi emulated: stereo position on the Amiga and the host, ignored by the SID */
void prg32_audio_set_channel_pan(uint8_t c, int8_t pan) {
    if (c < AV && ok()) set_pan_bus(c, pan, A.chbus[c]);
}

/* @abi emulated */
void prg32_audio_set_bus_volume(uint8_t bus, uint8_t volume) {
    uint8_t i;
    if (bus >= PRG32_AUDIO_BUS_COUNT || !ok()) return;
    A.bus_volume[bus] = volume;
    for (i = 0; i < AV; ++i) hw_update_volume(i);
}

/* @abi emulated */
void prg32_audio_set_channel_bus(uint8_t c, uint8_t bus) {
    if (c < AV && bus < PRG32_AUDIO_BUS_COUNT && ok()) A.chbus[c] = bus;
}

/* @abi emulated */
uint32_t prg32_audio_loss_count(uint8_t kind) {
    return kind < PRG32_AUDIO_LOSS_KINDS && ok() ? A.loss[kind] : 0;
}

/* @abi emulated */
uint8_t prg32_audio_free_voices(void) { return ok() ? free_voices() : 0; }
/* @abi emulated: 6, the firmware's default voice count */
uint8_t prg32_audio_voice_count(void) { return ok() ? (uint8_t)AV : 0; }

/* @abi emulated */
int prg32_audio_reserve_voices(uint8_t bus, uint8_t count) {
    if (bus >= PRG32_AUDIO_BUS_COUNT || !ok()) return -1;
    if ((uint32_t)count + A.reserve[1u - bus] > AV) return -1;
    A.reserve[bus] = count;
    return 0;
}

/* @abi emulated */
uint8_t prg32_audio_bus_voices(uint8_t bus) {
    return bus < PRG32_AUDIO_BUS_COUNT && ok() ? bus_voices(bus) : 0;
}

/* @abi emulated */
int prg32_audio_set_mix_mode(uint8_t mode) {
    if (mode != PRG32_AUDIO_MIX_SHARED && mode != PRG32_AUDIO_MIX_PER_BUS) return -1;
    if (!ok()) return -1;
    if (mode == PRG32_AUDIO_MIX_PER_BUS && A.mix_mode != PRG32_AUDIO_MIX_PER_BUS) {
        memcpy(A.chvol[1], A.chvol[0], AV);
        memcpy(A.chpan[1], A.chpan[0], AV);
    }
    A.mix_mode = mode;
    return 0;
}

/* ---- calls: handles ---- */

static int handle_of(uint8_t i) { return (int)((A.v[i].generation << 8) | i); }

static voice_t *voice_of(int handle, uint8_t count) {
    uint32_t i, gen;
    if (!ok() || handle <= 0) {
        if (count && A.ready) ++A.loss[PRG32_AUDIO_LOSS_STALE];
        return 0;
    }
    i = (uint32_t)handle & 0xffu;
    gen = (uint32_t)handle >> 8;
    if (i >= AV || !A.v[i].active || A.v[i].generation != gen) {
        if (count) ++A.loss[PRG32_AUDIO_LOSS_STALE];
        return 0;
    }
    return &A.v[i];
}

static int handle_result(int started) {
    if (started >= 0) return handle_of((uint8_t)started);
    return started == REFUSED ? PRG32_AUDIO_VOICE_ERR_RESERVED : PRG32_AUDIO_VOICE_ERR_STALE;
}

/* @abi emulated */
int prg32_audio_play_sample_handle(uint16_t id, uint8_t volume, uint16_t pitch, int8_t pan) {
    return handle_result(start_voice(-1, id, volume, pitch, pan, 0, 60, PRG32_AUDIO_BUS_SFX));
}

/* @abi emulated */
int prg32_audio_note_handle(uint8_t c, uint8_t instrument, uint8_t note, uint8_t volume,
                            uint32_t duration_ms) {
    uint8_t bus;
    int started;
    if (!ok()) return PRG32_AUDIO_VOICE_ERR_STALE;
    bus = cart_bus(c);
    started = note_start(c, instrument, note, volume, chan_pan(c, bus), bus);
    if (started >= 0 && duration_ms)
        A.v[started].duration_left = duration_ms > 0x7fffffffu ? 0x7fffffff : (int32_t)duration_ms;
    return handle_result(started);
}

/* @abi emulated */
int prg32_audio_voice_playing(int handle) { return voice_of(handle, 0) != 0; }

/* @abi emulated */
int prg32_audio_voice_stop(int handle) {
    voice_t *v = voice_of(handle, 1);
    if (!v) return PRG32_AUDIO_VOICE_ERR_STALE;
    voice_end((uint8_t)(v - A.v));
    return 0;
}

/* @abi emulated */
int prg32_audio_voice_release(int handle) {
    voice_t *v = voice_of(handle, 1);
    if (!v) return PRG32_AUDIO_VOICE_ERR_STALE;
    note_off_now((uint8_t)(v - A.v));
    return 0;
}

/* @abi emulated */
int prg32_audio_voice_set_volume(int handle, uint8_t volume) {
    voice_t *v = voice_of(handle, 1);
    if (!v) return PRG32_AUDIO_VOICE_ERR_STALE;
    v->volume = volume;
    hw_update_volume((uint8_t)(v - A.v));
    return 0;
}

/* @abi emulated */
int prg32_audio_voice_set_pan(int handle, int8_t pan) {
    voice_t *v = voice_of(handle, 1);
    if (!v) return PRG32_AUDIO_VOICE_ERR_STALE;
    v->pan = clamp_pan(pan);
    return 0;
}

/* @abi emulated */
int prg32_audio_voice_set_pitch(int handle, uint16_t pitch) {
    voice_t *v = voice_of(handle, 1);
    if (!v) return PRG32_AUDIO_VOICE_ERR_STALE;
    if (v->synth || v->mod) return PRG32_AUDIO_VOICE_ERR_KIND;
    v->hz = pcm_rate(pitch);
    if (v->hw != NO_HW) rt_voice_rate(v->hw, v->hz);
    return 0;
}

/* @abi emulated */
int prg32_audio_release_sample(uint16_t id) {
    uint8_t i;
    int stopped = 0;
    if (id >= AS || !ok()) return -1;
    for (i = 0; i < AV; ++i)
        if (A.v[i].active && !A.v[i].synth && !A.v[i].mod && A.v[i].sample_id == id) {
            voice_end(i);
            ++stopped;
        }
    memset(&A.s[id], 0, sizeof A.s[id]);
    return stopped;
}

/* ---- tracker ---- */

/* @abi emulated */
void prg32_audio_play_track(uint16_t id) {
    if (!ok() || id >= AT || !A.track_n[id]) return;
    mod_stop_now();
    A.tr_active = 1;
    A.tr_id = id;
    A.tr_index = A.tr_accum = A.tr_delta = 0;
}

/* @abi emulated */
void prg32_audio_stop_track(void) { A.tr_active = 0; }

/* @abi emulated */
void prg32_audio_set_tempo(uint16_t bpm) {
    if (!ok()) return;
    A.tempo = bpm < 30 ? 30 : bpm > 300 ? 300 : bpm;
}

static void track_event(const uint8_t *e) {
    uint8_t a0 = e[2], a1 = e[3], c;
    switch (e[1]) {
    case PRG32_AUDIO_CMD_NOTE_ON:
        c = (uint8_t)(a0 % TRACK_CH);
        note_start(c, c, a1, mixvol(PRG32_AUDIO_BUS_MUSIC)[c], chan_pan(c, PRG32_AUDIO_BUS_MUSIC),
                   PRG32_AUDIO_BUS_MUSIC);
        break;
    case PRG32_AUDIO_CMD_NOTE_OFF:
        if (a0 < TRACK_CH) {
            if (!A.v[a0].active || may_cut(a0, PRG32_AUDIO_BUS_MUSIC)) note_off_now(a0);
            else ++A.loss[PRG32_AUDIO_LOSS_RESERVED];
        }
        break;
    case PRG32_AUDIO_CMD_SET_VOLUME:
        if (a0 < TRACK_CH) {
            mixvol(PRG32_AUDIO_BUS_MUSIC)[a0] = a1;
            hw_update_volume(a0);
        }
        break;
    case PRG32_AUDIO_CMD_SET_PAN:
        if (a0 < TRACK_CH) set_pan_bus(a0, (int8_t)a1, PRG32_AUDIO_BUS_MUSIC);
        break;
    case PRG32_AUDIO_CMD_SET_TEMPO:
        prg32_audio_set_tempo(a0 ? a0 : 120);
        break;
    case PRG32_AUDIO_CMD_PLAY_SAMPLE:
        start_voice(-1, a0, a1, PITCH_BASE, 0, 0, 60, PRG32_AUDIO_BUS_MUSIC);
        break;
    default:
        break;
    }
}

static void tracker_step(void) {
    uint16_t steps = 0;
    const uint8_t *e;
    uint32_t tick;
    if (A.tr_id >= AT || !A.track_n[A.tr_id]) {
        A.tr_active = 0;
        return;
    }
    ++A.tr_accum;
    while (A.tr_active) {
        if (A.tr_delta) {
            tick = 60000u / ((uint32_t)A.tempo * 4u);
            if (A.tr_accum < tick) break;
            A.tr_accum -= tick;
            --A.tr_delta;
            continue;
        }
        if (steps++ >= 256u) break;
        if (A.tr_index >= A.track_n[A.tr_id]) {
            A.tr_active = 0;
            break;
        }
        e = A.track_ev[A.tr_id] + A.tr_index++ * 4u;
        A.tr_delta = e[0];
        if (e[1] == PRG32_AUDIO_CMD_JUMP) {
            uint32_t t = ((uint32_t)e[3] << 8) | e[2];
            if (t < A.track_n[A.tr_id]) A.tr_index = t;
            else A.tr_active = 0;
        } else if (e[1] == PRG32_AUDIO_CMD_END) {
            A.tr_active = 0;
        } else {
            track_event(e);
        }
    }
}

/* ---- schedule ---- */

/* @abi emulated */
uint32_t prg32_audio_clock_ms(void) { return ok() ? A.clock : 0; }

static int schedule(sched_t *c) {
    uint8_t i;
    if (!ok()) return -1;
    if (A.q_count >= PRG32_AUDIO_SCHEDULE_SLOTS) {
        ++A.loss[PRG32_AUDIO_LOSS_QUEUE_FULL];
        return -1;
    }
    for (i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i)
        if (!A.q[i].used) {
            A.q[i] = *c;
            A.q[i].used = 1;
            A.q[i].order = A.q_order++;
            ++A.q_count;
            if ((int32_t)(c->due - A.clock) <= 0) ++A.loss[PRG32_AUDIO_LOSS_LATE];
            return 0;
        }
    return -1;
}

static sched_t *call(uint8_t kind, uint32_t at) {
    static sched_t c;
    memset(&c, 0, sizeof c);
    c.kind = kind;
    c.due = at;
    return &c;
}

/* @abi emulated */
int prg32_audio_note_at(uint32_t at, uint8_t channel, uint8_t instrument, uint8_t note,
                        uint8_t volume, uint32_t duration_ms) {
    sched_t *c = call(SK_NOTE, at);
    c->channel = channel;
    c->instrument = instrument;
    c->note = note;
    c->volume = volume;
    c->duration = duration_ms;
    return schedule(c);
}

/* @abi emulated */
int prg32_audio_note_off_at(uint32_t at, uint8_t channel) {
    sched_t *c = call(SK_OFF, at);
    c->channel = channel;
    return schedule(c);
}

/* @abi emulated */
int prg32_audio_play_sample_at(uint32_t at, uint16_t id, uint8_t volume, uint16_t pitch,
                               int8_t pan) {
    sched_t *c = call(SK_SAMPLE, at);
    c->sample_id = id;
    c->volume = volume;
    c->pitch = pitch;
    c->pan = pan;
    return schedule(c);
}

/* @abi emulated */
int prg32_audio_set_channel_volume_at(uint32_t at, uint8_t channel, uint8_t volume) {
    sched_t *c = call(SK_CHVOL, at);
    c->channel = channel;
    c->volume = volume;
    return schedule(c);
}

/* @abi emulated */
int prg32_audio_set_channel_pan_at(uint32_t at, uint8_t channel, int8_t pan) {
    sched_t *c = call(SK_CHPAN, at);
    c->channel = channel;
    c->pan = pan;
    return schedule(c);
}

/* @abi emulated */
int prg32_audio_set_bus_volume_at(uint32_t at, uint8_t bus, uint8_t volume) {
    sched_t *c = call(SK_BUSVOL, at);
    c->bus = bus;
    c->volume = volume;
    return schedule(c);
}

/* @abi emulated */
int prg32_audio_set_tempo_at(uint32_t at, uint16_t bpm) {
    sched_t *c = call(SK_TEMPO, at);
    c->bpm = bpm;
    return schedule(c);
}

static void schedule_run(void) {
    uint8_t i, n;
    sched_t *best, c;
    for (n = 0; n < PRG32_AUDIO_SCHEDULE_SLOTS && A.q_count; ++n) {
        best = 0;
        for (i = 0; i < PRG32_AUDIO_SCHEDULE_SLOTS; ++i) {
            sched_t *s = &A.q[i];
            if (!s->used || (int32_t)(s->due - A.clock) > 0) continue;
            if (!best || (int32_t)(s->due - best->due) < 0 ||
                (s->due == best->due && (int32_t)(s->order - best->order) < 0))
                best = s;
        }
        if (!best) return;
        c = *best;
        best->used = 0;
        --A.q_count;
        switch (c.kind) {
        case SK_NOTE: prg32_audio_note(c.channel, c.instrument, c.note, c.volume, c.duration); break;
        case SK_OFF: prg32_audio_note_off(c.channel); break;
        case SK_SAMPLE: prg32_audio_play_sample_pan(c.sample_id, c.volume, c.pitch, c.pan); break;
        case SK_CHVOL: prg32_audio_set_channel_volume(c.channel, c.volume); break;
        case SK_CHPAN: prg32_audio_set_channel_pan(c.channel, c.pan); break;
        case SK_BUSVOL: prg32_audio_set_bus_volume(c.bus, c.volume); break;
        default: prg32_audio_set_tempo(c.bpm); break;
        }
    }
}

/* ---- MOD ---- */

#define MOD_HDR 1084u
#define MOD_CH 8u

#ifdef __CC65__
#pragma bss-name (push, "HIBSS2")
#endif
static struct {
    uint8_t active, loop, channels, speed, bpm, tick, song_length, restart, row, order;
    uint8_t brk, brk_row, jump, jump_order;
    const uint8_t *data, *orders, *patterns;
    uint32_t accum;
    smp_t smp[31];
    uint8_t svol[31];
    struct {
        uint8_t sample, volume, effect, param, cut;
        uint16_t period, porta_target;
        int8_t pan;
    } ch[MOD_CH];
} M;
#ifdef __CC65__
#pragma bss-name (pop)
#endif

static void mod_stop_now(void) {
    uint8_t c;
    if (!M.active) return;
    for (c = 0; c < M.channels; ++c)
        if (A.v[c].active && A.v[c].mod) voice_end(c);
    M.active = 0;
}

static uint8_t tag_channels(const uint8_t *t) {
    if (!memcmp(t, "M.K.", 4) || !memcmp(t, "M!K!", 4) || !memcmp(t, "FLT4", 4) ||
        !memcmp(t, "4CHN", 4))
        return 4;
    if (t[1] == 'C' && t[2] == 'H' && t[3] == 'N' && t[0] >= '1' && t[0] <= '9')
        return (uint8_t)(t[0] - '0');
    if (t[2] == 'C' && (t[3] == 'H' || t[3] == 'N') && t[0] >= '1' && t[0] <= '3' && t[1] >= '0' &&
        t[1] <= '9')
        return (uint8_t)((t[0] - '0') * 10 + t[1] - '0');
    return 0;
}

static void mod_voice(uint8_t c, uint32_t offset) {
    smp_t *s;
    voice_t *v;
    uint32_t gen;
    if (!M.ch[c].sample || !M.ch[c].period) return;
    s = &M.smp[M.ch[c].sample - 1];
    if (!s->present || !channel_allowed(c, PRG32_AUDIO_BUS_MUSIC)) {
        if (s->present) ++A.loss[PRG32_AUDIO_LOSS_RESERVED];
        return;
    }
    v = &A.v[c];
    if (v->active && v->bus != PRG32_AUDIO_BUS_MUSIC) ++A.loss[PRG32_AUDIO_LOSS_OVERRIDDEN];
    if (v->hw != NO_HW) hw_free(c);
    gen = (v->generation + 1u) & GEN_MASK;
    memset(v, 0, sizeof *v);
    v->hw = NO_HW;
    v->generation = gen ? gen : 1u;
    if (offset >= s->length) return;
    v->active = 1;
    v->mod = 1;
    v->bus = PRG32_AUDIO_BUS_MUSIC;
    v->volume = (uint8_t)(M.ch[c].volume * 4u - (M.ch[c].volume == 64));
    v->pan = M.ch[c].pan;
    v->order = ++A.order;
    v->duration_left = v->release_left = -1;
    v->hz = 3546895u / (M.ch[c].period < 28u ? 28u : M.ch[c].period);
    v->smp = s;
    v->end_left = (s->flags & PRG32_AUDIO_SAMPLE_LOOP)
                      ? -1
                      : (int32_t)(((s->length - offset) * 1000u + v->hz - 1u) / v->hz);
    A.chvol[0][c] = 255;
    A.chpan[0][c] = v->pan;
    if (offset) {
        static smp_t tmp[MOD_CH];
        tmp[c] = *s;
        tmp[c].data += offset;
        tmp[c].length -= offset;
        if (tmp[c].flags & PRG32_AUDIO_SAMPLE_LOOP) {
            if (tmp[c].loop_start >= offset) tmp[c].loop_start -= offset;
            else tmp[c].loop_start = 0;
            tmp[c].loop_end -= offset;
        }
        v->smp = &tmp[c];
    }
    hw_sound(c);
}

static void mod_apply_period(uint8_t c) {
    voice_t *v = &A.v[c];
    if (v->active && v->mod) {
        v->hz = 3546895u / (M.ch[c].period < 28u ? 28u : M.ch[c].period);
        if (v->hw != NO_HW) rt_voice_rate(v->hw, v->hz);
    }
}

static void mod_apply_volume(uint8_t c) {
    voice_t *v = &A.v[c];
    if (v->active && v->mod) {
        v->volume = (uint8_t)(M.ch[c].volume * 4u - (M.ch[c].volume == 64));
        hw_update_volume(c);
    }
}

static void mod_row(void) {
    uint8_t c, pat = M.orders[M.order];
    const uint8_t *cell = M.patterns + ((uint32_t)pat * 64u + M.row) * M.channels * 4u;
    M.brk = M.jump = 0;
    for (c = 0; c < M.channels; ++c, cell += 4) {
        uint8_t smp = (uint8_t)((cell[0] & 0xf0u) | (cell[2] >> 4));
        uint16_t period = (uint16_t)(((cell[0] & 0x0fu) << 8) | cell[1]);
        uint8_t fx = (uint8_t)(cell[2] & 0x0fu), prm = cell[3];
        uint32_t offset = 0;
        M.ch[c].effect = fx;
        M.ch[c].param = prm;
        M.ch[c].cut = 0xff;
        if (smp && smp <= 31u) {
            M.ch[c].sample = smp;
            M.ch[c].volume = M.svol[smp - 1];
        }
        if (fx == 0xC) M.ch[c].volume = prm > 64 ? 64 : prm;
        if (fx == 0xE) {
            uint8_t x = prm & 15u;
            switch (prm >> 4) {
            case 0xA: M.ch[c].volume = M.ch[c].volume + x > 64 ? 64 : M.ch[c].volume + x; break;
            case 0xB: M.ch[c].volume = M.ch[c].volume > x ? M.ch[c].volume - x : 0; break;
            case 0xC: M.ch[c].cut = x; break;
            default: break;
            }
        }
        if (period) {
            if (fx == 3 || fx == 5) {
                M.ch[c].porta_target = period;
            } else {
                M.ch[c].period = period;
                if (fx == 9) offset = (uint32_t)prm << 8;
                mod_voice(c, offset);
            }
        }
        if (fx == 0xE) {
            uint8_t x = prm & 15u;
            if ((prm >> 4) == 1 && M.ch[c].period > 113u + x) M.ch[c].period -= x;
            if ((prm >> 4) == 2) M.ch[c].period = M.ch[c].period + x > 856u ? 856u : M.ch[c].period + x;
            mod_apply_period(c);
        }
        mod_apply_volume(c);
        if (fx == 0xB) {
            M.jump = 1;
            M.jump_order = prm;
        }
        if (fx == 0xD) {
            M.brk = 1;
            M.brk_row = (uint8_t)((prm >> 4) * 10u + (prm & 15u));
            if (M.brk_row > 63) M.brk_row = 0;
        }
        if (fx == 0xF && prm) {
            if (prm < 32) M.speed = prm;
            else M.bpm = prm;
        }
    }
}

static void mod_tick_effects(void) {
    uint8_t c;
    for (c = 0; c < M.channels; ++c) {
        uint8_t fx = M.ch[c].effect, p = M.ch[c].param;
        if (M.ch[c].cut == M.tick) {
            M.ch[c].volume = 0;
            mod_apply_volume(c);
        }
        if (fx == 0xA || fx == 5 || fx == 6) {
            uint8_t up = p >> 4, dn = p & 15u;
            if (up) M.ch[c].volume = M.ch[c].volume + up > 64 ? 64 : M.ch[c].volume + up;
            else M.ch[c].volume = M.ch[c].volume > dn ? M.ch[c].volume - dn : 0;
            mod_apply_volume(c);
        }
        if (fx == 1) {
            M.ch[c].period = M.ch[c].period > 113u + p ? M.ch[c].period - p : 113u;
            mod_apply_period(c);
        } else if (fx == 2) {
            M.ch[c].period = M.ch[c].period + p < 856u ? M.ch[c].period + p : 856u;
            mod_apply_period(c);
        } else if (fx == 3 && M.ch[c].porta_target) {
            uint16_t t = M.ch[c].porta_target;
            if (M.ch[c].period < t) M.ch[c].period = M.ch[c].period + p > t ? t : M.ch[c].period + p;
            else M.ch[c].period = M.ch[c].period > t + p ? M.ch[c].period - p : t;
            mod_apply_period(c);
        }
    }
}

static uint8_t mod_advance(void) {
    if (M.jump) {
        M.order = M.jump_order;
        M.row = M.brk ? M.brk_row : 0;
    } else if (M.brk) {
        ++M.order;
        M.row = M.brk_row;
    } else if (++M.row >= 64) {
        M.row = 0;
        ++M.order;
    }
    if (M.order >= M.song_length) {
        if (!M.loop) {
            mod_stop_now();
            return 0;
        }
        M.order = M.restart;
    }
    return 1;
}

static void mod_step(void) {
    M.accum += M.bpm;
    while (M.active && M.accum >= 2500u) {
        M.accum -= 2500u;
        if (++M.tick >= M.speed) {
            M.tick = 0;
            if (mod_advance()) mod_row();
        } else {
            mod_tick_effects();
        }
    }
}

/* @abi emulated: see the file comment for the effects played */
int prg32_audio_mod_play(const uint8_t *mod, uint32_t size, uint8_t flags) {
    uint8_t ch, highest = 0, s;
    uint32_t i, off, pat_size;
    if (!mod || !ok()) return PRG32_AUDIO_MOD_ERR_ARGS;
    mod_stop_now();
    A.tr_active = 0;
    memset(&M, 0, sizeof M);
    ch = size < MOD_HDR ? 0 : tag_channels(mod + 1080);
    if (!ch || !mod[950] || mod[950] > 128) return PRG32_AUDIO_MOD_ERR_FORMAT;
    for (i = 0; i < 128; ++i) {
        if (mod[952 + i] > 127) return PRG32_AUDIO_MOD_ERR_FORMAT;
        if (mod[952 + i] > highest) highest = mod[952 + i];
    }
    if (ch > AV || ch > MOD_CH) return PRG32_AUDIO_MOD_ERR_CHANNELS;
    pat_size = (uint32_t)ch * 256u;
    off = MOD_HDR + ((uint32_t)highest + 1u) * pat_size;
    if (off > size) return PRG32_AUDIO_MOD_ERR_TRUNCATED;
    for (s = 0; s < 31; ++s) {
        const uint8_t *h = mod + 20 + s * 30u;
        uint32_t len = (uint32_t)be16(h + 22) * 2u, ls = (uint32_t)be16(h + 26) * 2u,
                 ll = (uint32_t)be16(h + 28) * 2u;
        uint32_t avail = off < size ? size - off : 0, played = len < avail ? len : avail;
        smp_t *d = &M.smp[s];
        d->data = mod + (off < size ? off : size);
        d->fmt = 1;
        d->base_note = 60;
        if (ll > 2 && ls < played) {
            uint32_t le = ls + ll > played ? played : ls + ll;
            if (le > ls) {
                d->flags = PRG32_AUDIO_SAMPLE_LOOP;
                d->loop_start = ls;
                d->loop_end = le;
                played = le;
            }
        }
        d->length = played;
        d->present = played > 0;
        M.svol[s] = h[25] > 64 ? 64 : h[25];
        off += len;
    }
    M.song_length = mod[950];
    M.restart = mod[951] < M.song_length ? mod[951] : 0;
    M.orders = mod + 952;
    M.patterns = mod + MOD_HDR;
    M.data = mod;
    M.channels = ch;
    M.loop = (flags & PRG32_AUDIO_MOD_LOOP) != 0;
    M.speed = 6;
    M.bpm = 125;
    for (s = 0; s < ch; ++s) M.ch[s].pan = (int8_t)(((s & 3u) == 0 || (s & 3u) == 3) ? -32 : 32);
    M.active = 1;
    mod_row();
    return 0;
}

/* @abi emulated */
void prg32_audio_mod_stop(void) { mod_stop_now(); }

/* @abi emulated */
uint32_t prg32_audio_mod_position(void) {
    return M.active ? ((uint32_t)M.order << 8) | M.row : PRG32_AUDIO_MOD_STOPPED;
}

/* ---- the engine clock ---- */

static void voices_step(void) {
    uint8_t i;
    voice_t *v;
    for (i = 0; i < AV; ++i) {
        v = &A.v[i];
        if (!v->active) continue;
        if (v->duration_left > 0 && --v->duration_left == 0) {
            v->duration_left = -1;
            note_off_now(i);
            if (!v->active) continue;
        }
        if (v->release_left >= 0 && --v->release_left <= 0) {
            voice_end(i);
            continue;
        }
        if (v->end_left > 0 && --v->end_left == 0) voice_end(i);
        else if (v->fade_left > 0 && --v->fade_left == 0) {
            v->sustain = 0;
            hw_update_volume(i);
        }
    }
}

static uint8_t busy(void) {
    uint8_t i;
    if (A.tr_active || M.active || A.q_count) return 1;
    for (i = 0; i < AV; ++i)
        if (A.v[i].active &&
            (A.v[i].duration_left > 0 || A.v[i].release_left >= 0 || A.v[i].end_left > 0 ||
             A.v[i].fade_left > 0))
            return 1;
    return 0;
}

/* Advance the engine clock to prg32_ticks_ms(), a millisecond at a time while
 * anything is timed (at most 250 ms of catch-up per call). */
static void service(void) {
    uint32_t now = prg32_ticks_ms(), n = now - A.last_ticks;
    A.last_ticks = now;
    if (!A.ready) return;
    if (n > 250u) {
        A.clock += n - 250u;
        n = 250u;
    }
    while (n--) {
        ++A.clock;
        if (!busy()) {
            A.clock += n;
            break;
        }
        if (A.q_count) schedule_run();
        if (A.tr_active) tracker_step();
        if (M.active) mod_step();
        voices_step();
    }
}
