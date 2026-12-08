#include <stdint.h>
#include "prg32.h"
/* prg32_audio_play_mod(0) in a comment is not a call; nor is a string: */
static const char *msg = "prg32_save_write(1)";
#define CLEAR(c) prg32_gfx_clear(c)
typedef void (*rect_fn)(int, int, int, int, uint16_t);
static rect_fn rect = prg32_gfx_rect;          /* function pointer to the API */
static uint8_t bytes[4] = {1, 2, 3, 4};
union pun { uint32_t word; uint8_t b[4]; };
static uint32_t big[1024];

void ast_init(void) { (void)msg; }
void ast_update(void) {
    uint32_t w = *(uint32_t *)bytes;           /* byte order */
    big[0] = w + (uint32_t)sizeof(int);        /* sizeof(int) */
}
void ast_draw(void) {
    CLEAR(PRG32_COLOR_BLACK);
    rect(1, 2, 3, 4, PRG32_COLOR_WHITE);
}
