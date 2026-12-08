/*
 * Cartridge saves (PRG32 save ABI, components/prg32/prg32_save.c of PRG32,
 * MIT) on the target's store: a disk file per slot on the C64, a RAM store
 * on the Amiga after the hardware takeover, a directory on the host.
 *
 * Kept from the firmware: nine slots, the argument checks and error codes,
 * a write equal to the stored save succeeds without writing, a changed write
 * less than PRG32_SAVE_MIN_INTERVAL_MS after the slot's last changed write is
 * refused with PRG32_SAVE_ERR_BUSY, the sequence counts every committed
 * write, the timestamp is 0 (no wall clock). Different: the largest save is
 * what one store record holds (rt_store_max less the 16-byte header), and a
 * larger write returns PRG32_SAVE_ERR_FULL.
 *
 * Record layout, little-endian on every machine: magic "PS", version 1,
 * pad, size u32, schema u32, sequence u32 (16 bytes), then the payload.
 */
#include <string.h>
#include "rt.h"

#define HDR 16u

static uint32_t seq_next;
static uint8_t seq_known;
static uint8_t written[PRG32_SAVE_SLOT_COUNT];
static uint32_t written_ms[PRG32_SAVE_SLOT_COUNT];

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* The slot's header in h; 0, or PRG32_SAVE_ERR_NOT_FOUND. */
static int header(uint8_t slot, uint8_t *h) {
    int32_t n = rt_store_read(slot, 0, h, HDR);
    if (n < (int32_t)HDR || h[0] != 'P' || h[1] != 'S' || h[2] != 1 ||
        get32(h + 4) != (uint32_t)n - HDR)
        return PRG32_SAVE_ERR_NOT_FOUND;
    return 0;
}

static uint32_t next_sequence(void) {
    uint8_t h[HDR];
    uint8_t s;
    if (!seq_known) {
        seq_known = 1;
        for (s = 0; s < PRG32_SAVE_SLOT_COUNT; ++s)
            if (!header(s, h) && get32(h + 12) > seq_next) seq_next = get32(h + 12);
    }
    return ++seq_next;
}

static uint32_t max_payload(void) {
    uint32_t m = rt_store_max > HDR ? rt_store_max - HDR : 0;
    return m < PRG32_SAVE_MAX_SIZE ? m : PRG32_SAVE_MAX_SIZE;
}

static int same_as_stored(uint8_t slot, uint32_t schema, const uint8_t *data, uint32_t size) {
    uint8_t h[HDR], chunk[32];
    uint32_t done, n;
    if (header(slot, h) || get32(h + 4) != size || get32(h + 8) != schema) return 0;
    for (done = 0; done < size; done += n) {
        n = size - done < sizeof chunk ? size - done : sizeof chunk;
        if (rt_store_read(slot, (uint16_t)(HDR + done), chunk, (uint16_t)n) < 0 ||
            memcmp(chunk, data + done, n))
            return 0;
    }
    return 1;
}

/* @abi emulated: see the file comment for the size limit */
int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size) {
    uint8_t h[HDR];
    uint32_t now;
    if (slot >= PRG32_SAVE_SLOT_COUNT || size > PRG32_SAVE_MAX_SIZE || (size && !data))
        return PRG32_SAVE_ERR_INVALID;
    if (same_as_stored((uint8_t)slot, schema, (const uint8_t *)data, size)) return 0;
    now = prg32_ticks_ms();
    if (written[slot] && now - written_ms[slot] < PRG32_SAVE_MIN_INTERVAL_MS)
        return PRG32_SAVE_ERR_BUSY;
    if (size > max_payload()) return PRG32_SAVE_ERR_FULL;
    h[0] = 'P';
    h[1] = 'S';
    h[2] = 1;
    h[3] = 0;
    put32(h + 4, size);
    put32(h + 8, schema);
    put32(h + 12, next_sequence());
    if (rt_store_write((uint8_t)slot, h, HDR, (const uint8_t *)data, (uint16_t)size))
        return PRG32_SAVE_ERR_IO;
    written[slot] = 1;
    written_ms[slot] = now;
    return 0;
}

/* @abi emulated */
int prg32_save_delete(uint32_t slot) {
    uint8_t h[HDR];
    if (slot >= PRG32_SAVE_SLOT_COUNT) return PRG32_SAVE_ERR_INVALID;
    if (header((uint8_t)slot, h)) return 0;
    return rt_store_delete((uint8_t)slot) ? PRG32_SAVE_ERR_IO : 0;
}

/* @abi emulated */
int prg32_save_read(uint32_t slot, void *buffer, uint32_t capacity) {
    uint8_t h[HDR];
    uint32_t size;
    if (slot >= PRG32_SAVE_SLOT_COUNT || (capacity && !buffer)) return PRG32_SAVE_ERR_INVALID;
    if (header((uint8_t)slot, h)) return PRG32_SAVE_ERR_NOT_FOUND;
    size = get32(h + 4);
    if (size > capacity) return PRG32_SAVE_ERR_TOO_SMALL;
    if (size && rt_store_read((uint8_t)slot, HDR, (uint8_t *)buffer, (uint16_t)size) < 0)
        return PRG32_SAVE_ERR_IO;
    return (int)size;
}

/* @abi emulated */
int prg32_save_exists(uint32_t slot) {
    uint8_t h[HDR];
    if (slot >= PRG32_SAVE_SLOT_COUNT) return PRG32_SAVE_ERR_INVALID;
    return header((uint8_t)slot, h) == 0;
}

/* @abi emulated */
int prg32_save_size(uint32_t slot) {
    uint8_t h[HDR];
    if (slot >= PRG32_SAVE_SLOT_COUNT) return PRG32_SAVE_ERR_INVALID;
    if (header((uint8_t)slot, h)) return PRG32_SAVE_ERR_NOT_FOUND;
    return (int)get32(h + 4);
}

/* @abi emulated: timestamp is always 0, as on the firmware */
int prg32_save_info(uint32_t slot, prg32_save_info_t *info) {
    uint8_t h[HDR];
    if (slot >= PRG32_SAVE_SLOT_COUNT || !info) return PRG32_SAVE_ERR_INVALID;
    if (header((uint8_t)slot, h)) return PRG32_SAVE_ERR_NOT_FOUND;
    info->size = get32(h + 4);
    info->schema = get32(h + 8);
    info->sequence = get32(h + 12);
    info->timestamp = 0;
    return 0;
}

/* @abi emulated: max_size is this machine's record limit */
int prg32_save_caps(prg32_save_caps_t *caps) {
    uint8_t h[HDR];
    uint8_t s;
    uint32_t used = 0, total;
    if (!caps) return PRG32_SAVE_ERR_INVALID;
    for (s = 0; s < PRG32_SAVE_SLOT_COUNT; ++s)
        if (!header(s, h)) used += HDR + get32(h + 4);
    total = (uint32_t)rt_store_max * PRG32_SAVE_SLOT_COUNT;
    caps->slot_count = PRG32_SAVE_SLOT_COUNT;
    caps->max_size = max_payload();
    caps->app_quota = total < PRG32_SAVE_APP_QUOTA ? total : PRG32_SAVE_APP_QUOTA;
    caps->app_used = used;
    caps->free_bytes = used < total ? total - used : 0;
    return 0;
}
