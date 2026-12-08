"""Measure a PRG32 project against the C64, Amiga and host runtime profiles.

Each source is preprocessed with pcpp against the runtime's headers and small
standard headers, then parsed with pycparser. The checks run on the syntax
tree, so comments and strings never match, and macros that alias an API call,
typedefs and function pointers to the API are seen as what they are (brief
section 6, items 2, 3 and 12). Only nodes whose coordinates lie in the
project's own files are judged; the runtime headers are trusted.

A source the parser cannot read falls back to a token scan, and the report
says so.
"""
from __future__ import annotations

import math
import os
import re
import tempfile
from dataclasses import dataclass, field
from pathlib import Path

from pycparser import c_ast, c_parser

from . import c89

PACKAGE_DIR = c89._norm(os.path.dirname(os.path.abspath(__file__)))

RUNTIME = Path(__file__).resolve().parent / "runtime"

TARGETS = ("c64", "amiga")
ALL_TARGETS = TARGETS + ("host",)

# Bytes of static data the C64 RAM build can hold next to the runtime: the
# HIBSS regions under the I/O area (7 KB + 3 KB) plus what is left of the
# 30 KB below $8000 once a typical game's code is in.
C64_DATA_WARN = 8 * 1024
C64_DATA_LIMIT = 18 * 1024
# The fit prediction's own error, from the corpus (docs/evaluation.md): within
# this many bytes of the limit the checker warns instead of deciding.
C64_FIT_MARGIN = 1024
# One EasyFlash bank holds a function's code (c64_cart.BANK_SIZE).
CART_BANK = 0x2000

CHECK_HEADERS = dict(c89.FAKE_HEADERS)
CHECK_HEADERS["stdint.h"] = c89.FAKE_HEADERS["stdint.h"].replace(
    "#endif", "typedef long long int64_t;\ntypedef unsigned long long uint64_t;\n#endif")
CHECK_HEADERS.update({
    "stdio.h": "#ifndef _STDIO_H\n#define _STDIO_H\n#include <stddef.h>\n#include <stdarg.h>\n"
               "typedef struct _FILE FILE;\nint printf(const char *f, ...);\n"
               "int sprintf(char *b, const char *f, ...);\n"
               "int snprintf(char *b, size_t n, const char *f, ...);\n"
               "int vsnprintf(char *b, size_t n, const char *f, va_list a);\n#endif\n",
    "stdarg.h": "#ifndef _STDARG_H\n#define _STDARG_H\ntypedef char *va_list;\n"
                "#define va_start(a, b) ((void)0)\n#define va_end(a) ((void)0)\n"
                "#define va_arg(a, t) (*(t *)0)\n#endif\n",
    "assert.h": "#ifndef _ASSERT_H\n#define _ASSERT_H\n#define assert(x) ((void)0)\n#endif\n",
    "limits.h": "#ifndef _LIMITS_H\n#define _LIMITS_H\n#define INT_MAX 2147483647\n"
                "#define INT_MIN (-INT_MAX-1)\n#define UINT_MAX 4294967295u\n"
                "#define CHAR_BIT 8\n#endif\n",
    "ctype.h": "#ifndef _CTYPE_H\n#define _CTYPE_H\nint isdigit(int c);\nint isalpha(int c);\n"
               "int isspace(int c);\nint toupper(int c);\nint tolower(int c);\n#endif\n",
    "inttypes.h": "#include <stdint.h>\n",
    "math.h": "#ifndef _MATH_H\n#define _MATH_H\ndouble sin(double);\ndouble cos(double);\n"
              "double sqrt(double);\ndouble atan2(double, double);\ndouble fabs(double);\n"
              "float sinf(float);\nfloat cosf(float);\nfloat sqrtf(float);\n#endif\n",
})

# Library calls a cartridge may make besides the PRG32 API, and where they exist.
LIBC = {
    "memset": ALL_TARGETS, "memcpy": ALL_TARGETS, "memmove": ALL_TARGETS,
    "memcmp": ALL_TARGETS, "strlen": ALL_TARGETS, "strcmp": ALL_TARGETS,
    "strcpy": ("c64", "host"), "abs": ("c64", "host"), "labs": ("c64", "host"),
    "sprintf": ("c64", "host"), "snprintf": ("c64", "host"), "vsnprintf": ("c64", "host"),
    "printf": ("host",), "isdigit": ("c64", "host"), "isalpha": ("c64", "host"),
    "isspace": ("c64", "host"), "toupper": ("c64", "host"), "tolower": ("c64", "host"),
}
MATH = {"sin", "cos", "sqrt", "atan2", "fabs", "sinf", "cosf", "sqrtf"}

WIDE_INTS = {"short", "int", "long", "int16_t", "uint16_t", "int32_t", "uint32_t",
             "int64_t", "uint64_t", "unsigned", "signed", "size_t", "intptr_t", "uintptr_t"}

# Sizes used for the static data estimate: C64 after the int->long widening
# of c89.py, and the 68000 with gcc.
SIZES = {
    "c64": {"char": 1, "short": 2, "int": 4, "long": 4, "long long": 8, "float": 4,
            "double": 4, "ptr": 2, "bool": 1, "_Bool": 1},
    "amiga": {"char": 1, "short": 2, "int": 4, "long": 4, "long long": 8, "float": 4,
              "double": 8, "ptr": 4, "bool": 1, "_Bool": 1},
}
TYPEDEF_BASE = {"int8_t": "char", "uint8_t": "char", "int16_t": "short", "uint16_t": "short",
                "int32_t": "long", "uint32_t": "long", "int64_t": "long long",
                "uint64_t": "long long", "size_t": "int", "uintptr_t": "int",
                "intptr_t": "int", "ptrdiff_t": "int", "bool": "bool"}


@dataclass
class Finding:
    level: str      # "error" | "warning"
    message: str


@dataclass
class Report:
    used_api: dict[str, int] = field(default_factory=dict)
    findings: dict[str, list[Finding]] = field(default_factory=lambda: {t: [] for t in ALL_TARGETS})
    static_bytes: dict[str, int] = field(default_factory=dict)
    parsed: bool = True
    c64_estimate: dict | None = None
    c64_cart: bool = False          # too big for RAM; fits as an EasyFlash .crt

    def ok(self, target: str) -> bool:
        return not any(f.level == "error" for f in self.findings[target])

    def add(self, targets, level, message):
        for t in targets:
            if message not in (f.message for f in self.findings[t] if f.level == level):
                self.findings[t].append(Finding(level, message))


def supported_api() -> set[str]:
    text = ""
    for h in sorted((RUNTIME / "include").glob("*.h")):
        text += h.read_text(encoding="utf-8")
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return set(re.findall(r"\b(prg32_\w+)\s*\(", text))


# ---- AST analysis ----

def _type_names(node) -> list[str]:
    if isinstance(node, c_ast.IdentifierType):
        return list(node.names)
    out = []
    for _, child in node.children():
        out += _type_names(child)
    return out


class _Scan(c_ast.NodeVisitor):
    def __init__(self, own: str, api: set[str], project_dir: str = ""):
        self.own = own
        self.project_dir = project_dir
        self.api = api
        self.defined: set[str] = set()
        self.calls: dict[str, int] = {}
        self.refs: set[str] = set()       # API names used other than as a direct call
        self.libcalls: set[str] = set()
        self.issues: list[tuple[tuple, str, str, int]] = []   # (targets, level, msg, line)
        self.typedefs: dict[str, c_ast.Node] = {}
        self.globals: list[c_ast.Decl] = []
        self.string_bytes = 0
        self._called_ids: set[int] = set()

    def mine(self, node) -> bool:
        c = getattr(node, "coord", None)
        return c is not None and c.file == self.own

    def ours(self, node) -> bool:
        """Defined in the source or in one of the project's own headers: data a
        header defines (a song, a tile set) takes RAM like the source's."""
        if self.mine(node):
            return True
        f = getattr(getattr(node, "coord", None), "file", None) or ""
        if not self.project_dir or not f:
            return False
        f = c89._norm(f)       # resolved, case-folded on Windows, as pcpp may write it
        return f.startswith(self.project_dir + os.sep) and not f.startswith(PACKAGE_DIR + os.sep)

    def issue(self, targets, level, msg, node):
        line = node.coord.line if getattr(node, "coord", None) else 0
        self.issues.append((tuple(targets), level, msg, line))

    def visit_FileAST(self, node):
        for ext in node.ext:
            if isinstance(ext, c_ast.Typedef):
                self.typedefs[ext.name] = ext.type
            if isinstance(ext, c_ast.Decl) and self.ours(ext) and not isinstance(ext.type, c_ast.FuncDecl):
                if "extern" not in (ext.storage or []):
                    self.globals.append(ext)
        self.generic_visit(node)

    def visit_FuncDef(self, node):
        if self.mine(node):
            self.defined.add(node.decl.name)
        self.generic_visit(node)

    def visit_FuncCall(self, node):
        if isinstance(node.name, c_ast.ID) and self.mine(node):
            name = node.name.name
            self._called_ids.add(id(node.name))
            if name.startswith("prg32_"):
                self.calls[name] = self.calls.get(name, 0) + 1
            elif name in LIBC or name in MATH:
                self.libcalls.add(name)
        self.generic_visit(node)

    def visit_ID(self, node):
        if self.mine(node) and node.name in self.api and id(node) not in self._called_ids:
            self.refs.add(node.name)

    def visit_IdentifierType(self, node):
        if not self.mine(node):
            return
        names = node.names
        if names.count("long") >= 2 or {"int64_t", "uint64_t"} & set(names):
            self.issue(["c64"], "error", "64-bit integers (cc65 has none; see --c64-compiler)", node)
        if {"float", "double"} & set(names):
            self.issue(["c64"], "error", "floating point (cc65 has none; see --c64-compiler)", node)

    def visit_Constant(self, node):
        if self.mine(node) and node.type == "string":
            # cc65 keeps string literals in RODATA, in RAM even when the code
            # that uses them moves to flash.
            inner = re.sub(r'\\(x[0-9a-fA-F]+|[0-7]{1,3}|.)', "x", node.value[1:-1])
            self.string_bytes += len(inner) + 1
        if self.mine(node) and node.type in ("float", "double"):
            self.issue(["c64"], "error", "floating point (cc65 has none; see --c64-compiler)", node)
        if self.mine(node) and node.type in ("int", "unsigned int", "long int", "unsigned long int"):
            try:
                v = int(node.value.rstrip("uUlL"), 0)
            except ValueError:
                return
            if v > 0xFFFF and not re.search(r"[lL]", node.value):
                self.issue(["c64"], "warning",
                           f"constant {node.value} above 65535 without an L suffix: "
                           "check that it is held in long/uint32_t (int is 16 bits in cc65)", node)

    def visit_UnaryOp(self, node):
        if self.mine(node) and node.op == "sizeof" and isinstance(node.expr, c_ast.Typename):
            names = _type_names(node.expr.type)
            if names and set(names) <= {"int", "unsigned", "signed"} and \
                    not isinstance(node.expr.type, c_ast.PtrDecl):
                self.issue(["c64"], "warning",
                           "sizeof(int) is 2 under cc65 while ints are widened to 32 bits; "
                           "use sizeof(int32_t) or sizeof the variable", node)
        self.generic_visit(node)

    def visit_Cast(self, node):
        if self.mine(node) and isinstance(node.to_type.type, c_ast.PtrDecl):
            names = set(_type_names(node.to_type.type.type))
            if names & WIDE_INTS and not isinstance(node.expr, c_ast.Constant):
                self.issue(["amiga"], "warning",
                           "pointer cast to a multi-byte integer type: the 68000 is big-endian, "
                           "so reading bytes as wider integers gives a different value than on RISC-V",
                           node)
        self.generic_visit(node)

    def visit_Union(self, node):
        if self.mine(node) and node.decls:
            kinds = set()
            for d in node.decls:
                kinds.add(isinstance(d.type, c_ast.ArrayDecl) or "char" in _type_names(d.type))
            if len(kinds) > 1 or len(node.decls) > 1:
                self.issue(["amiga"], "warning",
                           "union type punning depends on byte order (the 68000 is big-endian)", node)
        self.generic_visit(node)


def _const(node) -> int | None:
    if isinstance(node, c_ast.Constant) and node.type.endswith("int"):
        try:
            return int(node.value.rstrip("uUlL"), 0)
        except ValueError:
            return None
    if isinstance(node, c_ast.BinaryOp):
        a, b = _const(node.left), _const(node.right)
        if a is None or b is None:
            return None
        ops = {"+": a + b, "-": a - b, "*": a * b,
               "/": a // b if b else None, "<<": a << b, ">>": a >> b}
        return ops.get(node.op)
    return None


def _sizeof(t, scan: _Scan, target: str, depth: int = 0) -> int:
    sz = SIZES[target]
    if depth > 20:
        return 0
    if isinstance(t, c_ast.PtrDecl):
        return sz["ptr"]
    if isinstance(t, c_ast.ArrayDecl):
        n = _const(t.dim) if t.dim is not None else None
        return (n or 0) * _sizeof(t.type, scan, target, depth + 1)
    if isinstance(t, c_ast.TypeDecl):
        return _sizeof(t.type, scan, target, depth + 1)
    if isinstance(t, (c_ast.Struct, c_ast.Union)):
        members = [_sizeof(d.type, scan, target, depth + 1) for d in (t.decls or [])]
        if not members:
            return 0
        return max(members) if isinstance(t, c_ast.Union) else sum(members)
    if isinstance(t, c_ast.Enum):
        return sz["int"]
    if isinstance(t, c_ast.IdentifierType):
        names = [n for n in t.names if n not in ("signed", "unsigned", "const", "volatile")]
        key = " ".join(names) or "int"
        if key in TYPEDEF_BASE:
            return sz[TYPEDEF_BASE[key]]
        if key in scan.typedefs:
            return _sizeof(scan.typedefs[key], scan, target, depth + 1)
        if names.count("long") >= 2:
            return sz["long long"]
        for base in ("char", "short", "long", "float", "double", "_Bool", "int"):
            if base in names:
                return sz[base]
        return sz["int"]
    return 0


def _analyse(source: Path, include_dirs: list[Path], work: Path, api: set[str]) -> _Scan:
    text = c89.preprocess(source, include_dirs, work,
                          ["__attribute__(x)=", "__extension__=", "__inline=inline",
                           "__restrict=", "restrict="],
                          headers=CHECK_HEADERS, header_dir="checkinclude")
    ast = c_parser.CParser().parse(text, filename=str(source))
    scan = _Scan(c89.source_label(source), api,
                 c89._norm(str(source.parent)))
    scan.visit(ast)
    sizes = [(_count(e.body), e.decl.name) for e in ast.ext
             if isinstance(e, c_ast.FuncDef) and scan.mine(e)]
    scan.code_nodes = sum(n for n, _ in sizes)
    scan.largest = max(sizes, default=(0, ""))
    return scan


def _count(node) -> int:
    n, stack = 0, [node]
    while stack:
        x = stack.pop()
        n += 1
        stack.extend(c for _, c in x.children())
    return n


# ---- C64 fit prediction (brief 5.2) ----

C64_SIZES = Path(__file__).resolve().parent / "c64_sizes.json"


CART_STUB = 21          # bytes of one far stub or off stub (c64_cart.py)
CART_OFF_STUBS = 30     # distinct RAM functions banked code calls, typically


def c64_estimate(used_api, code_nodes: int, static_bytes: int, audio_bytes: int = 0,
                 functions: int = 0, string_bytes: int = 0) -> dict:
    """Bytes the C64 build will need below $7800, from the measured runtime table
    (tools/c64_sizes.py) and the corpus calibration for the game's own code."""
    import json
    import math
    t = json.loads(C64_SIZES.read_text(encoding="utf-8"))
    owner = {e: m for m, i in t["modules"].items() for e in i["exports"]}
    todo = [owner[n] for n in used_api if n in owner] + list(t["core"]["needs"])
    mods: set[str] = set()
    while todo:
        m = todo.pop()
        if m not in mods:
            mods.add(m)
            todo.extend(t["modules"][m]["needs"])
    runtime = t["core"]["main"] + sum(t["modules"][m]["main"] for m in mods)
    high = dict(t["core"]["high"])
    for m in mods:
        for seg, n in t["modules"][m]["high"].items():
            high[seg] = high.get(seg, 0) + n
    code = math.ceil(code_nodes * t["code_per_node"])
    total = runtime + t["libc_bytes"] + code + static_bytes + audio_bytes
    # The EasyFlash build (c64_cart.py) takes the code of the cartridge, of
    # prg32_common.c and of every module but c64_store out of RAM, for a stub each.
    flash = code + t["core"]["banked_code"] + sum(t["modules"][m]["code"] for m in mods
                                                   if m != "c64_store")
    stubs = CART_STUB * (functions + t["core"]["banked_funcs"] + CART_OFF_STUBS
                         + sum(t["modules"][m]["funcs"] for m in mods if m != "c64_store"))
    return {"total": total, "cart_total": total - flash + stubs + string_bytes, "budget": t["budget"],
            "runtime": runtime, "modules": sorted(mods),
            "code": code, "code_per_node": t["code_per_node"], "static": static_bytes, "libc": t["libc_bytes"], "audio": audio_bytes,
            "high": high, "high_limits": t["high_limits"]}


def _token_scan(source: Path, report: Report, defined: set[str]):
    """Fallback for a source pycparser cannot read: calls and types by token."""
    text = source.read_text(encoding="utf-8", errors="replace")
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r'"(?:\\.|[^"\\])*"', '""', text)
    defined |= set(re.findall(r"\b([A-Za-z_]\w*)\s*\([^;{)]*\)\s*\{", text))
    for name in re.findall(r"\b(prg32_\w+)\s*\(", text):
        if name not in defined:
            report.used_api[name] = report.used_api.get(name, 0) + 1
    if re.search(r"\b(u?int64_t|long\s+long)\b", text):
        report.add(["c64"], "error", f"{source.name}: 64-bit integers (cc65 has none)")
    if re.search(r"\b(float|double)\b", text):
        report.add(["c64"], "error", f"{source.name}: floating point (cc65 has none)")


def check(sources: list[Path], entry_prefix: str, include_dirs: list[Path] | None = None,
          audio_bytes: int = 0) -> Report:
    report = Report()
    api = supported_api()
    defined: set[str] = set()
    incs = list(include_dirs or [])
    for s in sources:
        if s.parent not in incs:
            incs.append(s.parent)
    incs.append(RUNTIME / "include")
    static = {"c64": 0, "amiga": 0}
    nodes = 0
    strings = 0
    largest = (0, "")          # AST nodes and name of the largest function
    with tempfile.TemporaryDirectory() as tmp:
        for s in sources:
            try:
                scan = _analyse(s, incs, Path(tmp), api)
            except Exception as exc:  # parse or preprocess failure
                report.parsed = False
                report.add(ALL_TARGETS, "warning",
                           f"{s.name}: could not be parsed ({str(exc).splitlines()[0][:160]}); "
                           "checked by token scan only")
                _token_scan(s, report, defined)
                continue
            defined |= scan.defined
            nodes += scan.code_nodes
            strings += scan.string_bytes
            largest = max(largest, scan.largest)
            for name, n in scan.calls.items():
                report.used_api[name] = report.used_api.get(name, 0) + n
            for name in scan.refs:
                report.used_api.setdefault(name, 0)
            grouped: dict[tuple, list[int]] = {}
            for targets, level, msg, line in scan.issues:
                lines = grouped.setdefault((targets, level, msg), [])
                if line not in lines:
                    lines.append(line)
            for (targets, level, msg), lines in grouped.items():
                where = ",".join(str(n) for n in lines[:6]) + (",..." if len(lines) > 6 else "")
                report.add(targets, level, f"{s.name}:{where}: {msg}")
            for name in sorted(scan.libcalls):
                if name in MATH:
                    report.add(["c64"], "error", f"{s.name}: calls {name}() (no floating point in cc65)")
                    continue
                missing = [t for t in TARGETS if t not in LIBC[name]]
                if missing:
                    report.add(missing, "error", f"{s.name}: calls {name}(), which the runtime does not provide")
            for d in scan.globals:
                for t in static:
                    static[t] += _sizeof(d.type, scan, t)
    report.used_api = {k: v for k, v in report.used_api.items() if k not in defined}
    report.static_bytes = static
    for name in sorted(report.used_api):
        if name not in api:
            report.add(ALL_TARGETS, "error", f"calls {name}(), which is not part of the PRG32 ABI")
    for kind in ("init", "update", "draw"):
        if f"{entry_prefix}_{kind}" not in defined:
            report.add(ALL_TARGETS, "error", f"missing entry point {entry_prefix}_{kind}()")
    if report.parsed:
        est = c64_estimate(report.used_api, nodes, static["c64"], audio_bytes, len(defined), strings)
        est["largest"] = (math.ceil(largest[0] * est["code_per_node"]), largest[1])
        report.c64_estimate = est
        over = est["total"] - est["budget"]
        parts = (f"runtime {est['runtime']} + game code ~{est['code']} + static data {est['static']}"
                 f" + cc65 library ~{est['libc']}" + (f" + audio {est['audio']}" if est["audio"] else ""))
        cart_over = est["cart_total"] - est["budget"]
        big, big_name = est["largest"]
        if over > C64_FIT_MARGIN and cart_over <= -C64_FIT_MARGIN and big > CART_BANK + C64_FIT_MARGIN:
            report.add(["c64"], "error",
                       f"needs about {est['total']} bytes below $7800 but {est['budget']} are free "
                       f"({parts}), and its function {big_name}() needs about {big} bytes of code: "
                       f"more than one {CART_BANK // 1024} KB flash bank, so it cannot move to an "
                       "EasyFlash cartridge either")
        elif over > C64_FIT_MARGIN and cart_over <= -C64_FIT_MARGIN:
            report.c64_cart = True
            if big > CART_BANK - C64_FIT_MARGIN:
                report.add(["c64"], "warning",
                           f"its function {big_name}() needs about {big} bytes of code: "
                           f"it may not fit one {CART_BANK // 1024} KB flash bank")
            report.add(["c64"], "warning",
                       f"needs about {est['total']} bytes below $7800 but {est['budget']} are free "
                       f"({parts}); with its code in flash it needs about {est['cart_total']}: "
                       "built as an EasyFlash cartridge (.crt) instead of a .prg")
        elif over > C64_FIT_MARGIN:
            report.add(["c64"], "error",
                       f"needs about {est['total']} bytes below $7800 but {est['budget']} are free "
                       f"({parts}): about {over} bytes too many; about {est['cart_total']} even as "
                       "an EasyFlash cartridge with its code in flash"
                       + (f", within the {C64_FIT_MARGIN}-byte error of this estimate"
                          if cart_over <= 0 else ""))
        elif over > -C64_FIT_MARGIN:
            report.add(["c64"], "warning",
                       f"needs about {est['total']} of {est['budget']} bytes below $7800 ({parts}): "
                       "it may not fit")
        for seg, n in est["high"].items():
            if n > est["high_limits"][seg]:
                report.add(["c64"], "error", f"{seg} needs {n} bytes, {est['high_limits'][seg]} available")
    elif static["c64"] > C64_DATA_LIMIT:
        report.add(["c64"], "error",
                   f"about {static['c64']} bytes of static data: more than the C64 RAM build holds "
                   f"(about {C64_DATA_LIMIT})")
    elif static["c64"] > C64_DATA_WARN:
        report.add(["c64"], "warning",
                   f"about {static['c64']} bytes of static data: the C64 build may not fit")
    return report


def format_report(report: Report, targets=TARGETS) -> str:
    lines = ["PRG32 API used: " + (", ".join(sorted(report.used_api)) or "none")]
    if report.static_bytes:
        lines.append("static data: " + ", ".join(f"{t} ~{n} B" for t, n in report.static_bytes.items()))
    for t in targets:
        f = report.findings[t]
        verdict = "OK" if report.ok(t) and not f else ("OK with warnings" if report.ok(t) else "NOT SUPPORTED")
        lines.append(f"{t:6} {verdict}")
        for x in f:
            lines.append(f"         {x.level}: {x.message}")
    return "\n".join(lines)
