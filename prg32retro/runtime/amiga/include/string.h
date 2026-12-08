/* string.h for the PRG32-retro Amiga build: freestanding, no C library.
 * The functions are defined (weak) in amiga.c. */
#ifndef PRG32_RETRO_AMIGA_STRING_H
#define PRG32_RETRO_AMIGA_STRING_H
#include <stddef.h>
void *memset(void *s, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
#endif
