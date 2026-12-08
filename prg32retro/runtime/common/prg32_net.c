/*
 * The PRG32 services that need a network or a cartridge store, as they
 * answer on these machines: no Wi-Fi, no multiplayer server, one cartridge.
 * Return values are those of a PRG32 firmware built without Wi-Fi
 * (components/prg32/prg32_wifi.c, prg32_multiplayer.c, prg32_cart.c of
 * PRG32, MIT), so a cartridge's offline paths run unchanged. Local high
 * scores are in prg32_score.c, the performance broker in prg32_perf.c.
 */
#include <string.h>
#include "rt.h"

/* ---- Wi-Fi ---- */

/* @abi fallback: no network hardware; accepted and ignored, as firmware without Wi-Fi */
int prg32_wifi_start_mode(const prg32_wifi_config_t *config) {
    (void)config;
    return 0;
}
/* @abi fallback: always PRG32_WIFI_MODE_OFF */
prg32_wifi_mode_t prg32_wifi_current_mode(void) { return PRG32_WIFI_MODE_OFF; }
/* @abi fallback: "-" (no address) */
const char *prg32_wifi_current_ip(void) { return "-"; }
/* @abi fallback: "" (no network) */
const char *prg32_wifi_current_ssid(void) { return ""; }
/* @abi fallback: never requested */
int prg32_wifi_setup_requested(void) { return 0; }

static void notice(const char *title, const char *line) {
    uint32_t until = prg32_ticks_ms() + 2000u;
    prg32_input_wait_released(PRG32_INPUT_BUTTONS_MASK);
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, title, PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 32, line, PRG32_COLOR_YELLOW, PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 184, "A / B BACK", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    rt_show_frame();
    while ((int32_t)(prg32_ticks_ms() - until) < 0 &&
           !(prg32_input_read_menu() & (PRG32_BTN_A | PRG32_BTN_B)))
        rt_idle();
    prg32_input_wait_released(PRG32_INPUT_BUTTONS_MASK);
}

/* @abi fallback: shows "WIFI NOT AVAILABLE" and returns -1, as firmware without Wi-Fi */
int prg32_wifi_setup_run(void) {
    notice("WIFI SETUP", "WIFI NOT AVAILABLE");
    return -1;
}

/* ---- Multiplayer (offline stub semantics) ---- */

static struct {
    uint8_t joined;
    prg32_player_state_t local;
} mp;

/* @abi fallback: no network; state reset only */
void prg32_multiplayer_init(void) { memset(&mp, 0, sizeof mp); }
/* @abi fallback: always false */
bool prg32_multiplayer_available(void) { return false; }

/* @abi fallback: joins a local session of one player (the firmware's offline stub) */
int prg32_multiplayer_join(const char *signature, uint32_t flags) {
    (void)flags;
    if (!signature || !signature[0] || strlen(signature) > 64) return -1;
    mp.joined = 1;
    mp.local.player_id = 1;
    return 0;
}

/* @abi fallback: leaves the local session */
int prg32_multiplayer_leave(void) {
    memset(&mp, 0, sizeof mp);
    return 0;
}

/* @abi fallback: no peers to prune */
void prg32_multiplayer_tick(void) {}

/* @abi fallback: 1 when joined, else 0 */
uint32_t prg32_multiplayer_local_player_id(void) { return mp.joined ? 1u : 0u; }

/* @abi fallback: kept locally, never sent */
int prg32_multiplayer_set_local_state(int16_t x, int16_t y, uint16_t sprite, uint16_t flags) {
    if (!mp.joined) return -1;
    mp.local.x = x;
    mp.local.y = y;
    mp.local.sprite = sprite;
    mp.local.flags = flags;
    ++mp.local.frame;
    mp.local.last_seen_ms = prg32_ticks_ms();
    return 0;
}

/* @abi fallback: kept locally, never sent */
int prg32_multiplayer_set_input(uint32_t input) {
    if (!mp.joined) return -1;
    mp.local.input = input & PRG32_INPUT_BUTTONS_MASK;
    return 0;
}

/* @abi fallback: always 0 peers */
int prg32_multiplayer_get_peer_count(void) { return 0; }

/* @abi fallback: no peers; -1 */
int prg32_multiplayer_get_peer(int index, prg32_player_state_t *out) {
    (void)index;
    (void)out;
    return -1;
}

/* ---- Cartridge slots: one cartridge, the one running ---- */

/* @abi fallback: one cartridge per disk; selecting a slot fails with -1 */
int prg32_cart_select_slot(uint8_t slot) {
    (void)slot;
    return -1;
}
/* @abi fallback: no stored default; -1 */
int prg32_cart_default_slot(void) { return -1; }
/* @abi fallback: no cartridge store; -1 */
int prg32_cart_set_default_slot(int slot) {
    (void)slot;
    return -1;
}
/* @abi fallback: no default cartridge; -1 */
int prg32_cart_select_default(void) { return -1; }
/* @abi fallback: no stored cartridges; 0 */
int prg32_cart_stored_count(void) { return 0; }

/* @abi fallback: fills the slot name and reports every slot empty */
int prg32_cart_get_slot_info(uint8_t slot, prg32_cart_info_t *info) {
    if (!info || slot >= 8) return -1;
    memset(info, 0, sizeof *info);
    memcpy(info->slot_name, "cart0", 6);
    info->slot_name[4] = (char)('0' + slot);
    info->slot = slot;
    return 0;
}
