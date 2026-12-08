"""A GNU-as subset assembler for PRG32 RISC-V cartridges (RV32IM + pseudo-instructions).

The .S source is run through pcpp (as `gcc -x assembler-with-cpp` would),
assembled into an RV32 image laid out as the upstream builder does (text,
then rodata, data and bss, from 0x40800000), and handed to the recompiler,
which lifts it to C. Calls to prg32_* functions the file does not define get
the same ABI stubs the upstream portable builder emits (la t0, __prg32_abi;
lw t0, 0(t0); lw t1, off(t0); jr t1), so a lifted .S file and the .prg32
built from it are translated by the same code.

Supported: labels (also numeric local labels with 1f/1b), .text/.data/
.rodata/.bss/.section, .global/.globl/.local/.type/.size/.option/.file/
.attribute (accepted), .equ/.set, .word/.long/.4byte, .half/.short/.2byte,
.byte, .ascii/.asciz/.string, .zero/.space/.skip, .align/.p2align/.balign,
.rept/.endr; expressions with + - * / % << >> & | ^ ~ and parentheses, %hi,
%lo, %pcrel_hi, %pcrel_lo; every RV32I and M instruction and the pseudo
instructions of the RISC-V assembly manual (li, la, lla, mv, not, neg, seqz,
snez, sltz, sgtz, beqz, bnez, blez, bgez, bltz, bgtz, bgt, ble, bgtu, bleu,
j, jr, jal, jalr, ret, call, tail, nop). Code that stores into its own text
section, or uses fence.i, is refused: self-modifying code cannot be
translated statically.
"""
from __future__ import annotations

import io
import re
from pathlib import Path

from pcpp.preprocessor import Action, OutputDirective, Preprocessor

from .. import abi_data
from .recomp import Image

BASE = 0x40800000

REGS = {f"x{i}": i for i in range(32)}
REGS.update({"zero": 0, "ra": 1, "sp": 2, "gp": 3, "tp": 4, "t0": 5, "t1": 6, "t2": 7,
             "s0": 8, "fp": 8, "s1": 9, "t3": 28, "t4": 29, "t5": 30, "t6": 31})
REGS.update({f"a{i}": 10 + i for i in range(8)})
REGS.update({f"s{i}": 16 + i for i in range(2, 12)})
REGS.update({f"t{i}": 25 + i for i in range(3, 7)})

R_OPS = {"add": (0, 0), "sub": (0, 0x20), "sll": (1, 0), "slt": (2, 0), "sltu": (3, 0),
         "xor": (4, 0), "srl": (5, 0), "sra": (5, 0x20), "or": (6, 0), "and": (7, 0),
         "mul": (0, 1), "mulh": (1, 1), "mulhsu": (2, 1), "mulhu": (3, 1), "div": (4, 1),
         "divu": (5, 1), "rem": (6, 1), "remu": (7, 1)}
I_OPS = {"addi": 0, "slti": 2, "sltiu": 3, "xori": 4, "ori": 6, "andi": 7}
SHIFT_OPS = {"slli": (1, 0), "srli": (5, 0), "srai": (5, 0x20)}
LOADS = {"lb": 0, "lh": 1, "lw": 2, "lbu": 4, "lhu": 5}
STORES = {"sb": 0, "sh": 1, "sw": 2}
BRANCHES = {"beq": 0, "bne": 1, "blt": 4, "bge": 5, "bltu": 6, "bgeu": 7}
SECTION_ORDER = ("text", "rodata", "data", "bss")


class AsmError(Exception):
    pass


# ---- preprocessing ----

class _Pre(Preprocessor):
    def __init__(self):
        super().__init__()
        self.line_directive = None

    def on_error(self, file, line, msg):
        raise AsmError(f"{file}:{line}: {msg}")

    def on_directive_unknown(self, directive, toks, ifpassthru, precedingtoks):
        raise OutputDirective(Action.IgnoreAndRemove)       # '# comment' lines

    def on_include_not_found(self, is_malformed, is_system_include, curdir, includepath):
        raise AsmError(f"cannot find include file {includepath}")


def preprocess(path: Path, defines=()) -> str:
    pp = _Pre()
    pp.add_path(str(path.parent))
    for d in defines:
        pp.define(d.replace("=", " ", 1))
    pp.parse(path.read_text(encoding="utf-8", errors="replace"), str(path))
    out = io.StringIO()
    pp.write(out)
    return out.getvalue()


# ---- expressions ----

_TOK = re.compile(r"\s*(?:(0[xX][0-9a-fA-F]+|0[bB][01]+|\d+[fb]?|\d+)|('(?:\\.|[^'])')|"
                  r"(%\w+)|([A-Za-z_.$][\w.$]*)|(<<|>>|[-+*/%&|^~()]))")


class _Expr:
    def __init__(self, text: str, resolve):
        self.toks = []
        pos = 0
        text = text.strip()
        while pos < len(text):
            m = _TOK.match(text, pos)
            if not m or m.end() == pos:
                raise AsmError(f"cannot read expression '{text}'")
            pos = m.end()
            num, ch, pct, name, op = m.groups()
            if num is not None:
                if num[-1] in "fb" and num[:-1].isdigit():
                    self.toks.append(("sym", num))
                else:
                    self.toks.append(("num", int(num, 0)))
            elif ch is not None:
                body = ch[1:-1]
                self.toks.append(("num", ord(_unescape(body)[0])))
            elif pct is not None:
                self.toks.append(("fn", pct))
            elif name is not None:
                self.toks.append(("sym", name))
            else:
                self.toks.append(("op", op))
        self.i = 0
        self.resolve = resolve

    def peek(self):
        return self.toks[self.i] if self.i < len(self.toks) else (None, None)

    def take(self):
        t = self.peek()
        self.i += 1
        return t

    def parse(self) -> int:
        v = self.binary(0)
        if self.i != len(self.toks):
            raise AsmError("trailing characters in expression")
        return v

    PREC = [("|",), ("^",), ("&",), ("<<", ">>"), ("+", "-"), ("*", "/", "%")]

    def binary(self, level: int) -> int:
        if level == len(self.PREC):
            return self.unary()
        v = self.binary(level + 1)
        while True:
            k, op = self.peek()
            if k == "op" and op in self.PREC[level]:
                self.take()
                r = self.binary(level + 1)
                if op == "+": v = v + r
                elif op == "-": v = v - r
                elif op == "*": v = v * r
                elif op == "/": v = int(v / r) if r else 0
                elif op == "%": v = v - int(v / r) * r if r else 0
                elif op == "<<": v = v << r
                elif op == ">>": v = v >> r
                elif op == "&": v = v & r
                elif op == "|": v = v | r
                elif op == "^": v = v ^ r
            else:
                return v

    def unary(self) -> int:
        k, v = self.take()
        if k == "op" and v == "-":
            return -self.unary()
        if k == "op" and v == "+":
            return self.unary()
        if k == "op" and v == "~":
            return ~self.unary()
        if k == "op" and v == "(":
            r = self.binary(0)
            if self.take() != ("op", ")"):
                raise AsmError("missing )")
            return r
        if k == "num":
            return v
        if k == "sym":
            return self.resolve(v)
        if k == "fn":
            if self.take() != ("op", "("):
                raise AsmError(f"{v} needs (...)")
            inner = self.binary(0)
            if self.take() != ("op", ")"):
                raise AsmError("missing )")
            return self.resolve_fn(v, inner)
        raise AsmError("bad expression")

    def resolve_fn(self, fn: str, v: int) -> int:
        if fn in ("%hi", "%pcrel_hi"):
            return ((v + 0x800) >> 12) & 0xFFFFF
        if fn in ("%lo", "%pcrel_lo"):
            return _sx(v & 0xFFF, 12)
        raise AsmError(f"unsupported {fn}")


def _sx(v: int, bits: int) -> int:
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def _unescape(s: str) -> str:
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s):
            i += 1
            e = s[i]
            if e in "01234567":
                j = i
                while j < len(s) and j < i + 3 and s[j] in "01234567":
                    j += 1
                out.append(chr(int(s[i:j], 8)))
                i = j
                continue
            if e == "x":
                j = i + 1
                while j < len(s) and s[j] in "0123456789abcdefABCDEF":
                    j += 1
                out.append(chr(int(s[i + 1:j], 16) & 0xFF))
                i = j
                continue
            out.append({"n": "\n", "t": "\t", "r": "\r", "0": "\0", "\\": "\\", '"': '"',
                        "'": "'", "a": "\a", "b": "\b", "f": "\f", "v": "\v"}.get(e, e))
        else:
            out.append(c)
        i += 1
    return "".join(out)


def _split_operands(s: str) -> list[str]:
    out, depth, cur, q = [], 0, "", None
    for ch in s:
        if q:
            cur += ch
            if ch == q and not cur.endswith("\\" + q):
                q = None
            continue
        if ch in "\"'":
            q = ch
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


# ---- encoding ----

def _r(rd, f3, rs1, rs2, f7, opc=0x33):
    return (f7 << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | opc


def _i(rd, f3, rs1, imm, opc):
    if not -2048 <= imm <= 2047:
        raise AsmError(f"immediate {imm} does not fit in 12 bits")
    return ((imm & 0xFFF) << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | opc


def _s(f3, rs1, rs2, imm):
    if not -2048 <= imm <= 2047:
        raise AsmError(f"offset {imm} does not fit in 12 bits")
    imm &= 0xFFF
    return ((imm >> 5) << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | ((imm & 31) << 7) | 0x23


def _b(f3, rs1, rs2, off):
    if off & 1 or not -4096 <= off <= 4094:
        raise AsmError(f"branch offset {off} out of range")
    o = off & 0x1FFF
    return (((o >> 12) & 1) << 31) | (((o >> 5) & 0x3F) << 25) | (rs2 << 20) | (rs1 << 15) | \
        (f3 << 12) | (((o >> 1) & 0xF) << 8) | (((o >> 11) & 1) << 7) | 0x63


def _u(rd, imm20, opc):
    return ((imm20 & 0xFFFFF) << 12) | (rd << 7) | opc


def _j(rd, off):
    if off & 1 or not -(1 << 20) <= off < (1 << 20):
        raise AsmError(f"jump offset {off} out of range")
    o = off & 0x1FFFFF
    return (((o >> 20) & 1) << 31) | (((o >> 1) & 0x3FF) << 21) | (((o >> 11) & 1) << 20) | \
        (((o >> 12) & 0xFF) << 12) | (rd << 7) | 0x6F


def _hi_lo(v: int) -> tuple[int, int]:
    lo = _sx(v & 0xFFF, 12)
    hi = ((v - lo) >> 12) & 0xFFFFF
    return hi, lo


# ---- the assembler ----

class _Item:
    __slots__ = ("section", "offset", "size", "kind", "args", "line")

    def __init__(self, section, offset, size, kind, args, line):
        self.section, self.offset, self.size, self.kind, self.args, self.line = \
            section, offset, size, kind, args, line


class Assembler:
    def __init__(self, text: str, filename: str = "game.S"):
        self.filename = filename
        self.lines = self._expand(text)
        self.equ: dict[str, int] = {}
        self.labels: dict[str, tuple[str, int]] = {}
        self.globals: set[str] = set()
        self.items: list[_Item] = []
        self.size = {s: 0 for s in SECTION_ORDER}
        self.addr: dict[str, int] = {}
        self.imports: dict[str, int] = {}       # name -> stub address
        self.local_count: dict[str, int] = {}

    # rept expansion and comment removal
    def _expand(self, text: str) -> list[tuple[int, str]]:
        raw = []
        for n, line in enumerate(text.splitlines(), 1):
            raw.append((n, _strip_comment(line)))
        out, stack = [], []
        for n, line in raw:
            s = line.strip()
            m = re.match(r"\.rept\s+(.+)$", s)
            if m:
                stack.append((int(m.group(1), 0), []))
                continue
            if s == ".endr":
                if not stack:
                    raise AsmError(f"{self.filename}:{n}: .endr without .rept")
                count, body = stack.pop()
                (stack[-1][1] if stack else out).extend(body * count)
                continue
            (stack[-1][1] if stack else out).append((n, line))
        if stack:
            raise AsmError(".rept without .endr")
        return out

    def err(self, line: int, msg: str):
        raise AsmError(f"{self.filename}:{line}: {msg}")

    # pass 1: sizes and labels
    def pass1(self):
        sec = "text"
        for n, line in self.lines:
            s = line.strip()
            while True:
                m = re.match(r"^([A-Za-z_.$][\w.$]*|\d+)\s*:\s*", s)
                if not m:
                    break
                name = m.group(1)
                if name.isdigit():
                    k = self.local_count.get(name, 0)
                    self.local_count[name] = k + 1
                    name = f".Lloc{name}${k}"
                if name in self.labels:
                    self.err(n, f"label {name} defined twice")
                self.labels[name] = (sec, self.size[sec])
                s = s[m.end():]
            if not s:
                continue
            parts = s.split(None, 1)
            op, rest = parts[0].lower(), (parts[1] if len(parts) > 1 else "")
            ops = _split_operands(rest)
            ops = [self._local_refs(o, n) for o in ops]
            if op.startswith("."):
                sec = self._directive(op, ops, rest, sec, n)
                continue
            if sec == "bss":
                self.err(n, "instruction in .bss")
            size = self._insn_size(op, ops, n)
            self.items.append(_Item(sec, self.size[sec], size, "insn", (op, ops), n))
            self.size[sec] += size

    def _local_refs(self, operand: str, line: int) -> str:
        def sub(m):
            num, d = m.group(1), m.group(2)
            k = self.local_count.get(num, 0)
            return f".Lloc{num}${k - 1 if d == 'b' else k}"
        return re.sub(r"(?<![\w.$])(\d+)([fb])(?![\w.$])", sub, operand)

    def _align(self, sec: str, a: int, line: int, fill: int = 0):
        pad = (-self.size[sec]) % a
        if pad:
            self.items.append(_Item(sec, self.size[sec], pad, "fill", (fill, pad), line))
            self.size[sec] += pad

    def _directive(self, op, ops, rest, sec, n):
        if op in (".text", ".data", ".rodata", ".bss"):
            return op[1:]
        if op == ".section":
            name = ops[0] if ops else ".text"
            for s in ("text", "rodata", "data", "bss"):
                if name == f".{s}" or name.startswith(f".{s}.") or (s == "data" and name.startswith(".sdata")) \
                        or (s == "bss" and name.startswith(".sbss")) or (s == "rodata" and name.startswith(".srodata")):
                    if s == "text" and len(ops) > 1 and "w" in ops[1]:
                        self.err(n, "writable text section: self-modifying code cannot be translated")
                    return s
            self.err(n, f"unsupported section {name}")
        if op in (".global", ".globl"):
            self.globals.update(o.strip() for o in ops)
            return sec
        if op in (".local", ".type", ".size", ".option", ".file", ".attribute", ".ident",
                  ".cfi_startproc", ".cfi_endproc", ".hidden", ".weak", ".p2alignl"):
            return sec
        if op in (".equ", ".set"):
            self.equ[ops[0]] = self.eval(ops[1], n, allow_labels=False)
            return sec
        if op in (".align", ".p2align"):
            self._align(sec, 1 << self.eval(ops[0], n, False), n)
            return sec
        if op == ".balign":
            self._align(sec, self.eval(ops[0], n, False), n)
            return sec
        if op in (".word", ".long", ".4byte", ".half", ".short", ".2byte", ".byte"):
            width = 4 if op in (".word", ".long", ".4byte") else 2 if op in (".half", ".short", ".2byte") else 1
            for o in ops:
                self.items.append(_Item(sec, self.size[sec], width, "data", (width, o), n))
                self.size[sec] += width
            return sec
        if op in (".ascii", ".asciz", ".string"):
            for o in ops:
                o = o.strip()
                if not (o.startswith('"') and o.endswith('"')):
                    self.err(n, f"{op} needs a string")
                data = _unescape(o[1:-1]).encode("latin-1") + (b"\0" if op != ".ascii" else b"")
                self.items.append(_Item(sec, self.size[sec], len(data), "bytes", data, n))
                self.size[sec] += len(data)
            return sec
        if op in (".zero", ".space", ".skip"):
            count = self.eval(ops[0], n, False)
            fill = self.eval(ops[1], n, False) if len(ops) > 1 else 0
            self.items.append(_Item(sec, self.size[sec], count, "fill", (fill, count), n))
            self.size[sec] += count
            return sec
        self.err(n, f"unsupported directive {op}")

    def _insn_size(self, op, ops, n) -> int:
        if op == "li":
            try:
                v = self.eval(ops[1], n, allow_labels=False)
            except AsmError:
                return 8
            v = _sx(v & 0xFFFFFFFF, 32)
            return 4 if -2048 <= v <= 2047 or (v & 0xFFF) == 0 else 8
        if op in ("la", "lla", "call", "tail"):
            return 8
        if op in LOADS and len(ops) == 2 and "(" not in ops[1] and not ops[1].startswith("%"):
            return 8            # lw rd, symbol
        if op in STORES and len(ops) == 3:
            return 8            # sw rs, symbol, rt
        if op == "fence.i":
            self.err(n, "fence.i: self-modifying code cannot be translated")
        return 4

    def layout(self):
        a = BASE
        for s in SECTION_ORDER:
            a = (a + 3) & ~3
            self.addr[s] = a
            a += self.size[s]
            if s == "text":
                self.stub_start = a - 20 * len(self.import_names)
        self.end = a

    def sym(self, name: str, line: int, allow_labels: bool = True) -> int:
        if name in self.equ:
            return self.equ[name]
        if allow_labels and name in self.labels:
            sec, off = self.labels[name]
            return self.addr[sec] + off
        if allow_labels and name in self.imports:
            return self.imports[name]
        raise AsmError(f"{self.filename}:{line}: undefined symbol {name}")

    def eval(self, text: str, line: int, allow_labels: bool = True) -> int:
        e = _Expr(text, lambda s: self.sym(s, line, allow_labels))
        try:
            return e.parse()
        except AsmError as exc:
            if str(exc).startswith(self.filename):
                raise
            raise AsmError(f"{self.filename}:{line}: {exc}") from exc

    def collect_imports(self):
        """Undefined prg32_* call targets become ABI stubs after the text section."""
        names = []
        for it in self.items:
            if it.kind == "insn" and it.args[0] in ("call", "tail", "jal", "j"):
                target = it.args[1][-1]
                if target not in self.labels and target not in self.equ:
                    if target not in abi_data.INDEX:
                        self.err(it.line, f"call to {target}, which is neither defined here nor a "
                                          "PRG32 ABI function")
                    if target not in names:
                        names.append(target)
        self.import_names = names
        self.size["text"] += 20 * len(names)
        self.data_raw = self.size["data"]
        self.size["data"] = (self.size["data"] + 3) & ~3
        self.abi_var_off = self.size["data"]
        self.size["data"] += 4

    # pass 2: encode
    def pass2(self) -> bytearray:
        img = bytearray(self.end - BASE)
        for i, name in enumerate(self.import_names):
            self.imports[name] = self.stub_start + 20 * i
        abi_var = self.addr["data"] + self.abi_var_off
        for it in self.items:
            pos = self.addr[it.section] + it.offset
            if it.section == "bss":
                continue
            o = pos - BASE
            if it.kind == "fill":
                fill, count = it.args
                img[o:o + count] = bytes([fill & 0xFF]) * count
            elif it.kind == "bytes":
                img[o:o + len(it.args)] = it.args
            elif it.kind == "data":
                width, expr = it.args
                v = self.eval(expr, it.line) & ((1 << (8 * width)) - 1)
                if self.addr["text"] <= v < self.stub_start:
                    self.address_taken.add(v)
                img[o:o + width] = v.to_bytes(width, "little")
            else:
                self._cur_size = it.size
                words = self.encode(it.args[0], it.args[1], pos, it.line)
                if 4 * len(words) != it.size:
                    self.err(it.line, f"internal size mismatch for {it.args[0]}")
                for k, w in enumerate(words):
                    img[o + 4 * k:o + 4 * k + 4] = (w & 0xFFFFFFFF).to_bytes(4, "little")
        for i, name in enumerate(self.import_names):
            s = self.stub_start + 20 * i
            hi, lo = _hi_lo(abi_var - s)
            off = 20 + 4 * abi_data.INDEX[name]
            words = [_u(5, hi, 0x17), _i(5, 0, 5, lo, 0x13), _i(5, 2, 5, 0, 0x03),
                     _i(6, 2, 5, off, 0x03), _i(0, 0, 6, 0, 0x67)]
            o = s - BASE
            for k, w in enumerate(words):
                img[o + 4 * k:o + 4 * k + 4] = w.to_bytes(4, "little")
        bss_from = self.addr["bss"] - BASE
        self._sections = {sec: bytes(img[self.addr[sec] - BASE:self.addr[sec] - BASE + self.size[sec]])
                          for sec in ("rodata", "data")}
        self._sections["text"] = bytes(img[self.addr["text"] - BASE:self.stub_start - BASE])
        self._sections["data"] = self._sections["data"][:self.data_raw]
        return img[:bss_from]

    def reg(self, s: str, line: int) -> int:
        r = REGS.get(s.strip().lower())
        if r is None:
            self.err(line, f"not a register: {s}")
        return r

    def mem(self, s: str, line: int) -> tuple[int, int]:
        m = re.match(r"^(.*)\(\s*([\w]+)\s*\)$", s.strip())
        if not m:
            self.err(line, f"expected offset(register): {s}")
        off = self.eval(m.group(1), line) if m.group(1).strip() else 0
        return off, self.reg(m.group(2), line)

    def encode(self, op: str, ops: list, pc: int, n: int) -> list[int]:
        R = lambda i: self.reg(ops[i], n)             # noqa: E731
        if op not in STORES and op not in BRANCHES and op not in ("la", "lla") and ops:
            r0 = REGS.get(ops[0].strip().lower())
            if r0 is not None:
                self._la_text.pop(r0, None)
        E = lambda i: self.eval(ops[i], n)            # noqa: E731

        def rel(i):
            return E(i) - pc

        if op in R_OPS:
            f3, f7 = R_OPS[op]
            return [_r(R(0), f3, R(1), R(2), f7)]
        if op in I_OPS:
            return [_i(R(0), I_OPS[op], R(1), E(2), 0x13)]
        if op in SHIFT_OPS:
            f3, f7 = SHIFT_OPS[op]
            sh = E(2)
            if not 0 <= sh < 32:
                self.err(n, f"shift amount {sh} out of range")
            return [_r(R(0), f3, R(1), sh, f7, 0x13)]
        if op in LOADS:
            if len(ops) == 2 and "(" not in ops[1] and not ops[1].startswith("%"):
                hi, lo = _hi_lo(E(1) - pc)
                return [_u(R(0), hi, 0x17), _i(R(0), LOADS[op], R(0), lo, 0x03)]
            off, base = self.mem(ops[1], n)
            return [_i(R(0), LOADS[op], base, off, 0x03)]
        if op in STORES:
            if len(ops) == 3:
                hi, lo = _hi_lo(E(1) - pc)
                return [_u(R(2), hi, 0x17), _s(STORES[op], R(2), R(0), lo)]
            off, base = self.mem(ops[1], n)
            self._check_smc(base, n)
            return [_s(STORES[op], base, R(0), off)]
        if op in BRANCHES:
            return [_b(BRANCHES[op], R(0), R(1), rel(2))]
        swapped = {"bgt": "blt", "ble": "bge", "bgtu": "bltu", "bleu": "bgeu"}
        if op in swapped:
            return [_b(BRANCHES[swapped[op]], R(1), R(0), rel(2))]
        zb = {"beqz": ("beq", False), "bnez": ("bne", False), "bltz": ("blt", False),
              "bgez": ("bge", False), "blez": ("bge", True), "bgtz": ("blt", True)}
        if op in zb:
            base, swap = zb[op]
            a, b = (0, R(0)) if swap else (R(0), 0)
            return [_b(BRANCHES[base], a, b, rel(1))]
        if op == "lui":
            return [_u(R(0), E(1), 0x37)]
        if op == "auipc":
            return [_u(R(0), E(1), 0x17)]
        if op == "jal":
            if len(ops) == 1:
                return [_j(1, rel(0))]
            return [_j(R(0), rel(1))]
        if op == "j":
            return [_j(0, rel(0))]
        if op == "jalr":
            if len(ops) == 1:
                return [_i(1, 0, R(0), 0, 0x67)]
            if len(ops) == 2:
                off, base = self.mem(ops[1], n)
                return [_i(R(0), 0, base, off, 0x67)]
            return [_i(R(0), 0, R(1), E(2), 0x67)]
        if op == "jr":
            return [_i(0, 0, R(0), 0, 0x67)]
        if op == "ret":
            return [_i(0, 0, 1, 0, 0x67)]
        if op in ("call", "tail"):
            rd, tmp = (1, 1) if op == "call" else (0, 6)
            hi, lo = _hi_lo(rel(len(ops) - 1))
            return [_u(tmp, hi, 0x17), _i(rd, 0, tmp, lo, 0x67)]
        if op == "nop":
            return [_i(0, 0, 0, 0, 0x13)]
        if op == "li":
            v = _sx(E(1) & 0xFFFFFFFF, 32)
            rd = R(0)
            if -2048 <= v <= 2047:
                words = [_i(rd, 0, 0, v, 0x13)]
            else:
                hi, lo = _hi_lo(v)
                words = [_u(rd, hi, 0x37)] + ([_i(rd, 0, rd, lo, 0x13)] if lo else [])
            if self._cur_size == 8 and len(words) == 1:
                words.append(_i(0, 0, 0, 0, 0x13))          # sized before .equ was known
            return words
        if op in ("la", "lla"):
            hi, lo = _hi_lo(rel(1))
            target = ops[1].strip()
            if target in self.labels and self.labels[target][0] == "text":
                self._la_text[R(0)] = target
                self.address_taken.add(self.sym(target, n))
            else:
                self._la_text.pop(R(0), None)
            return [_u(R(0), hi, 0x17), _i(R(0), 0, R(0), lo, 0x13)]
        if op == "mv":
            return [_i(R(0), 0, R(1), 0, 0x13)]
        if op == "not":
            return [_i(R(0), 4, R(1), -1, 0x13)]
        if op == "neg":
            return [_r(R(0), 0, 0, R(1), 0x20)]
        if op == "seqz":
            return [_i(R(0), 3, R(1), 1, 0x13)]
        if op == "snez":
            return [_r(R(0), 3, 0, R(1), 0)]
        if op == "sltz":
            return [_r(R(0), 2, R(1), 0, 0)]
        if op == "sgtz":
            return [_r(R(0), 2, 0, R(1), 0)]
        if op in ("ecall", "ebreak"):
            return [0x00000073 if op == "ecall" else 0x00100073]
        if op == "fence":
            return [0x0FF0000F]
        self.err(n, f"unsupported instruction {op}")

    def _check_smc(self, base: int, line: int):
        if base in self._la_text:
            self.err(line, f"store through a pointer to code ({self._la_text[base]}): "
                           "self-modifying code cannot be translated")

    def assemble(self, entry_prefix: str | None = None) -> Image:
        self._la_text: dict[int, str] = {}
        self.address_taken: set[int] = set()
        self._cur_size = 4
        self.pass1()
        self.collect_imports()
        self.layout()
        data = self.pass2()
        prefixes = {}
        for name in self.globals | set(self.labels):
            m = re.match(r"^(\w+)_(init|update|draw)$", name)
            if m and name in self.labels and self.labels[name][0] == "text":
                prefixes.setdefault(m.group(1), set()).add(m.group(2))
        full = sorted(p for p, k in prefixes.items() if k == {"init", "update", "draw"})
        if entry_prefix is None:
            glob = [p for p in full if all(f"{p}_{k}" in self.globals for k in ("init", "update", "draw"))]
            choice = glob or full
            if len(choice) != 1:
                raise AsmError(f"{self.filename}: cannot tell the entry points (found "
                               f"{', '.join(choice) or 'none'}); pass --entry-prefix")
            entry_prefix = choice[0]
        elif entry_prefix not in full:
            raise AsmError(f"{self.filename}: no {entry_prefix}_init/_update/_draw in the text section")
        entries = {k: self.sym(f"{entry_prefix}_{k}", 0) for k in ("init", "update", "draw")}
        symbols = {}
        hints = set()
        for name, (sec, off) in self.labels.items():
            a = self.addr[sec] + off
            if "$" not in name:
                symbols.setdefault(a, name)
            if sec == "text" and a < self.stub_start:
                hints.add(a)
        mem_size = self.end - BASE
        return Image(base=BASE, data=bytes(data), mem_size=mem_size, entries=entries,
                     symbols=symbols, code_hints=hints, name=Path(self.filename).stem,
                     address_taken={a for a in self.address_taken if a in hints})


def _strip_comment(line: str) -> str:
    """Remove # and // comments outside string and character literals
    (pcpp has already removed the /* */ ones)."""
    out, i = [], 0
    while i < len(line):
        c = line[i]
        if c == '"':
            j = i + 1
            while j < len(line) and line[j] != '"':
                j += 2 if line[j] == "\\" else 1
            out.append(line[i:j + 1])
            i = j + 1
            continue
        if c == "'":
            m = re.match(r"'(\\.|[^\\'])'", line[i:])
            if m:
                out.append(m.group(0))
                i += m.end()
                continue
        if c == "#" or line.startswith("//", i):
            break
        out.append(c)
        i += 1
    return "".join(out)


def assemble_file(path: Path, entry_prefix: str | None = None, defines=()) -> Image:
    text = preprocess(Path(path), defines)
    return Assembler(text, Path(path).name).assemble(entry_prefix)
