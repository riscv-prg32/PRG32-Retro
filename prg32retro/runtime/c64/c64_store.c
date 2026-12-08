/*
 * PRG32-retro C64 saves: one sequential file per slot ("PRG32.S<n>") on the
 * drive the game was loaded from, through the KERNAL, which is banked in
 * (and the raster interrupt held off) only for the transfer. A separate
 * object, so games without saves do not link the KERNAL file calls.
 */
#include <cbm.h>
#include "rt.h"

#define POKE(a, v) (*(volatile unsigned char *)(a) = (v))
#define PEEK(a) (*(volatile unsigned char *)(a))

const uint16_t rt_store_max = 16384u + 16u;
const uint8_t rt_store_persistent = 1;
static char store_name[24];

static void kernal_on(void) {
    __asm__("sei");
    POKE(0xD01A, 0);              /* no raster interrupt while the ROM vectors are in */
    POKE(0xD019, 0xFF);
    POKE(0x01, 0x36);             /* KERNAL in, BASIC out, I/O */
}

static void kernal_off(void) {
    __asm__("sei");
    POKE(0x01, 0x35);
    POKE(0xD019, 0xFF);
    POKE(0xD01A, 1);
    __asm__("cli");
}

static unsigned char drive_of(void) {
    unsigned char d = PEEK(0xBA);          /* the drive the game was loaded from */
    return d >= 8 && d < 31 ? d : 8;
}

static void name_for(uint8_t slot, const char *mode) {
    /* "@0:PRG32.Sn,S,W" style names; the game's disk holds one game. */
    char *p = store_name;
    const char *s;
    if (mode[0] == 'w') {
        *p++ = '@';
        *p++ = '0';
        *p++ = ':';
    }
    for (s = "PRG32.S"; *s; ++s) *p++ = *s;
    *p++ = (char)('0' + slot);
    *p++ = ',';
    *p++ = 'S';
    *p++ = ',';
    *p++ = (char)(mode[0] == 'w' ? 'W' : 'R');
    *p = 0;
}

int32_t rt_store_read(uint8_t slot, uint16_t offset, uint8_t *buf, uint16_t cap) {
    int32_t total = -1;
    int n;
    uint8_t chunk[32];
    name_for(slot, "r");
    kernal_on();
    if (cbm_open(2, drive_of(), 2, store_name) == 0) {
        total = 0;
        while ((n = cbm_read(2, chunk, sizeof chunk)) > 0) {
            uint16_t i;
            for (i = 0; i < (uint16_t)n; ++i, ++total)
                if ((uint32_t)total >= offset && (uint32_t)total < (uint32_t)offset + cap)
                    buf[total - offset] = chunk[i];
        }
        if (n < 0 || (total == 0 && (cbm_k_readst() & 0x80))) total = -1;
        cbm_close(2);
    }
    kernal_off();
    return total;
}

int rt_store_write(uint8_t slot, const uint8_t *head, uint16_t hlen, const uint8_t *data,
                   uint16_t len) {
    int rc = -1;
    if ((uint32_t)hlen + len > rt_store_max) return -1;
    name_for(slot, "w");
    kernal_on();
    if (cbm_open(2, drive_of(), 2, store_name) == 0) {
        rc = 0;
        if (hlen && cbm_write(2, head, hlen) != (int)hlen) rc = -1;
        if (len && cbm_write(2, data, len) != (int)len) rc = -1;
        cbm_close(2);
    }
    kernal_off();
    return rc;
}

int rt_store_delete(uint8_t slot) {
    char cmd[16];
    int rc;
    char *p = cmd;
    const char *s;
    for (s = "S0:PRG32.S"; *s; ++s) *p++ = *s;
    *p++ = (char)('0' + slot);
    *p = 0;
    kernal_on();
    rc = cbm_open(15, drive_of(), 15, cmd) == 0 ? 0 : -1;
    cbm_close(15);
    kernal_off();
    return rc;
}

