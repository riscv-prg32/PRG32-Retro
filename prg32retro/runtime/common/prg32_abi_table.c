/* The header of the PRG32 ABI table, for cartridges that read it (see
 * prg32_abi.h). Only the fields before the function pointers exist. */
#include "prg32.h"
#include "prg32_abi.h"

/* What this runtime provides: everything but Wi-Fi and multiplayer, whose
 * functions return the firmware's "not available" results (abi-coverage.md). */
#define RETRO_FEATURES (PRG32_FEATURE_AUDIO | PRG32_FEATURE_METRICS | PRG32_FEATURE_AUDIO_PLUS | \
    PRG32_FEATURE_KEYBOARD | PRG32_FEATURE_TILEMAP | PRG32_FEATURE_PLATFORMER | PRG32_FEATURE_SPRITES | \
    PRG32_FEATURE_SAVES | PRG32_FEATURE_AUDIO_PCM16 | PRG32_FEATURE_AUDIO_BUSES | \
    PRG32_FEATURE_AUDIO_SCHEDULE | PRG32_FEATURE_AUDIO_VOICES | PRG32_FEATURE_AUDIO_MOD | \
    PRG32_FEATURE_AUDIO_LONG_SAMPLES | PRG32_FEATURE_AUDIO_MOD_EXTENDED | PRG32_FEATURE_AUDIO_MIX | \
    PRG32_FEATURE_AUDIO_HANDLES | PRG32_FEATURE_READ_KEY | PRG32_FEATURE_READ_MOUSE | \
    PRG32_FEATURE_AUDIO_MOD_INVERT_LOOP)

typedef struct {
    uint32_t magic;
    uint16_t abi_major;
    uint16_t abi_minor;
    uint16_t struct_size;
    uint16_t fn_count;
    uint32_t abi_hash;
    uint32_t provided_features;
} retro_abi_header_t;

static const retro_abi_header_t retro_abi_header = {
    PRG32_ABI_MAGIC, 1u, 17u, (uint16_t)sizeof(retro_abi_header_t), 0u, 0u, RETRO_FEATURES
};

const prg32_abi_table_t *__prg32_abi = (const prg32_abi_table_t *)(const void *)&retro_abi_header;
