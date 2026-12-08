/* prg32_abi.h for PRG32-retro: feature bits and the ABI table layout of the
 * PRG32 cartridge ABI (components/prg32/include/prg32_abi.h, MIT). The
 * function indices are in prg32_abi_index.h, generated from prg32_abi.json. */
#ifndef PRG32_ABI_H
#define PRG32_ABI_H
#include <stdint.h>
#include "prg32_abi_index.h"
#define PRG32_ABI_MAGIC 0x49424150u
#define PRG32_FEATURE_AUDIO (1u << 0)
#define PRG32_FEATURE_WIFI (1u << 1)
#define PRG32_FEATURE_MULTIPLAYER (1u << 2)
#define PRG32_FEATURE_METRICS (1u << 3)
#define PRG32_FEATURE_AUDIO_PLUS (1u << 4)
#define PRG32_FEATURE_KEYBOARD (1u << 5)
#define PRG32_FEATURE_TILEMAP (1u << 6)
#define PRG32_FEATURE_PLATFORMER (1u << 7)
#define PRG32_FEATURE_SPRITES (1u << 8)
#define PRG32_FEATURE_SAVES (1u << 9)
#define PRG32_FEATURE_AUDIO_PCM16 (1u << 10)
#define PRG32_FEATURE_AUDIO_BUSES (1u << 11)
#define PRG32_FEATURE_AUDIO_SCHEDULE (1u << 12)
#define PRG32_FEATURE_AUDIO_VOICES (1u << 13)
#define PRG32_FEATURE_AUDIO_MOD (1u << 14)
#define PRG32_FEATURE_AUDIO_LONG_SAMPLES (1u << 15)
#define PRG32_FEATURE_AUDIO_MOD_EXTENDED (1u << 16)
#define PRG32_FEATURE_AUDIO_MIX (1u << 17)
#define PRG32_FEATURE_AUDIO_HANDLES (1u << 18)
#define PRG32_FEATURE_READ_KEY (1u << 19)
#define PRG32_FEATURE_READ_MOUSE (1u << 20)
#define PRG32_FEATURE_SAVE_MIN_INTERVAL (1u << 21)
#define PRG32_FEATURE_AUDIO_MOD_INVERT_LOOP (1u << 22)

typedef struct prg32_abi_table {
    uint32_t magic;
    uint16_t abi_major;
    uint16_t abi_minor;
    uint16_t struct_size;
    uint16_t fn_count;
    uint32_t abi_hash;
    uint32_t provided_features;
    const void *functions[PRG32_ABI_FN_COUNT];
} prg32_abi_table_t;

/* PRG32-retro: cartridges built from source reach the runtime by direct
 * calls, not through the table. __prg32_abi (common/prg32_abi_table.c) is
 * there for those that read the header, typically provided_features to see
 * whether an optional service exists: its fn_count is 0 and it has no
 * function pointers, so linking it does not pull in the whole runtime. */
extern const prg32_abi_table_t *__prg32_abi;
#endif
