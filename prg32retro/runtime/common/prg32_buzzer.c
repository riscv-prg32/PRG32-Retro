/*
 * The PRG32 buzzer calls (components/prg32/prg32_audio.c of PRG32, MIT).
 *
 * The firmware's prg32_buzzer_tone blocks for the tone's duration. That is
 * the default here too (rt_buzzer_blocking = 1, finding A4); a build with
 * --buzzer async starts the tone on the last hardware voice and returns at
 * once, which keeps a 30 fps game loop at speed. The buzzer bypasses the
 * audio engine, as the firmware's LEDC buzzer does.
 */
#include "rt.h"

static uint8_t buzzer_voice(void) { return (uint8_t)(rt_voice_count - 1u); }

/* @abi native: pulse wave on the last hardware voice; blocking as the firmware by default */
void prg32_buzzer_tone(uint32_t hz, uint32_t ms, uint16_t duty) {
    uint8_t vol;
    if (!hz || !ms) return;
    if (duty > 1023u) duty = 1023u;
    /* LEDC duty d of 1023 is a pulse of that width; loudest at 512. */
    vol = (uint8_t)(duty > 512u ? (1023u - duty) / 8u : duty / 8u);
    if (duty && vol < 8u) vol = 8u;
    rt_voice_tone(buzzer_voice(), hz, RT_WAVE_PULSE, vol, 0, ms);
    if (rt_buzzer_blocking) {
        rt_wait_ms(ms);
        rt_voice_off(buzzer_voice());
    }
}

/* @abi native */
void prg32_buzzer_play_notes(const prg32_note_t *notes, size_t count) {
    size_t i;
    uint8_t was = rt_buzzer_blocking;
    if (!notes) return;
    rt_buzzer_blocking = 1;    /* a melody waits between its notes on the firmware too */
    for (i = 0; i < count; ++i) {
        if (!notes[i].frequency_hz) rt_wait_ms(notes[i].duration_ms);
        else prg32_buzzer_tone(notes[i].frequency_hz, notes[i].duration_ms, 512);
    }
    rt_buzzer_blocking = was;
}

/* @abi native: unsigned 8-bit PCM (an approximation on the SID) */
void prg32_buzzer_sample_u8(const uint8_t *samples, size_t count, uint32_t rate) {
    if (!samples || !count || !rate) return;
    rt_voice_pcm(buzzer_voice(), samples, count, 0, 0, rate, 64, 0, 0);
    if (rt_buzzer_blocking) {
        rt_wait_ms((uint32_t)(((uint32_t)count * 1000u + rate - 1u) / rate));
        rt_voice_off(buzzer_voice());
    }
}
