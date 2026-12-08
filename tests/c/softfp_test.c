/*
 * Checks runtime/amiga/softfp.c against the host's IEEE arithmetic.
 * Build: cc -O1 -fno-builtin -o t tests/c/softfp_test.c -I. ; run: ./t [iterations]
 * NaN results are compared by NaN-ness (the helpers return the canonical NaN,
 * as RISC-V does); conversions of out-of-range values are compared with the
 * RISC-V fcvt saturation rules, which C leaves undefined.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SF(name) t##name
#include "../../prg32retro/runtime/amiga/softfp.c"

static uint64_t rs = 0x9E3779B97F4A7C15ULL;
static uint64_t rnd(void) {
    rs ^= rs << 13;
    rs ^= rs >> 7;
    rs ^= rs << 17;
    return rs;
}

static const uint64_t dspecial[] = {
    0, 0x8000000000000000ULL, 0x3FF0000000000000ULL, 0xBFF0000000000000ULL,
    0x7FF0000000000000ULL, 0xFFF0000000000000ULL, 0x7FF8000000000000ULL,
    0x0000000000000001ULL, 0x000FFFFFFFFFFFFFULL, 0x0010000000000000ULL,
    0x7FEFFFFFFFFFFFFFULL, 0x41DFFFFFFFC00000ULL, 0xC1E0000000000000ULL,
    0x41F0000000000000ULL, 0x43E0000000000000ULL, 0x3FE0000000000000ULL,
    0x4330000000000000ULL, 0x3CA0000000000000ULL,
};

static uint64_t rdouble(void) {
    uint64_t r = rnd();
    switch (r & 7) {
    case 0: return dspecial[(r >> 8) % (sizeof dspecial / sizeof dspecial[0])];
    case 1: return (r & 0x800FFFFFFFFFFFFFULL);                    /* subnormal */
    case 2: return (r & 0x800FFFFFFFFFFFFFULL) | (0x3FFULL << 52);  /* near 1 */
    case 3: return (r & 0x80FFFFFFFFFFFFFFULL) | (0x3F0ULL << 52);
    default: return rnd();
    }
}

static uint32_t rfloat(void) {
    uint32_t r = (uint32_t)rnd();
    switch (r & 7) {
    case 0: {
        static const uint32_t s[] = {0, 0x80000000u, 0x3F800000u, 0x7F800000u, 0xFF800000u,
                                     0x7FC00000u, 1, 0x007FFFFFu, 0x00800000u, 0x7F7FFFFFu,
                                     0x4F000000u, 0xCF000000u, 0x5F000000u};
        return s[(r >> 8) % (sizeof s / sizeof s[0])];
    }
    case 1: return r & 0x807FFFFFu;
    case 2: return (r & 0x807FFFFFu) | (0x7Fu << 23);
    default: return (uint32_t)rnd();
    }
}

static long fails;
static void dcheck(const char *op, uint64_t a, uint64_t b, uint64_t got, uint64_t want) {
    if (got == want) return;
    if (dnan(got) && dnan(want)) return;
    if (fails++ < 20)
        printf("%s %016llx %016llx: got %016llx want %016llx\n", op, (unsigned long long)a,
               (unsigned long long)b, (unsigned long long)got, (unsigned long long)want);
}
static int fnan(uint32_t u) { return FEXP(u) == 0xFF && FFRAC(u); }
static void fcheck(const char *op, uint32_t a, uint32_t b, uint32_t got, uint32_t want) {
    if (got == want || (fnan(got) && fnan(want))) return;
    if (fails++ < 20) printf("%s %08x %08x: got %08x want %08x\n", op, a, b, got, want);
}
static void icheck(const char *op, uint64_t a, uint64_t b, uint64_t got, uint64_t want) {
    if (got == want) return;
    if (fails++ < 20)
        printf("%s %016llx %016llx: got %016llx want %016llx\n", op, (unsigned long long)a,
               (unsigned long long)b, (unsigned long long)got, (unsigned long long)want);
}

/* RISC-V fcvt reference */
static int64_t ref_toi(double d, int bits) {
    double lim = ldexp(1.0, bits - 1);
    if (isnan(d)) return (int64_t)((((uint64_t)1) << (bits - 1)) - 1);
    if (d >= lim) return (int64_t)((((uint64_t)1) << (bits - 1)) - 1);
    if (d <= -lim) return -(int64_t)(((uint64_t)1) << (bits - 2)) * 2;
    return (int64_t)trunc(d);
}
static uint64_t ref_tou(double d, int bits) {
    double lim = ldexp(1.0, bits);
    if (isnan(d)) return bits == 64 ? ~0ULL : (((uint64_t)1) << bits) - 1;
    if (d <= -1.0 || d != d) return 0;
    if (d < 0) return 0;
    if (d >= lim) return bits == 64 ? ~0ULL : (((uint64_t)1) << bits) - 1;
    return (uint64_t)trunc(d);
}

int main(int argc, char **argv) {
    long n = argc > 1 ? atol(argv[1]) : 200000, i;
    for (i = 0; i < n; ++i) {
        uint64_t ua = rdouble(), ub = rdouble();
        double a = dput(ua), b = dput(ub);
        uint32_t fa = rfloat(), fb = rfloat();
        float x = fput(fa), y = fput(fb);
        int64_t sa = (int64_t)rnd() >> (rnd() & 63), sb = (int64_t)rnd() >> (rnd() & 63);
        uint64_t qa = rnd() >> (rnd() & 63), qb = rnd() >> (rnd() & 63);
        int sh = (int)(rnd() & 63);

        dcheck("add", ua, ub, dget(t__adddf3(a, b)), dget(a + b));
        dcheck("sub", ua, ub, dget(t__subdf3(a, b)), dget(a - b));
        dcheck("mul", ua, ub, dget(t__muldf3(a, b)), dget(a * b));
        dcheck("div", ua, ub, dget(t__divdf3(a, b)), dget(a / b));
        icheck("lt", ua, ub, t__ltdf2(a, b) < 0, a < b);
        icheck("le", ua, ub, t__ledf2(a, b) <= 0, a <= b);
        icheck("gt", ua, ub, t__gtdf2(a, b) > 0, a > b);
        icheck("ge", ua, ub, t__gedf2(a, b) >= 0, a >= b);
        icheck("eq", ua, ub, t__eqdf2(a, b) == 0, a == b);
        icheck("ne", ua, ub, t__nedf2(a, b) != 0, a != b);
        icheck("unord", ua, ub, t__unorddf2(a, b) != 0, isnan(a) || isnan(b));
        icheck("fixdfsi", ua, 0, (uint64_t)(int64_t)t__fixdfsi(a), (uint64_t)ref_toi(a, 32));
        icheck("fixunsdfsi", ua, 0, t__fixunsdfsi(a), ref_tou(a, 32));
        icheck("fixdfdi", ua, 0, (uint64_t)t__fixdfdi(a), (uint64_t)ref_toi(a, 64));
        icheck("fixunsdfdi", ua, 0, t__fixunsdfdi(a), ref_tou(a, 64));
        dcheck("floatsidf", (uint32_t)sa, 0, dget(t__floatsidf((int32_t)sa)), dget((double)(int32_t)sa));
        dcheck("floatunsidf", (uint32_t)qa, 0, dget(t__floatunsidf((uint32_t)qa)), dget((double)(uint32_t)qa));
        dcheck("floatdidf", sa, 0, dget(t__floatdidf(sa)), dget((double)sa));
        dcheck("floatundidf", qa, 0, dget(t__floatundidf(qa)), dget((double)qa));
        fcheck("truncdfsf2", (uint32_t)ua, 0, fget(t__truncdfsf2(a)), fget((float)a));

        fcheck("addsf", fa, fb, fget(t__addsf3(x, y)), fget(x + y));
        fcheck("subsf", fa, fb, fget(t__subsf3(x, y)), fget(x - y));
        fcheck("mulsf", fa, fb, fget(t__mulsf3(x, y)), fget(x * y));
        fcheck("divsf", fa, fb, fget(t__divsf3(x, y)), fget(x / y));
        icheck("ltsf", fa, fb, t__ltsf2(x, y) < 0, x < y);
        icheck("eqsf", fa, fb, t__eqsf2(x, y) == 0, x == y);
        dcheck("extendsfdf2", fa, 0, dget(t__extendsfdf2(x)), dget((double)x));
        fcheck("floatsisf", (uint32_t)sa, 0, fget(t__floatsisf((int32_t)sa)), fget((float)(int32_t)sa));
        fcheck("floatunsisf", (uint32_t)qa, 0, fget(t__floatunsisf((uint32_t)qa)), fget((float)(uint32_t)qa));
        fcheck("floatdisf", (uint32_t)sa, 0, fget(t__floatdisf(sa)), fget((float)sa));
        fcheck("floatundisf", (uint32_t)qa, 0, fget(t__floatundisf(qa)), fget((float)qa));
        icheck("fixsfsi", fa, 0, (uint64_t)(int64_t)t__fixsfsi(x), (uint64_t)ref_toi(x, 32));
        icheck("fixunssfsi", fa, 0, t__fixunssfsi(x), ref_tou(x, 32));

        icheck("muldi3", qa, qb, t__muldi3(qa, qb), qa * qb);
        if (qb) {
            icheck("udivdi3", qa, qb, t__udivdi3(qa, qb), qa / qb);
            icheck("umoddi3", qa, qb, t__umoddi3(qa, qb), qa % qb);
        }
        if (sb && !(sa == INT64_MIN && sb == -1)) {
            icheck("divdi3", sa, sb, (uint64_t)t__divdi3(sa, sb), (uint64_t)(sa / sb));
            icheck("moddi3", sa, sb, (uint64_t)t__moddi3(sa, sb), (uint64_t)(sa % sb));
        }
        icheck("ashldi3", qa, sh, t__ashldi3(qa, sh), qa << sh);
        icheck("lshrdi3", qa, sh, t__lshrdi3(qa, sh), qa >> sh);
        icheck("ashrdi3", sa, sh, (uint64_t)t__ashrdi3(sa, sh), (uint64_t)(sa >> sh));
        icheck("cmpdi2", sa, sb, t__cmpdi2(sa, sb), sa < sb ? 0 : sa > sb ? 2 : 1);
    }
    /* RISC-V division corner cases */
    icheck("udiv0", 5, 0, t__udivdi3(5, 0), ~0ULL);
    icheck("umod0", 5, 0, t__umoddi3(5, 0), 5);
    icheck("div0", 5, 0, (uint64_t)t__divdi3(5, 0), ~0ULL);
    icheck("mod0", 5, 0, (uint64_t)t__moddi3(-5, 0), (uint64_t)-5);
    icheck("divov", 0, 0, (uint64_t)t__divdi3(INT64_MIN, -1), (uint64_t)INT64_MIN);
    icheck("modov", 0, 0, (uint64_t)t__moddi3(INT64_MIN, -1), 0);
    printf("%ld iterations, %ld failures\n", n, fails);
    return fails != 0;
}
