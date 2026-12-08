/*
 * 64-bit integer and IEEE 754 floating-point helpers for the 68000.
 *
 * gcc calls these for long long arithmetic and for float/double with
 * -msoft-float. The libgcc of the m68k-linux-gnu cross compiler is built for
 * the 68020 (it uses divu.l, mulu.l, extb.l and friends), so the Amiga build
 * links this file instead. Every function is in its own section and the link
 * drops the ones a cartridge does not call.
 *
 * Semantics follow the RISC-V core that runs PRG32 cartridges: rounding to
 * nearest, ties to even; subnormals kept; every NaN result is the canonical
 * quiet NaN; float-to-integer conversion truncates and saturates (NaN goes to
 * the largest value), as fcvt does; integer division by zero gives all ones
 * and the remainder the dividend, and INT_MIN / -1 gives INT_MIN, as div and
 * rem do. Single-precision +, -, * and / are computed in double and rounded
 * once more: 53 >= 2 * 24 + 2, so the result is the correctly rounded one.
 *
 * The double routines follow the structure of John R. Hauser's SoftFloat
 * release 2 (roundAndPack, add/sub of significands, normalisation), written
 * anew here for 32-bit registers.
 *
 * The file is also compiled on the host by the unit tests with SF(name)
 * renamed, and checked against the host's own arithmetic.
 */
#include <stdint.h>

#ifndef SF
#define SF(name) name
#endif

typedef uint64_t u64;
typedef int64_t s64;
typedef uint32_t u32;
typedef int32_t s32;

#define D_NAN 0x7FF8000000000000ULL
#define F_NAN 0x7FC00000UL

typedef union { double f; u64 u; } dbits;
typedef union { float f; u32 u; } fbits;

static u64 dget(double f) { dbits b; b.f = f; return b.u; }
static double dput(u64 u) { dbits b; b.u = u; return b.f; }
static u32 fget(float f) { fbits b; b.f = f; return b.u; }
static float fput(u32 u) { fbits b; b.u = u; return b.f; }

/* ---- 64-bit integer helpers (no 64-bit multiply or divide inside) ---- */

static u64 mul32x32(u32 a, u32 b) {
    u32 a0 = a & 0xFFFFu, a1 = a >> 16, b0 = b & 0xFFFFu, b1 = b >> 16;
    u32 p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    u32 mid = (p00 >> 16) + (p01 & 0xFFFFu) + (p10 & 0xFFFFu);
    u32 lo = (p00 & 0xFFFFu) | (mid << 16);
    u32 hi = p11 + (p01 >> 16) + (p10 >> 16) + (mid >> 16);
    return ((u64)hi << 32) | lo;
}

static void mul64x64(u64 a, u64 b, u64 *hi, u64 *lo) {
    u32 a0 = (u32)a, a1 = (u32)(a >> 32), b0 = (u32)b, b1 = (u32)(b >> 32);
    u64 p00 = mul32x32(a0, b0), p01 = mul32x32(a0, b1);
    u64 p10 = mul32x32(a1, b0), p11 = mul32x32(a1, b1);
    u64 mid = (p00 >> 32) + (u32)p01 + (u32)p10;
    *lo = (u32)p00 | (mid << 32);
    *hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

static int clz64(u64 x) {
    int n = 0;
    u32 h;
    if (!x) return 64;
    h = (u32)(x >> 32);
    if (!h) { n = 32; h = (u32)x; }
    if (!(h & 0xFFFF0000u)) { n += 16; h <<= 16; }
    if (!(h & 0xFF000000u)) { n += 8; h <<= 8; }
    if (!(h & 0xF0000000u)) { n += 4; h <<= 4; }
    if (!(h & 0xC0000000u)) { n += 2; h <<= 2; }
    if (!(h & 0x80000000u)) n += 1;
    return n;
}

static u64 shl64(u64 a, int b) {
    u32 lo = (u32)a, hi = (u32)(a >> 32);
    b &= 63;
    if (b == 0) return a;
    if (b >= 32) { hi = lo << (b - 32); lo = 0; }
    else { hi = (hi << b) | (lo >> (32 - b)); lo <<= b; }
    return ((u64)hi << 32) | lo;
}

static u64 shr64(u64 a, int b) {
    u32 lo = (u32)a, hi = (u32)(a >> 32);
    b &= 63;
    if (b == 0) return a;
    if (b >= 32) { lo = hi >> (b - 32); hi = 0; }
    else { lo = (lo >> b) | (hi << (32 - b)); hi >>= b; }
    return ((u64)hi << 32) | lo;
}

static u64 sar64(u64 a, int b) {
    u32 lo = (u32)a;
    s32 hi = (s32)(a >> 32);
    b &= 63;
    if (b == 0) return a;
    if (b >= 32) { lo = (u32)(hi >> (b - 32)); hi = hi < 0 ? -1 : 0; }
    else { lo = (lo >> b) | ((u32)hi << (32 - b)); hi >>= b; }
    return ((u64)(u32)hi << 32) | lo;
}

static u64 udivmod64(u64 n, u64 d, u64 *rem) {
    u64 q = 0, r = 0;
    int i, s;
    if (d == 0) {
        if (rem) *rem = n;
        return ~(u64)0;
    }
    if (!(n >> 32) && !(d >> 32)) {
        if (rem) *rem = (u32)n % (u32)d;
        return (u32)n / (u32)d;
    }
    s = clz64(n);
    n = shl64(n, s);
    for (i = s; i < 64; ++i) {
        r = (r << 1) | (n >> 63);
        n <<= 1;
        q <<= 1;
        if (r >= d) { r -= d; q |= 1; }
    }
    if (rem) *rem = r;
    return q;
}

u64 SF(__muldi3)(u64 a, u64 b) {
    u64 r = mul32x32((u32)a, (u32)b);
    u32 cross = (u32)a * (u32)(b >> 32) + (u32)(a >> 32) * (u32)b;
    return r + ((u64)cross << 32);
}

u64 SF(__udivdi3)(u64 a, u64 b) { return udivmod64(a, b, 0); }

u64 SF(__umoddi3)(u64 a, u64 b) {
    u64 r;
    udivmod64(a, b, &r);
    return r;
}

s64 SF(__divdi3)(s64 a, s64 b) {
    u64 ua, ub, q;
    int neg;
    if (b == 0) return -1;
    if (b == -1) return (s64)(0 - (u64)a);          /* INT64_MIN / -1 = INT64_MIN */
    neg = (a < 0) != (b < 0);
    ua = a < 0 ? 0 - (u64)a : (u64)a;
    ub = b < 0 ? 0 - (u64)b : (u64)b;
    q = udivmod64(ua, ub, 0);
    return (s64)(neg ? 0 - q : q);
}

s64 SF(__moddi3)(s64 a, s64 b) {
    u64 ua, ub, r;
    if (b == 0) return a;
    if (b == -1) return 0;
    ua = a < 0 ? 0 - (u64)a : (u64)a;
    ub = b < 0 ? 0 - (u64)b : (u64)b;
    udivmod64(ua, ub, &r);
    return (s64)(a < 0 ? 0 - r : r);
}

u64 SF(__ashldi3)(u64 a, int b) { return shl64(a, b); }
u64 SF(__lshrdi3)(u64 a, int b) { return shr64(a, b); }
s64 SF(__ashrdi3)(s64 a, int b) { return (s64)sar64((u64)a, b); }
s64 SF(__negdi2)(s64 a) { return (s64)(0 - (u64)a); }

int SF(__cmpdi2)(s64 a, s64 b) { return a < b ? 0 : (a > b ? 2 : 1); }
int SF(__ucmpdi2)(u64 a, u64 b) { return a < b ? 0 : (a > b ? 2 : 1); }

/* ---- double ---- */

static u64 jam(u64 a, int count) {
    if (count == 0) return a;
    if (count < 64) return shr64(a, count) | (shl64(a, 64 - count) != 0);
    return a != 0;
}

static u64 dpack(u32 sign, int exp, u64 sig) {
    return ((u64)sign << 63) + ((u64)(u32)exp << 52) + sig;
}

/* sig has its integer bit at bit 62; exp is one less than the biased exponent. */
static u64 dround(u32 sign, int exp, u64 sig) {
    u32 bits = (u32)sig & 0x3FFu;
    if (exp >= 0x7FD) {
        if (exp > 0x7FD || (s64)(sig + 0x200) < 0) return dpack(sign, 0x7FF, 0);
    }
    if (exp < 0) {
        sig = jam(sig, -exp);
        exp = 0;
        bits = (u32)sig & 0x3FFu;
    }
    sig = (sig + 0x200) >> 10;
    if (bits == 0x200) sig &= ~(u64)1;
    if (sig == 0) exp = 0;
    return dpack(sign, exp, sig);
}

static u64 dnorm_round(u32 sign, int exp, u64 sig) {
    int s = clz64(sig) - 1;
    return dround(sign, exp - s, shl64(sig, s));
}

static void dsub_norm(u64 frac, int *exp, u64 *sig) {
    int s = clz64(frac) - 11;
    *sig = shl64(frac, s);
    *exp = 1 - s;
}

#define DFRAC(u) ((u) & 0x000FFFFFFFFFFFFFULL)
#define DEXP(u) ((int)((u) >> 52) & 0x7FF)
#define DSIGN(u) ((u32)((u) >> 63))

static u64 dadd_sigs(u64 a, u64 b, u32 sign) {
    u64 as = DFRAC(a) << 9, bs = DFRAC(b) << 9, zs;
    int ae = DEXP(a), be = DEXP(b), diff = ae - be, ze;
    if (diff > 0) {
        if (ae == 0x7FF) return as ? D_NAN : a;
        if (be == 0) --diff; else bs |= 0x2000000000000000ULL;
        bs = jam(bs, diff);
        ze = ae;
    } else if (diff < 0) {
        if (be == 0x7FF) return bs ? D_NAN : dpack(sign, 0x7FF, 0);
        if (ae == 0) ++diff; else as |= 0x2000000000000000ULL;
        as = jam(as, -diff);
        ze = be;
    } else {
        if (ae == 0x7FF) return (as | bs) ? D_NAN : a;
        if (ae == 0) return dpack(sign, 0, (as + bs) >> 9);
        zs = 0x4000000000000000ULL + as + bs;
        return dround(sign, ae, zs);
    }
    as |= 0x2000000000000000ULL;
    zs = (as + bs) << 1;
    --ze;
    if ((s64)zs < 0) { zs = as + bs; ++ze; }
    return dround(sign, ze, zs);
}

static u64 dsub_sigs(u64 a, u64 b, u32 sign) {
    u64 as = DFRAC(a) << 10, bs = DFRAC(b) << 10, zs;
    int ae = DEXP(a), be = DEXP(b), diff = ae - be, ze;
    if (diff > 0) goto a_exp_bigger;
    if (diff < 0) goto b_exp_bigger;
    if (ae == 0x7FF) return D_NAN;
    if (ae == 0) { ae = 1; be = 1; }
    if (bs < as) goto a_bigger;
    if (as < bs) goto b_bigger;
    return dpack(0, 0, 0);
b_exp_bigger:
    if (be == 0x7FF) return bs ? D_NAN : dpack(sign ^ 1, 0x7FF, 0);
    if (ae == 0) ++diff; else as |= 0x4000000000000000ULL;
    as = jam(as, -diff);
    bs |= 0x4000000000000000ULL;
b_bigger:
    zs = bs - as;
    ze = be;
    sign ^= 1;
    goto norm;
a_exp_bigger:
    if (ae == 0x7FF) return as ? D_NAN : a;
    if (be == 0) --diff; else bs |= 0x4000000000000000ULL;
    bs = jam(bs, diff);
    as |= 0x4000000000000000ULL;
a_bigger:
    zs = as - bs;
    ze = ae;
norm:
    --ze;
    return dnorm_round(sign, ze, zs);
}

static int dnan(u64 u) { return DEXP(u) == 0x7FF && DFRAC(u) != 0; }

static u64 dadd(u64 a, u64 b) {
    if (dnan(a) || dnan(b)) return D_NAN;
    return DSIGN(a) == DSIGN(b) ? dadd_sigs(a, b, DSIGN(a)) : dsub_sigs(a, b, DSIGN(a));
}

static u64 dmul(u64 a, u64 b) {
    u32 sign = DSIGN(a) ^ DSIGN(b);
    int ae = DEXP(a), be = DEXP(b), ze;
    u64 as = DFRAC(a), bs = DFRAC(b), hi, lo;
    if (dnan(a) || dnan(b)) return D_NAN;
    if (ae == 0x7FF) return (be | bs) == 0 ? D_NAN : dpack(sign, 0x7FF, 0);
    if (be == 0x7FF) return (ae | as) == 0 ? D_NAN : dpack(sign, 0x7FF, 0);
    if (ae == 0) {
        if (as == 0) return dpack(sign, 0, 0);
        dsub_norm(as, &ae, &as);
    }
    if (be == 0) {
        if (bs == 0) return dpack(sign, 0, 0);
        dsub_norm(bs, &be, &bs);
    }
    ze = ae + be - 0x3FF;
    as = (as | 0x0010000000000000ULL) << 10;
    bs = (bs | 0x0010000000000000ULL) << 11;
    mul64x64(as, bs, &hi, &lo);
    hi |= (lo != 0);
    if ((s64)(hi << 1) >= 0) { hi <<= 1; --ze; }
    return dround(sign, ze, hi);
}

static u64 ddiv(u64 a, u64 b) {
    u32 sign = DSIGN(a) ^ DSIGN(b);
    int ae = DEXP(a), be = DEXP(b), ze, i;
    u64 as = DFRAC(a), bs = DFRAC(b), q = 0, r;
    if (dnan(a) || dnan(b)) return D_NAN;
    if (ae == 0x7FF) return be == 0x7FF ? D_NAN : dpack(sign, 0x7FF, 0);
    if (be == 0x7FF) return dpack(sign, 0, 0);
    if (be == 0) {
        if (bs == 0) return (ae | as) == 0 ? D_NAN : dpack(sign, 0x7FF, 0);
        dsub_norm(bs, &be, &bs);
    }
    if (ae == 0) {
        if (as == 0) return dpack(sign, 0, 0);
        dsub_norm(as, &ae, &as);
    }
    ze = ae - be + 0x3FD;
    as = (as | 0x0010000000000000ULL) << 10;
    bs = (bs | 0x0010000000000000ULL) << 11;
    if (bs <= as + as) { as >>= 1; ++ze; }
    /* q = floor(as * 2^64 / bs); as < bs, so q fits in 64 bits */
    r = as;
    for (i = 0; i < 64; ++i) {
        u32 carry = (u32)(r >> 63);
        r <<= 1;
        q <<= 1;
        if (carry || r >= bs) { r -= bs; q |= 1; }
    }
    q |= (r != 0);
    return dround(sign, ze, q);
}

/* -1, 0, 1, or 2 when unordered */
static int dcmp(u64 a, u64 b) {
    if (dnan(a) || dnan(b)) return 2;
    if (((a | b) << 1) == 0) return 0;                       /* +0 == -0 */
    if (a == b) return 0;
    if (DSIGN(a) != DSIGN(b)) return DSIGN(a) ? -1 : 1;
    if (DSIGN(a)) return a > b ? -1 : 1;
    return a < b ? -1 : 1;
}

static u64 dfrom_u64(u32 sign, u64 m) {
    int s;
    if (!m) return dpack(sign, 0, 0);
    s = clz64(m);
    return dround(sign, 0x43D - s, jam(shl64(m, s), 1));
}

/* Truncate to an integer of `bits` bits (31 or 63 magnitude, or 32/64 unsigned). */
static u64 dto_int(u64 a, int is_signed, int bits) {
    int e = DEXP(a) - 0x3FF;
    u32 sign = DSIGN(a);
    u64 mag, maxv = is_signed ? shl64(1, bits - 1) - 1 : (bits == 64 ? ~(u64)0 : shl64(1, bits) - 1);
    if (dnan(a)) return maxv;
    if (e < 0) return 0;
    if (!is_signed && sign) return 0;
    if (e >= (is_signed ? bits - 1 : bits)) {
        if (is_signed && sign) return 0 - shl64(1, bits - 1);
        return maxv;
    }
    mag = DFRAC(a) | 0x0010000000000000ULL;
    mag = e >= 52 ? shl64(mag, e - 52) : shr64(mag, 52 - e);
    return sign ? 0 - mag : mag;
}

double SF(__adddf3)(double a, double b) { return dput(dadd(dget(a), dget(b))); }
double SF(__subdf3)(double a, double b) { return dput(dadd(dget(a), dget(b) ^ 0x8000000000000000ULL)); }
double SF(__muldf3)(double a, double b) { return dput(dmul(dget(a), dget(b))); }
double SF(__divdf3)(double a, double b) { return dput(ddiv(dget(a), dget(b))); }
double SF(__negdf2)(double a) { return dput(dget(a) ^ 0x8000000000000000ULL); }

int SF(__eqdf2)(double a, double b) { return dcmp(dget(a), dget(b)) != 0; }
int SF(__nedf2)(double a, double b) { return dcmp(dget(a), dget(b)) != 0; }
int SF(__ltdf2)(double a, double b) { int c = dcmp(dget(a), dget(b)); return c == 2 ? 1 : c; }
int SF(__ledf2)(double a, double b) { int c = dcmp(dget(a), dget(b)); return c == 2 ? 1 : c; }
int SF(__gtdf2)(double a, double b) { int c = dcmp(dget(a), dget(b)); return c == 2 ? -1 : c; }
int SF(__gedf2)(double a, double b) { int c = dcmp(dget(a), dget(b)); return c == 2 ? -1 : c; }
int SF(__unorddf2)(double a, double b) { return dcmp(dget(a), dget(b)) == 2; }

double SF(__floatsidf)(s32 v) { return dput(dfrom_u64(v < 0, v < 0 ? 0 - (u64)(s64)v : (u64)v)); }
double SF(__floatunsidf)(u32 v) { return dput(dfrom_u64(0, v)); }
double SF(__floatdidf)(s64 v) { return dput(dfrom_u64(v < 0, v < 0 ? 0 - (u64)v : (u64)v)); }
double SF(__floatundidf)(u64 v) { return dput(dfrom_u64(0, v)); }
s32 SF(__fixdfsi)(double a) { return (s32)(u32)dto_int(dget(a), 1, 32); }
u32 SF(__fixunsdfsi)(double a) { return (u32)dto_int(dget(a), 0, 32); }
s64 SF(__fixdfdi)(double a) { return (s64)dto_int(dget(a), 1, 64); }
u64 SF(__fixunsdfdi)(double a) { return dto_int(dget(a), 0, 64); }

/* ---- float ---- */

#define FFRAC(u) ((u) & 0x007FFFFFUL)
#define FEXP(u) ((int)((u) >> 23) & 0xFF)

static u32 fpack(u32 sign, int exp, u32 sig) { return (sign << 31) + ((u32)exp << 23) + sig; }

/* sig has its integer bit at bit 30; exp is one less than the biased exponent. */
static u32 fround(u32 sign, int exp, u32 sig) {
    u32 bits = sig & 0x7Fu;
    if (exp >= 0xFD) {
        if (exp > 0xFD || (s32)(sig + 0x40) < 0) return fpack(sign, 0xFF, 0);
    }
    if (exp < 0) {
        int c = -exp;
        sig = c < 32 ? (sig >> c) | ((sig << (32 - c)) != 0) : (sig != 0);
        exp = 0;
        bits = sig & 0x7Fu;
    }
    sig = (sig + 0x40) >> 7;
    if (bits == 0x40) sig &= ~1u;
    if (sig == 0) exp = 0;
    return fpack(sign, exp, sig);
}

static u64 f2d(u32 a) {
    u32 sign = a >> 31, frac = FFRAC(a);
    int exp = FEXP(a);
    if (exp == 0xFF) return frac ? D_NAN : dpack(sign, 0x7FF, 0);
    if (exp == 0) {
        int s;
        if (frac == 0) return dpack(sign, 0, 0);
        s = clz64(frac) - 40;
        frac <<= s;      /* integer bit now set: dpack adds it to the exponent */
        exp = -s;
    }
    return dpack(sign, exp + 0x380, (u64)frac << 29);
}

static u32 d2f(u64 a) {
    u32 sign = DSIGN(a), sig;
    int exp = DEXP(a);
    u64 frac = DFRAC(a);
    if (exp == 0x7FF) return frac ? F_NAN : fpack(sign, 0xFF, 0);
    sig = (u32)jam(frac, 22);
    if (exp || sig) {
        sig |= 0x40000000u;
        exp -= 0x381;
    }
    return fround(sign, exp, sig);
}

static u32 fop(u64 r) { return d2f(r); }

static u32 ffrom_u64(u32 sign, u64 m) {
    int s;
    if (!m) return fpack(sign, 0, 0);
    s = clz64(m);
    return fround(sign, 0xBD - s, (u32)jam(shl64(m, s), 33));
}

float SF(__addsf3)(float a, float b) { return fput(fop(dadd(f2d(fget(a)), f2d(fget(b))))); }
float SF(__subsf3)(float a, float b) {
    return fput(fop(dadd(f2d(fget(a)), f2d(fget(b)) ^ 0x8000000000000000ULL)));
}
float SF(__mulsf3)(float a, float b) { return fput(fop(dmul(f2d(fget(a)), f2d(fget(b))))); }
float SF(__divsf3)(float a, float b) { return fput(fop(ddiv(f2d(fget(a)), f2d(fget(b))))); }
float SF(__negsf2)(float a) { return fput(fget(a) ^ 0x80000000u); }

int SF(__eqsf2)(float a, float b) { return dcmp(f2d(fget(a)), f2d(fget(b))) != 0; }
int SF(__nesf2)(float a, float b) { return dcmp(f2d(fget(a)), f2d(fget(b))) != 0; }
int SF(__ltsf2)(float a, float b) { int c = dcmp(f2d(fget(a)), f2d(fget(b))); return c == 2 ? 1 : c; }
int SF(__lesf2)(float a, float b) { int c = dcmp(f2d(fget(a)), f2d(fget(b))); return c == 2 ? 1 : c; }
int SF(__gtsf2)(float a, float b) { int c = dcmp(f2d(fget(a)), f2d(fget(b))); return c == 2 ? -1 : c; }
int SF(__gesf2)(float a, float b) { int c = dcmp(f2d(fget(a)), f2d(fget(b))); return c == 2 ? -1 : c; }
int SF(__unordsf2)(float a, float b) { return dcmp(f2d(fget(a)), f2d(fget(b))) == 2; }

double SF(__extendsfdf2)(float a) { return dput(f2d(fget(a))); }
float SF(__truncdfsf2)(double a) { return fput(d2f(dget(a))); }

float SF(__floatsisf)(s32 v) { return fput(ffrom_u64(v < 0, v < 0 ? 0 - (u64)(s64)v : (u64)v)); }
float SF(__floatunsisf)(u32 v) { return fput(ffrom_u64(0, v)); }
float SF(__floatdisf)(s64 v) { return fput(ffrom_u64(v < 0, v < 0 ? 0 - (u64)v : (u64)v)); }
float SF(__floatundisf)(u64 v) { return fput(ffrom_u64(0, v)); }
s32 SF(__fixsfsi)(float a) { return (s32)(u32)dto_int(f2d(fget(a)), 1, 32); }
u32 SF(__fixunssfsi)(float a) { return (u32)dto_int(f2d(fget(a)), 0, 32); }
s64 SF(__fixsfdi)(float a) { return (s64)dto_int(f2d(fget(a)), 1, 64); }
u64 SF(__fixunssfdi)(float a) { return dto_int(f2d(fget(a)), 0, 64); }
