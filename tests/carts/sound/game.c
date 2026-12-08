#include "prg32.h"
static uint32_t t0; static int phase;
void snd_init(void) { t0 = prg32_ticks_ms(); prg32_buzzer_tone(440, 1500, 512); }
void snd_update(void) {
    if (phase == 0 && prg32_ticks_ms() - t0 > 2000) { phase = 1; prg32_audio_note(1, 0, 81, 255, 1500); } /* A5 = 880 Hz */
}
void snd_draw(void) { prg32_gfx_clear(PRG32_COLOR_BLACK); prg32_gfx_text8(8, 8, "SOUND", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK); }
