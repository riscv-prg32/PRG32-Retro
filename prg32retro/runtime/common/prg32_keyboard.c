/*
 * On-screen keyboard and text input for PRG32-retro, after the PRG32 firmware
 * (MIT, Copyright (c) 2026 Raffaele Montella). Split from the UI module so
 * that the C64 linker pulls in only what a game calls.
 */
#include <string.h>
#include "rt.h"

/* ---- On-screen keyboard ----
 * A 12-column grid of the printable ASCII characters (page 0 lower case,
 * page 1 upper case and symbols) and a command row SPACE DEL SHIFT OK.
 * The d-pad moves, A types, B deletes (B on an empty buffer cancels),
 * START finishes; keys typed on the machine's own keyboard (prg32_read_key)
 * are accepted too. */

#define KB_COLS 12
#define KB_CHARS 48
static const char kb_page[2][KB_CHARS + 1] = {
    "abcdefghijklmnopqrstuvwxyz0123456789.,-_!?:;'/@#",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ()[]{}<>+=*&%$^~\"\\|`"
};
#define KB_CMDS 4
#define KB_KEYS (KB_CHARS + KB_CMDS)

static int kb_edge(uint32_t now, uint32_t last, uint32_t m) { return (now & m) && !(last & m); }

/* @abi emulated */
void prg32_keyboard_init(prg32_keyboard_t *k, char *buffer, size_t capacity) {
    if (!k) return;
    memset(k, 0, sizeof *k);
    k->buffer = buffer;
    k->capacity = capacity;
    if (buffer && capacity) {
        k->length = strlen(buffer);
        if (k->length >= capacity) {
            k->length = capacity - 1;
            buffer[k->length] = 0;
        }
    }
}

static void kb_type(prg32_keyboard_t *k, char c) {
    if (k->buffer && k->length + 1 < k->capacity) {
        k->buffer[k->length++] = c;
        k->buffer[k->length] = 0;
    }
}

static void kb_delete(prg32_keyboard_t *k) {
    if (k->length) k->buffer[--k->length] = 0;
}

/* @abi emulated */
int prg32_keyboard_update(prg32_keyboard_t *k, uint32_t in) {
    uint32_t last;
    uint16_t key;
    int c;
    if (!k || k->done || k->cancelled) return k ? 1 : 0;
    last = k->last_input;
    k->last_input = in;
    while ((key = rt_key()) != 0) {
        if (key == PRG32_KEY_ENTER) { k->done = 1; return 1; }
        if (key == PRG32_KEY_ESCAPE) { k->cancelled = 1; return 1; }
        if (key == PRG32_KEY_BACKSPACE || key == PRG32_KEY_DELETE) kb_delete(k);
        else if (key >= 32 && key < 127) kb_type(k, (char)key);
    }
    c = k->cursor;
    if (kb_edge(in, last, PRG32_BTN_LEFT)) c = c == 0 ? KB_KEYS - 1 : c - 1;
    if (kb_edge(in, last, PRG32_BTN_RIGHT)) c = c + 1 >= KB_KEYS ? 0 : c + 1;
    if (kb_edge(in, last, PRG32_BTN_UP)) c = c >= KB_COLS ? c - KB_COLS : c + KB_CHARS;
    if (kb_edge(in, last, PRG32_BTN_DOWN)) c = c + KB_COLS < KB_KEYS ? c + KB_COLS : c % KB_COLS;
    if (c >= KB_KEYS) c = KB_KEYS - 1;
    k->cursor = (uint8_t)c;
    k->page = k->shift;
    if (kb_edge(in, last, PRG32_BTN_START)) {
        k->done = 1;
        return 1;
    }
    if (kb_edge(in, last, PRG32_BTN_B)) {
        if (!k->length) {
            k->cancelled = 1;
            return 1;
        }
        kb_delete(k);
    }
    if (kb_edge(in, last, PRG32_BTN_A)) {
        if (c < KB_CHARS) kb_type(k, kb_page[k->shift & 1][c]);
        else if (c == KB_CHARS) kb_type(k, ' ');
        else if (c == KB_CHARS + 1) kb_delete(k);
        else if (c == KB_CHARS + 2) k->shift ^= 1;
        else {
            k->done = 1;
            return 1;
        }
    }
    return 0;
}

/* @abi emulated */
void prg32_keyboard_draw(const prg32_keyboard_t *k, int x, int y) {
    static const char *const cmds[KB_CMDS] = {"SPC", "DEL", "SHF", "OK"};
    char s[2];
    int i, kx, ky, sel;
    uint16_t fg, bg;
    if (!k) return;
    prg32_gfx_rect(x, y, KB_COLS * 16 + 8, 8 * 2 + (KB_CHARS / KB_COLS + 1) * 12 + 8,
                   PRG32_COLOR_BLACK);
    prg32_gfx_text8(x + 4, y + 4, k->buffer ? (const char *)k->buffer : (const char *)"", PRG32_COLOR_WHITE,
                    PRG32_COLOR_BLACK);
    s[1] = 0;
    for (i = 0; i < KB_KEYS; ++i) {
        sel = i == k->cursor;
        fg = sel ? PRG32_COLOR_BLACK : PRG32_COLOR_WHITE;
        bg = sel ? PRG32_COLOR_YELLOW : PRG32_COLOR_BLACK;
        if (i < KB_CHARS) {
            kx = x + 4 + (i % KB_COLS) * 16;
            ky = y + 20 + (i / KB_COLS) * 12;
            s[0] = kb_page[k->shift & 1][i];
            prg32_gfx_text8(kx, ky, s, fg, bg);
        } else {
            kx = x + 4 + (i - KB_CHARS) * 48;
            ky = y + 20 + (KB_CHARS / KB_COLS) * 12;
            prg32_gfx_text8(kx, ky, cmds[i - KB_CHARS], fg, bg);
        }
    }
}

/* @abi emulated */
int prg32_text_input(char *buffer, size_t capacity, const char *title) {
    prg32_keyboard_t k;
    if (!buffer || !capacity) return -1;
    prg32_keyboard_init(&k, buffer, capacity);
    prg32_input_wait_released(PRG32_INPUT_BUTTONS_MASK);
    for (;;) {
        prg32_gfx_clear(PRG32_COLOR_BLACK);
        prg32_gfx_text8(8, 8, title ? title : (const char *)"ENTER TEXT", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
        prg32_keyboard_draw(&k, 56, 40);
        rt_show_frame();
        if (prg32_keyboard_update(&k, prg32_input_read_menu())) break;
        rt_wait_ms(33);
    }
    prg32_input_wait_released(PRG32_INPUT_BUTTONS_MASK);
    return k.cancelled ? -1 : (int)k.length;
}
