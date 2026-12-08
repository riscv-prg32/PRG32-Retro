"""Static recompilation of an RV32IMAC cartridge image to C.

The generated C keeps the RISC-V machine state explicitly:

* one variable per register, x1..x31 (x0 reads as 0, writes are dropped);
* rv_mem, the cartridge's memory from its load address, little-endian as on
  the core, followed by a scratch area and the stack;
* one label per instruction that is the target of a branch or jump; a jump
  whose target is computed (returns, function pointers) goes through a
  dispatch over every address that can be such a target, found while
  discovering the code; an unknown target stops the cartridge with a message.

Code is found by recursive traversal from the init/update/draw entries: a
payload mixes code and data, so only reachable instructions are decoded.
Address constants built with auipc/lui+addi that land inside the image are
explored speculatively (they are function pointers when they decode as code).
The ABI stubs of portable cartridges (la t0, __prg32_abi; lw t0, 0(t0);
lw t1, off(t0); jr t1) become calls to thunks of the runtime functions.

Arithmetic follows the RISC-V definition, not C's: 32-bit wrap-around,
shift amounts masked to 5 bits, arithmetic right shift by a portable helper,
division by zero giving all ones (remainder: the dividend), and
INT32_MIN / -1 giving INT32_MIN (remainder 0). The high multiplications are
computed from 16-bit pieces, so cc65 (no 64-bit type) gives the same results.
"""
from __future__ import annotations

from dataclasses import dataclass, field

from .. import abi_data
from . import thunks
from .decode import DecodeError, Insn, decode_at

ABI_TABLE_HEADER = 20       # magic, major/minor, hash, features before the function pointers


class RecompileError(Exception):
    pass


@dataclass
class Image:
    base: int
    data: bytes                 # initialised bytes from base
    mem_size: int               # bytes the cartridge occupies (data + zeroed)
    entries: dict               # "init"/"update"/"draw" -> address
    symbols: dict = field(default_factory=dict)       # address -> name (labels)
    code_hints: set = field(default_factory=set)      # addresses known to be code
    name: str = "cartridge"
    address_taken: set = field(default_factory=set)   # code addresses that escape (pointers)


def _h(v: int) -> str:
    return f"0x{v & 0xFFFFFFFF:08X}UL"


class Program:
    def __init__(self, img: Image):
        self.img = img
        self.code: dict[int, Insn] = {}
        self.imports: dict[int, int] = {}       # stub address -> ABI index
        self.labels: set[int] = set()           # goto targets
        self.dispatch: set[int] = set()         # computed-jump targets
        self.warnings: list[str] = []
        self.end = img.base + len(img.data)

    def inside(self, a: int) -> bool:
        return self.img.base <= a < self.end and not (a & 1)

    def decode(self, a: int) -> Insn:
        return decode_at(self.img.data, a - self.img.base, a)

    def stub_index(self, a: int):
        """ABI index if a portable-cartridge import stub starts at a."""
        try:
            i1 = self.decode(a)
            i2 = self.decode(a + i1.size)
            i3 = self.decode(i2.addr + i2.size)
            i4 = self.decode(i3.addr + i3.size)
            i5 = self.decode(i4.addr + i4.size)
        except DecodeError:
            return None
        if (i1.op, i1.rd) != ("auipc", 5) or (i2.op, i2.rd, i2.rs1) != ("addi", 5, 5):
            return None
        if (i3.op, i3.rd, i3.rs1, i3.imm) != ("lw", 5, 5, 0) or (i4.op, i4.rd, i4.rs1) != ("lw", 6, 5):
            return None
        if (i5.op, i5.rd, i5.rs1, i5.imm) != ("jalr", 0, 6, 0):
            return None
        idx = (i4.imm - ABI_TABLE_HEADER) // 4
        if i4.imm < ABI_TABLE_HEADER or (i4.imm - ABI_TABLE_HEADER) % 4 or idx >= len(abi_data.NAMES):
            return None
        return idx

    # ---- discovery ----

    def _walk(self, start: int, found: dict, imports: dict, labels: set, dispatch: set,
              consts_out: set) -> None:
        """Decode everything reachable from start into the given sets; raises DecodeError."""
        work = [start]
        while work:
            a = work.pop()
            if a in self.code or a in found or a in self.imports or a in imports:
                continue
            if not self.inside(a):
                raise DecodeError(f"{a:08x}: jump outside the cartridge")
            idx = self.stub_index(a)
            if idx is not None:
                imports[a] = idx
                continue
            consts: dict[int, int] = {}
            while True:
                if a in self.code or a in found:
                    break
                if a in self.imports or a in imports:
                    break
                ins = self.decode(a)
                found[a] = ins
                nxt = a + ins.size
                op = ins.op
                # constant tracking (auipc/lui + addi) for discovery
                if op == "auipc":
                    consts[ins.rd] = (a + ins.imm) & 0xFFFFFFFF
                elif op == "lui":
                    consts[ins.rd] = ins.imm & 0xFFFFFFFF
                elif op == "addi" and ins.rs1 in consts:
                    v = (consts[ins.rs1] + ins.imm) & 0xFFFFFFFF
                    consts[ins.rd] = v
                    if self.inside(v):
                        consts_out.add(v)
                elif ins.rd and op not in ("sw", "sh", "sb", "jal", "jalr") and not op.startswith("b"):
                    consts.pop(ins.rd, None)
                if op in ("beq", "bne", "blt", "bge", "bltu", "bgeu"):
                    t = (a + ins.imm) & 0xFFFFFFFF
                    labels.add(t)
                    work.append(t)
                elif op == "jal":
                    t = (a + ins.imm) & 0xFFFFFFFF
                    labels.add(t)
                    work.append(t)
                    if ins.rd:
                        dispatch.add(nxt)
                        labels.add(nxt)
                        work.append(nxt)
                    break
                elif op == "jalr":
                    if ins.rs1 in consts:
                        t = (consts[ins.rs1] + ins.imm) & 0xFFFFFFFE
                        labels.add(t)
                        dispatch.add(t)
                        work.append(t)
                    if ins.rd:
                        dispatch.add(nxt)
                        labels.add(nxt)
                        work.append(nxt)
                    break
                elif op in ("ecall", "ebreak"):
                    break
                a = nxt

    def discover(self) -> None:
        pending_consts: set = set()
        for r in list(self.img.entries.values()) + sorted(self.img.address_taken):
            self.dispatch.add(r)
            self.labels.add(r)
        for r in list(self.img.entries.values()) + sorted(self.img.code_hints):
            self._commit(r, speculative=False, consts=pending_consts)
        # speculative: address constants that decode as code
        tried: set = set()
        while True:
            cand = sorted(c for c in pending_consts - tried
                          if c not in self.code and c not in self.imports and not self._inside_insn(c))
            if not cand:
                break
            for c in cand:
                tried.add(c)
                if self._commit(c, speculative=True, consts=pending_consts):
                    self.dispatch.add(c)
                    self.labels.add(c)
            pending_consts -= tried
        for c in pending_consts:
            if c in self.code or c in self.imports:
                self.dispatch.add(c)
                self.labels.add(c)

    def _inside_insn(self, a: int) -> bool:
        p = self.code.get(a - 2)
        return p is not None and p.size == 4

    def _commit(self, start: int, speculative: bool, consts: set) -> bool:
        found, imports, labels, dispatch, cs = {}, {}, set(), set(), set()
        try:
            self._walk(start, found, imports, labels, dispatch, cs)
        except DecodeError as exc:
            if speculative:
                return False
            raise RecompileError(str(exc)) from exc
        self.code.update(found)
        self.imports.update(imports)
        self.labels |= labels
        self.dispatch |= dispatch
        consts |= cs
        return True


# ---- C emission ----

def _r(n: int) -> str:
    return "0UL" if n == 0 else f"x{n}"


def _addr(ins: Insn) -> str:
    if ins.imm == 0:
        return _r(ins.rs1)
    return f"({_r(ins.rs1)} + {_h(ins.imm)})"


def _emit_insn(p: Program, ins: Insn, out: list) -> None:
    a, op, rd, rs1, rs2, imm = ins.addr, ins.op, ins.rd, ins.rs1, ins.rs2, ins.imm
    nxt = a + ins.size
    d = f"x{rd}"
    A, B = _r(rs1), _r(rs2)

    def setd(expr: str) -> None:
        if rd:
            out.append(f"    {d} = {expr};")

    simple = {
        "add": f"{A} + {B}", "sub": f"{A} - {B}", "xor": f"{A} ^ {B}", "or": f"{A} | {B}",
        "and": f"{A} & {B}", "sll": f"{A} << ({B} & 31)", "srl": f"{A} >> ({B} & 31)",
        "sra": f"rv_sra({A}, (unsigned)({B} & 31))",
        "slt": f"(uint32_t)((int32_t){A} < (int32_t){B})", "sltu": f"(uint32_t)({A} < {B})",
        "mul": f"{A} * {B}", "mulh": f"rv_mulh({A}, {B})", "mulhsu": f"rv_mulhsu({A}, {B})",
        "mulhu": f"rv_mulhu({A}, {B})", "div": f"rv_div({A}, {B})", "divu": f"rv_divu({A}, {B})",
        "rem": f"rv_rem({A}, {B})", "remu": f"rv_remu({A}, {B})",
        "addi": f"{A} + {_h(imm)}", "xori": f"{A} ^ {_h(imm)}", "ori": f"{A} | {_h(imm)}",
        "andi": f"{A} & {_h(imm)}", "slti": f"(uint32_t)((int32_t){A} < (int32_t){_h(imm)})",
        "sltiu": f"(uint32_t)({A} < {_h(imm)})", "slli": f"{A} << {imm}", "srli": f"{A} >> {imm}",
        "srai": f"rv_sra({A}, {imm}u)",
        "lui": _h(imm), "auipc": _h(a + imm),
    }
    if op == "addi" and imm == 0:
        setd(A)
    elif op in simple:
        setd(simple[op])
    elif op in ("lb", "lh", "lw", "lbu", "lhu"):
        ld = {"lb": "(uint32_t)(int32_t)(int8_t)RV_LBU({})", "lh": "(uint32_t)(int32_t)(int16_t)RV_LHU({})",
              "lw": "RV_LW({})", "lbu": "RV_LBU({})", "lhu": "RV_LHU({})"}[op].format(_addr(ins))
        if rd:
            setd(ld)
        else:
            out.append(f"    (void){ld};")
    elif op in ("sb", "sh", "sw"):
        out.append(f"    RV_{op.upper()}({_addr(ins)}, {B});")
    elif op in ("beq", "bne", "blt", "bge", "bltu", "bgeu"):
        cond = {"beq": f"{A} == {B}", "bne": f"{A} != {B}",
                "blt": f"(int32_t){A} < (int32_t){B}", "bge": f"(int32_t){A} >= (int32_t){B}",
                "bltu": f"{A} < {B}", "bgeu": f"{A} >= {B}"}[op]
        out.append(f"    if ({cond}) goto {_goto(p, (a + imm) & 0xFFFFFFFF)};")
    elif op == "jal":
        if rd:
            out.append(f"    {d} = {_h(nxt)};")
        out.append(f"    goto {_goto(p, (a + imm) & 0xFFFFFFFF)};")
    elif op == "jalr":
        prev = p.code.get(a - 4)
        if prev is None or prev.size != 4:
            prev = p.code.get(a - 2) if p.code.get(a - 2) and p.code[a - 2].size == 2 else None
        if prev is not None and prev.op == "auipc" and prev.rd == rs1 and rs1 and a not in p.labels:
            target = (prev.addr + prev.imm + imm) & 0xFFFFFFFE
            if rd:
                out.append(f"    {d} = {_h(nxt)};")
            out.append(f"    goto {_goto(p, target)};")
        else:
            out.append(f"    rv_pc = ({_r(rs1)} + {_h(imm)}) & 0xFFFFFFFEUL;")
            if rd:
                out.append(f"    {d} = {_h(nxt)};")
            out.append("    goto dispatch;")
    elif op in ("fence", "fence.i"):
        out.append("    /* fence */")
    elif op in ("ecall", "ebreak"):
        out.append(f"    rv_trap({_h(a)}); return;")
    elif op.startswith("csrr"):
        csr = imm & 0xFFF
        val = {0xC00: "rv_cycles()", 0xC01: "rv_time_us()", 0xC02: "rv_cycles()",
               0xC80: "0UL", 0xC81: "0UL", 0xC82: "0UL"}.get(csr, "0UL")
        setd(val)
    elif op == "lr.w":
        setd(f"RV_LW({A})")
    elif op == "sc.w":
        out.append(f"    RV_SW({A}, {B});")
        setd("0UL")
    elif op.startswith("amo"):
        kind = op[3:-2]
        fn = {"swap": "{b}", "add": "t + {b}", "xor": "t ^ {b}", "and": "t & {b}", "or": "t | {b}",
              "min": "((int32_t)t < (int32_t){b} ? t : {b})", "max": "((int32_t)t > (int32_t){b} ? t : {b})",
              "minu": "(t < {b} ? t : {b})", "maxu": "(t > {b} ? t : {b})"}[kind].format(b=B)
        out.append(f"    rv_t = RV_LW({A}); {{ uint32_t t = rv_t; RV_SW({A}, {fn}); }}")
        setd("rv_t")
    else:
        raise RecompileError(f"{a:08x}: no translation for {op}")


def _goto(p: Program, target: int) -> str:
    if target in p.code or target in p.imports:
        return f"L_{target:08X}"
    raise RecompileError(f"jump to {target:08x}, which is not decoded code")


def _dispatch_tree(addrs: list, indent: str = "    ") -> list:
    """Binary search over sorted addresses: O(log n) compares on every target."""
    if len(addrs) <= 4:
        out = [f"{indent}if (rv_pc == {_h(x)}) goto L_{x:08X};" for x in addrs]
        return out
    mid = len(addrs) // 2
    out = [f"{indent}if (rv_pc < {_h(addrs[mid])}) {{"]
    out += _dispatch_tree(addrs[:mid], indent + "    ")
    out.append(f"{indent}}} else {{")
    out += _dispatch_tree(addrs[mid:], indent + "    ")
    out.append(f"{indent}}}")
    return out


RUNTIME_HELPERS = r"""
/* ---- RISC-V semantics ---- */
static uint32_t rv_sra(uint32_t a, unsigned n) {
    if (!n) return a;
    return (a >> n) | ((a & 0x80000000UL) ? ~(0xFFFFFFFFUL >> n) : 0UL);
}
static uint32_t rv_divu(uint32_t a, uint32_t b) { return b ? a / b : 0xFFFFFFFFUL; }
static uint32_t rv_remu(uint32_t a, uint32_t b) { return b ? a % b : a; }
static uint32_t rv_div(uint32_t a, uint32_t b) {
    uint32_t ua, ub, q;
    if (!b) return 0xFFFFFFFFUL;
    if (a == 0x80000000UL && b == 0xFFFFFFFFUL) return a;
    ua = (a & 0x80000000UL) ? 0UL - a : a;
    ub = (b & 0x80000000UL) ? 0UL - b : b;
    q = ua / ub;
    return ((a ^ b) & 0x80000000UL) ? 0UL - q : q;
}
static uint32_t rv_rem(uint32_t a, uint32_t b) {
    uint32_t ua, ub, r;
    if (!b) return a;
    if (a == 0x80000000UL && b == 0xFFFFFFFFUL) return 0;
    ua = (a & 0x80000000UL) ? 0UL - a : a;
    ub = (b & 0x80000000UL) ? 0UL - b : b;
    r = ua % ub;
    return (a & 0x80000000UL) ? 0UL - r : r;
}
static uint32_t rv_mulhu(uint32_t a, uint32_t b) {
    uint32_t a0 = a & 0xFFFFUL, a1 = a >> 16, b0 = b & 0xFFFFUL, b1 = b >> 16;
    uint32_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint32_t mid = (p00 >> 16) + (p01 & 0xFFFFUL) + (p10 & 0xFFFFUL);
    return p11 + (p01 >> 16) + (p10 >> 16) + (mid >> 16);
}
static uint32_t rv_mulh(uint32_t a, uint32_t b) {
    uint32_t h = rv_mulhu(a, b);
    if (a & 0x80000000UL) h -= b;
    if (b & 0x80000000UL) h -= a;
    return h;
}
static uint32_t rv_mulhsu(uint32_t a, uint32_t b) {
    uint32_t h = rv_mulhu(a, b);
    if (a & 0x80000000UL) h -= b;
    return h;
}
static uint32_t rv_cycles(void) { return prg32_ticks_ms() * 160000UL; }
static uint32_t rv_time_us(void) { return prg32_ticks_ms() * 1000UL; }

/* ---- memory: little-endian, as on the RISC-V core ---- */
#if defined(__m68k__) || defined(__mc68000__) || \
    (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define RV_BIG 1
#endif
#ifdef __CC65__
#define RV_OFF(a) ((unsigned int)((a) - RV_BASE))
#else
#define RV_OFF(a) ((uint32_t)((a) - RV_BASE))
#endif
#define RV_LBU(a) ((uint32_t)rv_mem[RV_OFF(a)])
#ifndef RV_BIG
#ifdef __CC65__
#define RV_LHU(a) ((uint32_t)*(uint16_t *)(rv_mem + RV_OFF(a)))
#define RV_LW(a) (*(uint32_t *)(rv_mem + RV_OFF(a)))
#define RV_SH(a, v) (*(uint16_t *)(rv_mem + RV_OFF(a)) = (uint16_t)(v))
#define RV_SW(a, v) (*(uint32_t *)(rv_mem + RV_OFF(a)) = (uint32_t)(v))
#else
static uint32_t rv_lhu(uint32_t a) { uint16_t v; memcpy(&v, rv_mem + RV_OFF(a), 2); return v; }
static uint32_t rv_lw(uint32_t a) { uint32_t v; memcpy(&v, rv_mem + RV_OFF(a), 4); return v; }
static void rv_sh(uint32_t a, uint32_t v) { uint16_t w = (uint16_t)v; memcpy(rv_mem + RV_OFF(a), &w, 2); }
static void rv_sw(uint32_t a, uint32_t v) { memcpy(rv_mem + RV_OFF(a), &v, 4); }
#define RV_LHU(a) rv_lhu(a)
#define RV_LW(a) rv_lw(a)
#define RV_SH(a, v) rv_sh((a), (v))
#define RV_SW(a, v) rv_sw((a), (v))
#endif
#define RV_SB(a, v) (rv_mem[RV_OFF(a)] = (uint8_t)(v))
#define rv_host16(g) rv_host8(g)
#define rv_sync8(g, n) ((void)(g), (void)(n))
#define rv_sync16(g, n) ((void)(g), (void)(n))
#else
/* The 68000 is big-endian: rv_sw16 holds the same bytes with each 16-bit
 * pair swapped, so RGB565 arrays read natively; every store updates both. */
static uint8_t rv_sw16[RV_MEM_SIZE] __attribute__((aligned(4)));
static uint32_t rv_lhu(uint32_t a) {
    uint32_t o = RV_OFF(a);
    if (o & 1) return rv_mem[o] | ((uint32_t)rv_mem[o + 1] << 8);
    return *(uint16_t *)(rv_sw16 + o);
}
static uint32_t rv_lw(uint32_t a) {
    uint32_t o = RV_OFF(a);
    if (o & 1) return rv_mem[o] | ((uint32_t)rv_mem[o + 1] << 8) |
                      ((uint32_t)rv_mem[o + 2] << 16) | ((uint32_t)rv_mem[o + 3] << 24);
    return *(uint16_t *)(rv_sw16 + o) | ((uint32_t)*(uint16_t *)(rv_sw16 + o + 2) << 16);
}
static void rv_sb(uint32_t a, uint32_t v) {
    uint32_t o = RV_OFF(a);
    rv_mem[o] = (uint8_t)v;
    rv_sw16[o ^ 1] = (uint8_t)v;
}
static void rv_sh(uint32_t a, uint32_t v) { rv_sb(a, v); rv_sb(a + 1, v >> 8); }
static void rv_sw(uint32_t a, uint32_t v) {
    rv_sb(a, v); rv_sb(a + 1, v >> 8); rv_sb(a + 2, v >> 16); rv_sb(a + 3, v >> 24);
}
#define RV_LHU(a) rv_lhu(a)
#define RV_LW(a) rv_lw(a)
#define RV_SB(a, v) rv_sb((a), (v))
#define RV_SH(a, v) rv_sh((a), (v))
#define RV_SW(a, v) rv_sw((a), (v))
static const void *rv_host16(uint32_t g) { return g ? (const void *)(rv_sw16 + RV_OFF(g)) : 0; }
static void rv_sync8(uint32_t g, uint32_t n) {
    uint32_t o = RV_OFF(g), i;
    for (i = 0; i < n; ++i) rv_sw16[(o + i) ^ 1] = rv_mem[o + i];
}
static void rv_sync16(uint32_t g, uint32_t n) {
    uint32_t o = RV_OFF(g), i;
    for (i = 0; i < n; ++i) rv_mem[o + i] = rv_sw16[(o + i) ^ 1];
}
#endif

static const void *rv_host8(uint32_t g) { return g ? (const void *)(rv_mem + RV_OFF(g)) : 0; }

static prg32_indexed_sprite_t rv_spr[4];
static uint32_t rv_spr_g[4];
static unsigned char rv_spr_next;

static uint32_t rv_guest(const void *p) {
    const uint8_t *b = (const uint8_t *)p;
    unsigned char i;
    if (!p) return 0;
    if (b >= rv_mem && b < rv_mem + RV_MEM_SIZE) return RV_BASE + (uint32_t)(b - rv_mem);
#ifdef RV_BIG
    if (b >= rv_sw16 && b < rv_sw16 + RV_MEM_SIZE) return RV_BASE + (uint32_t)(b - rv_sw16);
#endif
    for (i = 0; i < 4; ++i) {
        if (!rv_spr_g[i]) continue;
        if (p == (const void *)PRG32_SPRITE_INDEXED(&rv_spr[i])) return rv_spr_g[i] | 1u;
        if (p == (const void *)PRG32_SPRITE_BITPLANES(&rv_spr[i])) return rv_spr_g[i] | 3u;
    }
    return 0;
}

static uint32_t rv_ret_str(const char *s) {
    static unsigned char which;
    uint32_t g = RV_STR + (which ? 64u : 0u), i = 0;
    which ^= 1;
    if (!s) return 0;
    while (s[i] && i < 63) { RV_SB(g + i, (uint8_t)s[i]); ++i; }
    RV_SB(g + i, 0);
    return g;
}

static const void *rv_sprite_ptr(uint32_t g);

static void rv_bad_jump(uint32_t pc) {
    prg32_debug("recompiled cartridge: jump to unknown address %lx", (unsigned long)pc);
}
static void rv_trap(uint32_t pc) {
    prg32_debug("recompiled cartridge: ecall/ebreak at %lx", (unsigned long)pc);
}

/* prg32_debug: format with the guest's arguments (a1..a7, then the stack) */
static uint32_t rv_vararg(unsigned int n) {
    switch (n) {
    case 0: return x11; case 1: return x12; case 2: return x13; case 3: return x14;
    case 4: return x15; case 5: return x16; case 6: return x17;
    default: return RV_LW(x2 + (uint32_t)(n - 7) * 4u);
    }
}
static void rv_debug_format(void) {
    static char buf[256];
    char num[12];
    uint32_t f = x10, v, s;
    unsigned int n = 0, len = 0, width, k, neg;
    int left;
    char pad, c;
    if (!f) return;
    while ((c = (char)RV_LBU(f)) != 0 && len < 255) {
        ++f;
        if (c != '%') { buf[len++] = c; continue; }
        left = 0; pad = ' '; width = 0;
        c = (char)RV_LBU(f); ++f;
        if (c == '-') { left = 1; c = (char)RV_LBU(f); ++f; }
        if (c == '0') { pad = '0'; c = (char)RV_LBU(f); ++f; }
        while (c >= '0' && c <= '9') { width = width * 10 + (unsigned)(c - '0'); c = (char)RV_LBU(f); ++f; }
        while (c == 'l' || c == 'h' || c == 'z') { c = (char)RV_LBU(f); ++f; }
        k = 0; neg = 0;
        if (c == 's') {
            s = rv_vararg(n++);
            while (s && RV_LBU(s) && len < 255) { buf[len++] = (char)RV_LBU(s); ++s; }
            continue;
        }
        if (c == 'c') { buf[len++] = (char)rv_vararg(n++); continue; }
        if (c == '%') { buf[len++] = '%'; continue; }
        if (c == 0) break;
        v = rv_vararg(n++);
        if (c == 'd' || c == 'i') { if (v & 0x80000000UL) { neg = 1; v = 0UL - v; } }
        if (c == 'x' || c == 'X' || c == 'p') {
            do { unsigned d = (unsigned)(v & 15); num[k++] = (char)(d < 10 ? '0' + d : (c == 'X' ? 'A' : 'a') + d - 10); v >>= 4; } while (v);
        } else {
            do { num[k++] = (char)('0' + (unsigned)(v % 10)); v /= 10; } while (v);
        }
        if (neg) num[k++] = '-';
        if (!left) while (width > k && len < 255) { buf[len++] = pad; --width; }
        while (k && len < 255) { buf[len++] = num[--k]; if (width) --width; }
        while (left && width && len < 255) { buf[len++] = ' '; --width; }
    }
    buf[len] = 0;
    prg32_debug("%s", buf);
}
"""

SPRITE_PTR = r"""
/* 16-bit sprite frames, or a guest tagged pointer to a compact indexed asset
 * (bit 0 set: indexed; then bit 1: planar, as on the firmware), whose
 * descriptor is translated here and handed to the runtime as a host tag. */
static const void *rv_sprite_ptr(uint32_t g) {
    unsigned char i;
    if (!(g & 1u)) return rv_host16(g);
    for (i = 0; i < 4; ++i) if (rv_spr_g[i] == (g & ~3UL)) break;
    if (i == 4) { i = rv_spr_next; rv_spr_next = (unsigned char)((rv_spr_next + 1) & 3); }
    rv_spr_g[i] = g & ~3UL;
    rv_in_prg32_indexed_sprite_t(g & ~3UL, &rv_spr[i]);
    return (g & 2u) ? PRG32_SPRITE_BITPLANES(&rv_spr[i]) : PRG32_SPRITE_INDEXED(&rv_spr[i]);
}
"""


def emit_c(p: Program, prefix: str, stack_size: int = 16384, c64_stack_size: int = 2048) -> str:
    img = p.img
    data_end = (img.mem_size + 15) & ~15
    str_area = data_end
    lines = [
        f"/* {img.name}: RV32IMAC code recompiled to C by PRG32-retro (prg32retro/rv).",
        f" * {len(p.code)} instructions, {len(p.imports)} ABI imports, "
        f"{len(p.dispatch)} computed-jump targets. Do not edit. */",
        "#include <stdint.h>",
        "#include <stddef.h>",
        "#include <string.h>",
        '#include "prg32.h"',
        "",
        f"#define RV_BASE {_h(img.base)}",
        "#ifdef __CC65__",
        f"#define RV_STACK {c64_stack_size}UL",
        "#else",
        f"#define RV_STACK {stack_size}UL",
        "#endif",
        f"#define RV_STR (RV_BASE + {str_area}UL)",
        f"#define RV_MEM_SIZE ({str_area + 128}UL + RV_STACK)",
        "",
        "static uint32_t " + ", ".join(f"x{i}" for i in range(1, 32)) + ", rv_pc, rv_t;",
        "/* 4-byte aligned, so host pointers keep the guest's low address bits (sprite tags) */",
        "#ifdef __CC65__",
        '#pragma data-name (push, "RVDATA")',
        "static uint8_t rv_mem[RV_MEM_SIZE] = {",
        "#else",
        "static uint8_t rv_mem[RV_MEM_SIZE] __attribute__((aligned(4))) = {",
        "#endif",
    ]
    data = img.data
    for i in range(0, len(data), 24):
        lines.append("    " + ",".join(str(b) for b in data[i:i + 24]) + ",")
    if not data:
        lines.append("    0")
    lines.append("};")
    lines.append("#ifdef __CC65__")
    lines.append("#pragma data-name (pop)")
    lines.append("#endif")
    lines.append(RUNTIME_HELPERS)
    done: set = set()
    lines.append(thunks.marshal_code("prg32_indexed_sprite_t", done))
    lines.append(SPRITE_PTR)
    lines.append(thunks.imports_code(p.imports.values(), done))
    lines.append("static void rv_run(uint32_t entry) {")
    lines.append("    x1 = 0; x2 = RV_BASE + RV_MEM_SIZE; x10 = 0; rv_pc = entry;")
    lines.append("dispatch:")
    lines.append("    if (rv_pc == 0UL) return;")
    lines += _dispatch_tree(sorted(p.dispatch))
    lines.append("    rv_bad_jump(rv_pc);")
    lines.append("    return;")
    order = sorted(set(p.code) | set(p.imports))
    falls: dict = {}
    for i, a in enumerate(order):
        if a in p.imports:
            continue
        ins = p.code[a]
        if ins.op in ("jal", "jalr", "ecall", "ebreak"):
            continue
        nxt = a + ins.size
        if i + 1 >= len(order) or order[i + 1] != nxt:
            if nxt not in p.code and nxt not in p.imports:
                raise RecompileError(f"{a:08x}: falls through to {nxt:08x}, which is not decoded")
            falls[a] = nxt
            p.labels.add(nxt)
    for a in order:
        if a in p.labels or a in p.dispatch or a in p.imports:
            sym = img.symbols.get(a)
            lines.append(f"L_{a:08X}:" + (f" /* {sym} */" if sym else ""))
        if a in p.imports:
            idx = p.imports[a]
            lines.append(f"    rv_imp_{idx}(); /* {abi_data.NAMES[idx]} */")
            lines.append("    rv_pc = x1;")
            lines.append("    goto dispatch;")
            continue
        _emit_insn(p, p.code[a], lines)
        if a in falls:
            lines.append(f"    goto L_{falls[a]:08X};")
    lines.append("}")
    # labels used by fall-through gotos were added late: make sure they exist
    text = "\n".join(lines)
    lines = [text]
    lines += [
        "",
        "#ifdef RV_BIG",
        "static void rv_shadow(void) {",
        "    static unsigned char done;",
        "    uint32_t i;",
        "    if (done) return;",
        "    done = 1;",
        "    for (i = 0; i < RV_MEM_SIZE; ++i) rv_sw16[i ^ 1] = rv_mem[i];",
        "}",
        "#else",
        "#define rv_shadow() ((void)0)",
        "#endif",
    ]
    for kind in ("init", "update", "draw"):
        lines.append(f"void {prefix}_{kind}(void) {{ rv_shadow(); rv_run({_h(img.entries[kind])}); }}")
    lines.append("")
    return "\n".join(lines)


def recompile(img: Image, prefix: str = "rvgame") -> tuple[str, Program]:
    p = Program(img)
    p.discover()
    # every fall-through or goto target must be a decoded address
    return emit_c(p, prefix), p
