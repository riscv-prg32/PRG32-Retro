/* prg32_audio.h for PRG32-retro: the cartridge-visible part of the PRG32
 * audio engine header (components/prg32_audio/include/prg32_audio.h, MIT). */
#ifndef PRG32_AUDIO_H
#define PRG32_AUDIO_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define PRG32_AUDIO_PAN_LEFT (-64)
#define PRG32_AUDIO_PAN_CENTER 0
#define PRG32_AUDIO_PAN_RIGHT 63
#define PRG32_DEFAULT_INSTRUMENT_ID 0
#define PRG32_AUDIO_BLOCK_MAGIC "AUD0"
#define PRG32_AUDIO_BLOCK_VERSION 1
#define PRG32_AUDIO_SAMPLE_LOOP (1u << 0)
#define PRG32_AUDIO_SAMPLE_PCM16 (1u << 1)
#define PRG32_AUDIO_SAMPLE_INTERPOLATE (1u << 2)
#define PRG32_AUDIO_SYNTH_MARKER 0x8000u
#define PRG32_AUDIO_SYNTH_WAVE_TRIANGLE 0u
#define PRG32_AUDIO_SYNTH_WAVE_SAW 1u
#define PRG32_AUDIO_SYNTH_WAVE_PULSE 2u
#define PRG32_AUDIO_SYNTH_WAVE_NOISE 3u
#define PRG32_AUDIO_SYNTH_ID(waveform, pulse_width, cutoff, resonance) \
  ((uint16_t)(PRG32_AUDIO_SYNTH_MARKER | \
              (((uint16_t)(resonance) & 0x03u) << 10) | \
              (((uint16_t)(cutoff) & 0x0fu) << 6) | \
              (((uint16_t)(pulse_width) & 0x0fu) << 2) | \
              ((uint16_t)(waveform) & 0x03u)))
#define PRG32_AUDIO_SYNTH_TRI(cutoff, resonance) \
  PRG32_AUDIO_SYNTH_ID(PRG32_AUDIO_SYNTH_WAVE_TRIANGLE, 8, cutoff, resonance)
#define PRG32_AUDIO_SYNTH_SAW(cutoff, resonance) \
  PRG32_AUDIO_SYNTH_ID(PRG32_AUDIO_SYNTH_WAVE_SAW, 8, cutoff, resonance)
#define PRG32_AUDIO_SYNTH_PULSE(pulse_width, cutoff, resonance) \
  PRG32_AUDIO_SYNTH_ID(PRG32_AUDIO_SYNTH_WAVE_PULSE, pulse_width, cutoff, resonance)
#define PRG32_AUDIO_SYNTH_NOISE(cutoff, resonance) \
  PRG32_AUDIO_SYNTH_ID(PRG32_AUDIO_SYNTH_WAVE_NOISE, 8, cutoff, resonance)
#define PRG32_AUDIO_IS_SYNTH_ID(sample_id) \
  ((((uint16_t)(sample_id)) & PRG32_AUDIO_SYNTH_MARKER) != 0u)

typedef enum { PRG32_AUDIO_MODE_MONO = 1, PRG32_AUDIO_MODE_STEREO = 2 } prg32_audio_mode_t;
typedef enum {
  PRG32_AUDIO_CMD_NOTE_ON = 1,
  PRG32_AUDIO_CMD_NOTE_OFF = 2,
  PRG32_AUDIO_CMD_SET_VOLUME = 3,
  PRG32_AUDIO_CMD_SET_PAN = 4,
  PRG32_AUDIO_CMD_SET_TEMPO = 5,
  PRG32_AUDIO_CMD_PLAY_SAMPLE = 6,
  PRG32_AUDIO_CMD_JUMP = 7,
  PRG32_AUDIO_CMD_END = 255
} prg32_audio_command_t;
typedef struct {
  uint32_t sample_rate;
  prg32_audio_mode_t mode;
  uint8_t max_voices;
  int32_t gpio_bclk;
  int32_t gpio_lrclk;
  int32_t gpio_data;
  int32_t gpio_sd;
} prg32_audio_config_t;
typedef struct {
  uint32_t offset;
  uint32_t length;
  uint32_t loop_start;
  uint32_t loop_end;
  uint16_t base_note;
  uint8_t flags;
  uint8_t reserved;
} prg32_sample_desc_t;
typedef struct {
  uint16_t sample_id;
  uint8_t default_volume;
  int8_t default_pan;
  uint8_t attack;
  uint8_t decay;
  uint8_t sustain;
  uint8_t release;
} prg32_instrument_desc_t;
typedef struct {
  uint8_t delta_ticks;
  uint8_t command;
  uint8_t arg0;
  uint8_t arg1;
} prg32_audio_event_t;
typedef struct {
  uint32_t event_offset;
  uint32_t event_count;
} prg32_audio_track_desc_t;
typedef struct {
  uint8_t note;
  uint16_t duration_ms;
} prg32_midi_note_t;

#define PRG32_AUDIO_BUS_MUSIC 0u
#define PRG32_AUDIO_BUS_SFX 1u
#define PRG32_AUDIO_BUS_COUNT 2u
#define PRG32_AUDIO_LOSS_STOLEN 0u
#define PRG32_AUDIO_LOSS_OVERRIDDEN 1u
#define PRG32_AUDIO_LOSS_DROPPED 2u
#define PRG32_AUDIO_LOSS_LATE 3u
#define PRG32_AUDIO_LOSS_QUEUE_FULL 4u
#define PRG32_AUDIO_LOSS_RESERVED 5u
#define PRG32_AUDIO_LOSS_STALE 6u
#define PRG32_AUDIO_LOSS_KINDS 7u
#define PRG32_AUDIO_SCHEDULE_SLOTS 32u
#define PRG32_AUDIO_MIX_SHARED 0u
#define PRG32_AUDIO_MIX_PER_BUS 1u
#define PRG32_AUDIO_VOICE_ERR_STALE (-1)
#define PRG32_AUDIO_VOICE_ERR_RESERVED (-2)
#define PRG32_AUDIO_VOICE_ERR_KIND (-3)
#define PRG32_AUDIO_MOD_LOOP (1u << 0)
#define PRG32_AUDIO_MOD_ERR_ARGS (-1)
#define PRG32_AUDIO_MOD_ERR_FORMAT (-2)
#define PRG32_AUDIO_MOD_ERR_TRUNCATED (-3)
#define PRG32_AUDIO_MOD_ERR_SAMPLE (-4)
#define PRG32_AUDIO_MOD_ERR_CHANNELS (-5)
#define PRG32_AUDIO_MOD_STOPPED 0xffffffffu

bool prg32_audio_init(const prg32_audio_config_t *config);
void prg32_audio_shutdown(void);
prg32_audio_mode_t prg32_audio_get_mode(void);
int prg32_audio_play_sample(uint16_t sample_id, uint8_t volume, uint16_t pitch);
int prg32_audio_play_sample_pan(uint16_t sample_id, uint8_t volume, uint16_t pitch,
                                int8_t pan);
void prg32_audio_stop_channel(int channel);
void prg32_audio_stop_all(void);
void prg32_audio_note_on(uint8_t channel, uint8_t instrument, uint8_t note,
                         uint8_t volume);
void prg32_audio_note_on_pan(uint8_t channel, uint8_t instrument, uint8_t note,
                             uint8_t volume, int8_t pan);
void prg32_audio_play_track(uint16_t track_id);
void prg32_audio_stop_track(void);
void prg32_audio_set_tempo(uint16_t bpm);
void prg32_audio_set_master_volume(uint8_t volume);
void prg32_audio_set_channel_volume(uint8_t channel, uint8_t volume);
void prg32_audio_set_channel_pan(uint8_t channel, int8_t pan);
void prg32_audio_set_bus_volume(uint8_t bus, uint8_t volume);
void prg32_audio_set_channel_bus(uint8_t channel, uint8_t bus);
uint32_t prg32_audio_loss_count(uint8_t kind);
uint8_t prg32_audio_free_voices(void);
uint8_t prg32_audio_voice_count(void);
int prg32_audio_reserve_voices(uint8_t bus, uint8_t count);
uint8_t prg32_audio_bus_voices(uint8_t bus);
uint32_t prg32_audio_clock_ms(void);
int prg32_audio_note_at(uint32_t at_ms, uint8_t channel, uint8_t instrument,
                        uint8_t note, uint8_t volume, uint32_t duration_ms);
int prg32_audio_note_off_at(uint32_t at_ms, uint8_t channel);
int prg32_audio_play_sample_at(uint32_t at_ms, uint16_t sample_id, uint8_t volume,
                               uint16_t pitch, int8_t pan);
int prg32_audio_set_mix_mode(uint8_t mode);
int prg32_audio_set_channel_volume_at(uint32_t at_ms, uint8_t channel, uint8_t volume);
int prg32_audio_set_channel_pan_at(uint32_t at_ms, uint8_t channel, int8_t pan);
int prg32_audio_set_bus_volume_at(uint32_t at_ms, uint8_t bus, uint8_t volume);
int prg32_audio_set_tempo_at(uint32_t at_ms, uint16_t bpm);
int prg32_audio_play_sample_handle(uint16_t sample_id, uint8_t volume,
                                   uint16_t pitch, int8_t pan);
int prg32_audio_note_handle(uint8_t channel, uint8_t instrument, uint8_t note,
                            uint8_t volume, uint32_t duration_ms);
int prg32_audio_voice_playing(int handle);
int prg32_audio_voice_stop(int handle);
int prg32_audio_voice_release(int handle);
int prg32_audio_voice_set_volume(int handle, uint8_t volume);
int prg32_audio_voice_set_pan(int handle, int8_t pan);
int prg32_audio_voice_set_pitch(int handle, uint16_t pitch);
int prg32_audio_release_sample(uint16_t sample_id);
int prg32_audio_mod_play(const uint8_t *mod, uint32_t size, uint8_t flags);
void prg32_audio_mod_stop(void);
uint32_t prg32_audio_mod_position(void);
#ifdef __cplusplus
}
#endif
#endif
