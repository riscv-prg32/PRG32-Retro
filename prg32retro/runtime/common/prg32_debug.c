/*
 * prg32_debug for PRG32-retro: a small printf (%d %i %u %x %X %c %s %p %%,
 * flags '-' and '0', width, 'l'), one line per call, cut at 255 bytes with
 * "..." as on the firmware. Each character goes to rt_debug_putc: the host
 * reference prints it, the machines append it to rt_debug_ring, which the
 * behaviour oracle reads from a memory dump.
 *
 * On cc65 the C89 rewrite casts every variadic argument of prg32_debug to
 * long (RT_DEBUG_LONG_ARGS), because the cartridge's `int` became `long`
 * while integer promotion still produces a 16-bit int.
 */
#include <stdarg.h>
#include "rt.h"

#ifdef __CC65__
#define RT_DEBUG_LONG_ARGS 1
#endif

#define LINE_MAX 255

static unsigned line_len;

static void out(char c) {
    if (line_len < LINE_MAX) rt_debug_putc(c);
    else if (line_len == LINE_MAX) {
        rt_debug_putc('.');
        rt_debug_putc('.');
        rt_debug_putc('.');
    }
    ++line_len;
}

static void out_num(uint32_t v, unsigned base, int upper, int neg, int width, char pad, int left) {
    char buf[12];
    int n = 0, len;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        buf[n++] = digits[v % base];
        v /= base;
    } while (v);
    len = n + (neg ? 1 : 0);
    if (neg && pad == '0') out('-');
    if (!left)
        while (width-- > len) out(pad);
    if (neg && pad != '0') out('-');
    while (n) out(buf[--n]);
    if (left)
        while (width-- > len) out(' ');
}

/* @abi native */
void prg32_debug(const char *format, ...) {
    va_list ap;
    const char *f, *s;
    int width, left, is_long;
    char pad;
    uint32_t u;
    int32_t i;
    if (!format) return;
    line_len = 0;
    va_start(ap, format);
    for (f = format; *f; ++f) {
        if (*f != '%') {
            out(*f);
            continue;
        }
        ++f;
        left = 0;
        pad = ' ';
        width = 0;
        is_long = 0;
        if (*f == '-') { left = 1; ++f; }
        if (*f == '0') { pad = '0'; ++f; }
        while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        while (*f == 'l' || *f == 'h' || *f == 'z') { if (*f == 'l') is_long = 1; ++f; }
#ifdef RT_DEBUG_LONG_ARGS
        is_long = 1;
#endif
        switch (*f) {
        case 'd':
        case 'i':
            i = is_long ? (int32_t)va_arg(ap, long) : (int32_t)va_arg(ap, int);
            out_num(i < 0 ? (uint32_t)0 - (uint32_t)i : (uint32_t)i, 10, 0, i < 0, width, pad, left);
            break;
        case 'u':
        case 'x':
        case 'X':
        case 'p':
            u = is_long ? (uint32_t)va_arg(ap, unsigned long) : (uint32_t)va_arg(ap, unsigned);
            out_num(u, *f == 'u' ? 10 : 16, *f == 'X', 0, width, pad, left);
            break;
        case 'c':
            out((char)(is_long ? va_arg(ap, long) : va_arg(ap, int)));
            break;
        case 's':
#ifdef RT_DEBUG_LONG_ARGS
            s = (const char *)(uintptr_t)va_arg(ap, long);
#else
            s = va_arg(ap, const char *);
#endif
            if (!s) s = "(null)";
            while (*s) out(*s++);
            break;
        case '%':
            out('%');
            break;
        case 0:
            --f;
            break;
        default:
            out('%');
            out(*f);
        }
    }
    va_end(ap);
    rt_debug_putc('\n');
}
