"""C thunks that call the PRG32 runtime from recompiled RISC-V code.

A recompiled cartridge keeps its registers in x1..x31 and its memory in
rv_mem, laid out as on the RV32 core (ILP32, little-endian, 32-bit pointers).
The runtime functions take host values, so each imported ABI function gets a
thunk that reads a0..a7, converts them and writes the result back to a0/a1:

* integers are cast to the prototype's type (and sign-extended on return);
* byte pointers (strings, bitmaps, save data, MOD files) point into rv_mem;
* 16-bit arrays (RGB565 sprites, palettes) point into rv_mem on little-endian
  targets and into the halfword-swapped shadow rv_sw16 on the 68000;
* structures are copied field by field between the RV32 layout and the
  target's own layout (rv_in_* / rv_out_*); pointer members are translated
  both ways, so a pointer the runtime keeps (an animation's frames, a
  keyboard's buffer) stays valid across calls;
* buffers the runtime writes are re-synchronised with the shadow afterwards.

The RV32 layout of each structure is computed from the runtime headers with
pycparser, with the alignment rules of the RISC-V ILP32 ABI.
"""
from __future__ import annotations

import tempfile
from functools import lru_cache
from pathlib import Path

from pycparser import c_ast, c_parser

from .. import abi_data, c89, checker

RUNTIME = Path(__file__).resolve().parent.parent / "runtime"

SCALARS = {  # name -> (size, signed)
    "char": (1, False), "signed char": (1, True), "unsigned char": (1, False),
    "int8_t": (1, True), "uint8_t": (1, False), "bool": (1, False), "_Bool": (1, False),
    "short": (2, True), "unsigned short": (2, False), "int16_t": (2, True), "uint16_t": (2, False),
    "int": (4, True), "unsigned int": (4, False), "unsigned": (4, False), "long": (4, True),
    "unsigned long": (4, False), "int32_t": (4, True), "uint32_t": (4, False),
    "size_t": (4, False), "uintptr_t": (4, False), "intptr_t": (4, True),
    "int64_t": (8, True), "uint64_t": (8, False), "long long": (8, True),
    "unsigned long long": (8, False), "prg32_u64_t": (8, False),
}


class Field:
    def __init__(self, name, kind, offset, size, count=1, ctype="", signed=False, target=None):
        self.name, self.kind, self.offset, self.size = name, kind, offset, size
        self.count, self.ctype, self.signed, self.target = count, ctype, signed, target


@lru_cache(maxsize=1)
def _ast():
    with tempfile.TemporaryDirectory() as tmp:
        text = c89.preprocess(RUNTIME / "include" / "prg32.h", [RUNTIME / "include"], Path(tmp),
                              ["__attribute__(x)="], headers=checker.CHECK_HEADERS,
                              header_dir="rvinclude", cc65=False)
    return c_parser.CParser().parse(text, filename="prg32.h")


@lru_cache(maxsize=1)
def _typedefs() -> dict:
    out = {}
    for ext in _ast().ext:
        if isinstance(ext, c_ast.Typedef):
            out[ext.name] = ext.type
    return out


def _const(node) -> int:
    v = checker._const(node)
    if v is None:
        raise ValueError(f"array size is not a constant: {node}")
    return v


def _layout_of(tname: str):
    """(size, align, fields) of a typedef'd structure in the RV32 ILP32 layout."""
    t = _typedefs()[tname]
    st = t.type
    if not isinstance(st, c_ast.Struct):
        raise KeyError(tname)
    if st.decls is None:            # typedef struct tag name;
        for ext in _ast().ext:
            if isinstance(ext, c_ast.Decl) and isinstance(ext.type, c_ast.Struct) and \
                    ext.type.name == st.name and ext.type.decls:
                st = ext.type
    off, align, fields = 0, 1, []
    for d in st.decls:
        size, al, f = _member(d.name, d.type)
        off = (off + al - 1) // al * al
        f.offset = off
        fields.append(f)
        off += size
        align = max(align, al)
    return (off + align - 1) // align * align, align, fields


def _scalar(names) -> tuple[str, int, bool]:
    key = " ".join(n for n in names if n not in ("const", "volatile", "signed")) or "int"
    if "signed" in names and key == "char":
        key = "signed char"
    if key in SCALARS:
        return key, SCALARS[key][0], SCALARS[key][1]
    td = _typedefs().get(key)
    if td is not None:
        if isinstance(td.type, c_ast.Enum):
            return key, 4, True
        if isinstance(td.type, c_ast.IdentifierType):
            k2, s, sg = _scalar(td.type.names)
            return key, s, sg
    raise KeyError(key)


def _member(name, t):
    if isinstance(t, c_ast.ArrayDecl):
        n = _const(t.dim)
        size, al, f = _member(name, t.type)
        f.count, f.kind = n, ("array_" + f.kind)
        return size * n, al, f
    if isinstance(t, c_ast.PtrDecl):
        inner = t.type
        names = inner.type.names if isinstance(inner, c_ast.TypeDecl) and \
            isinstance(inner.type, c_ast.IdentifierType) else []
        base = " ".join(n for n in names if n not in ("const", "volatile"))
        if base in ("uint16_t", "int16_t"):
            kind = "ptr16"
        elif base in _typedefs() and _is_struct(base):
            kind = "ptrS"
        else:
            kind = "ptr8"
        return 4, 4, Field(name, kind, 0, 4, ctype=base, target=base if kind == "ptrS" else None)
    if isinstance(t, c_ast.TypeDecl):
        if isinstance(t.type, c_ast.IdentifierType):
            key = " ".join(t.type.names)
            if key in _typedefs() and _is_struct(key):
                size, al, _ = _layout_of(key)
                return size, al, Field(name, "struct", 0, size, ctype=key, target=key)
            k, size, signed = _scalar(t.type.names)
            return size, size, Field(name, "scalar", 0, size, ctype=k, signed=signed)
        if isinstance(t.type, c_ast.Enum):
            return 4, 4, Field(name, "scalar", 0, 4, ctype="int", signed=True)
    raise ValueError(f"unsupported member {name}")


def _is_struct(name: str) -> bool:
    t = _typedefs().get(name)
    return t is not None and isinstance(t.type, c_ast.Struct)


# ---- C generation ----

def _load(size: int, signed: bool, addr: str) -> str:
    if size == 1:
        return f"(uint32_t)(int32_t)(int8_t)RV_LBU({addr})" if signed else f"RV_LBU({addr})"
    if size == 2:
        return f"(uint32_t)(int32_t)(int16_t)RV_LHU({addr})" if signed else f"RV_LHU({addr})"
    return f"RV_LW({addr})"


def _store(size: int, addr: str, val: str) -> str:
    return {1: "RV_SB", 2: "RV_SH", 4: "RV_SW"}[size] + f"({addr}, (uint32_t)({val}));"


def _field_in(f: Field, g: str, h: str, idx: str = "") -> list[str]:
    a = f"{g} + {f.offset}u" + (f" + {idx} * {f.size // max(f.count, 1)}u" if idx else "")
    kind = f.kind.replace("array_", "")
    if kind == "scalar":
        if f.size == 8:
            return [f"{h} = (prg32_u64_t)RV_LW({a});",
                    f"#ifndef __CC65__\n    {h} |= (prg32_u64_t)RV_LW({a} + 4u) << 32;\n#endif"]
        return [f"{h} = ({f.ctype}){_load(f.size, f.signed, a)};"]
    if kind == "ptr8":
        return [f"{h} = ({_ptr_ctype(f)})rv_host8(RV_LW({a}));"]
    if kind == "ptr16":
        fn = "rv_sprite_ptr" if f.name == "frames" else "rv_host16"   # only frames carry tags
        return [f"{h} = ({_ptr_ctype(f)}){fn}(RV_LW({a}));"]
    if kind == "ptrS":
        return [f"{h} = 0; /* nested structure pointer: not used by the ABI */"]
    if kind == "struct":
        return [f"rv_in_{f.target}({a}, &{h});"]
    raise ValueError(kind)


def _field_out(f: Field, g: str, h: str, idx: str = "") -> list[str]:
    a = f"{g} + {f.offset}u" + (f" + {idx} * {f.size // max(f.count, 1)}u" if idx else "")
    kind = f.kind.replace("array_", "")
    if kind == "scalar":
        if f.size == 8:
            return [_store(4, a, f"(uint32_t){h}"),
                    f"#ifndef __CC65__\n    {_store(4, a + ' + 4u', f'(uint32_t)({h} >> 32)')}\n#else\n"
                    f"    {_store(4, a + ' + 4u', '0')}\n#endif"]
        return [_store(f.size, a, h)]
    if kind in ("ptr8", "ptr16"):
        return [_store(4, a, f"rv_guest((const void *){h})")]
    if kind == "ptrS":
        return []
    if kind == "struct":
        return [f"rv_out_{f.target}({a}, &{h});"]
    raise ValueError(kind)


def _ptr_ctype(f: Field) -> str:
    base = f.ctype or "uint8_t"
    return f"const {base} *" if base else "const void *"


def marshal_code(name: str, done: set) -> str:
    if name in done:
        return ""
    done.add(name)
    size, _, fields = _layout_of(name)
    pre = "".join(marshal_code(f.target, done) for f in fields if f.kind.endswith("struct"))
    ins, outs = [], []
    for f in fields:
        if f.kind.startswith("array_"):
            loop_in = _field_in(f, "g", f"h->{f.name}[i]", "i")
            loop_out = _field_out(f, "g", f"h->{f.name}[i]", "i")
            ins.append(f"for (i = 0; i < {f.count}; ++i) {{ {' '.join(loop_in)} }}")
            outs.append(f"for (i = 0; i < {f.count}; ++i) {{ {' '.join(loop_out)} }}")
        else:
            ins += _field_in(f, "g", f"h->{f.name}")
            outs += _field_out(f, "g", f"h->{f.name}")
    has_loop = any(f.kind.startswith("array_") for f in fields)
    decl = "    unsigned int i;\n" if has_loop else ""
    body_in = "\n".join("    " + x.replace("(const const ", "(const ") for x in ins)
    body_out = "\n".join("    " + x for x in outs)
    return (pre +
            f"/* {name}: {size} bytes on RV32 */\n"
            f"static void rv_in_{name}(uint32_t g, {name} *h) {{\n{decl}{body_in}\n}}\n"
            f"static void rv_out_{name}(uint32_t g, const {name} *h) {{\n{decl}{body_out}\n"
            f"    (void)g; (void)h;\n}}\n")


INT_TYPES = {"int", "unsigned", "int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t",
             "size_t", "bool", "char"}
SIGNED_RET = {"int", "int8_t", "int16_t", "int32_t"}

# Buffers the runtime writes: argument index -> (kind, argument index of the length)
OUT_BUFFERS = {
    "prg32_gfx_snapshot_row_rgb565": {1: ("16", 2)},
    "prg32_save_read": {1: ("8", 2)},
    "prg32_text_input": {0: ("8", 1)},
    "prg32_score_player_get": {0: ("8", 1)},
}
# Arrays of structures: argument index -> argument index of the count
STRUCT_ARRAYS = {"prg32_buzzer_play_notes": {0: 1}, "prg32_audio_notes": {3: 4}}
ARRAY_MAX = 64


def _arg_kind(t: str) -> tuple[str, str]:
    t = " ".join(t.split())
    base = t.replace("const ", "").replace("*", "").strip()
    if t == "...":
        return "varargs", ""
    if "*" not in t:
        if base in INT_TYPES or base.endswith("_mode_t") or base.endswith("_t") and not _is_struct(base):
            return "int", base
        raise ValueError(f"unsupported argument type {t}")
    if base in ("uint16_t", "int16_t"):
        return "ptr16", t
    if base == "int":
        return "intptr", t
    if _is_struct(base):
        return "struct", base
    return "ptr8", t


def thunk_code(index: int) -> tuple[str, set]:
    """C for one import thunk, and the structures it needs."""
    name, ret, args, _ = abi_data.FUNCTIONS[index]
    structs: set = set()
    if name == "prg32_debug":
        return (f"static void rv_imp_{index}(void) {{ /* {name} */\n"
                "    rv_debug_format();\n}\n"), structs
    pre, call_args, post = [], [], []
    for i, t in enumerate(args):
        kind, base = _arg_kind(t)
        reg = f"x{10 + i}"
        if kind == "int":
            call_args.append(f"({base}){reg}")
        elif kind == "ptr8":
            call_args.append(f"({t})rv_host8({reg})")
            buf = OUT_BUFFERS.get(name, {}).get(i)
            if buf:
                post.append(f"rv_sync8({reg}, x{10 + buf[1]});")
        elif kind == "ptr16":
            buf = OUT_BUFFERS.get(name, {}).get(i)
            if buf:
                call_args.append(f"({t})rv_host16({reg})")
                post.append(f"rv_sync16({reg}, x{10 + buf[1]} * 2u);")
            else:
                call_args.append(f"({t})rv_sprite_ptr({reg})")
        elif kind == "intptr":
            pre.append(f"int v{i} = 0;")
            call_args.append(f"{reg} ? &v{i} : 0")
            post.append(f"if ({reg}) RV_SW({reg}, (uint32_t)(int32_t)v{i});")
        elif kind == "struct":
            structs.add(base)
            const = t.strip().startswith("const")
            if name in STRUCT_ARRAYS and i in STRUCT_ARRAYS[name]:
                cnt = f"x{10 + STRUCT_ARRAYS[name][i]}"
                pre.append(f"static {base} a{i}[{ARRAY_MAX}]; unsigned int n{i}, k{i};")
                pre.append(f"n{i} = {cnt} > {ARRAY_MAX}u ? {ARRAY_MAX}u : (unsigned int){cnt};")
                pre.append(f"for (k{i} = 0; k{i} < n{i}; ++k{i}) "
                           f"rv_in_{base}({reg} + k{i} * {_layout_of(base)[0]}u, &a{i}[k{i}]);")
                call_args.append(f"{reg} ? a{i} : 0")
            else:
                pre.append(f"static {base} s{i};")
                pre.append(f"if ({reg}) rv_in_{base}({reg}, &s{i});")
                call_args.append(f"{reg} ? &s{i} : 0")
                if not const:
                    post.append(f"if ({reg}) rv_out_{base}({reg}, &s{i});")
                if base == "prg32_keyboard_t":
                    post.append(f"if ({reg}) rv_sync8(rv_guest(s{i}.buffer), (uint32_t)s{i}.capacity);")
    # STRUCT_ARRAYS replaces the count argument with the clamped count
    for i, c in STRUCT_ARRAYS.get(name, {}).items():
        call_args[c] = f"(size_t)n{i}"
    call = f"{name}({', '.join(call_args)})"
    decls = [p for p in pre if p.startswith(("static", "int "))]
    stmts = [p for p in pre if p not in decls]
    body = [f"    {d}" for d in decls]
    if ret == "void":
        body += [f"    {s}" for s in stmts] + [f"    {call};"]
    else:
        body.insert(0, f"    {_ret_ctype(ret)} r;")
        body += [f"    {s}" for s in stmts] + [f"    r = {call};"]
    body += [f"    {p}" for p in post]
    if ret == "void":
        pass
    elif ret == "const char *":
        body.append("    x10 = rv_ret_str(r);")
    elif ret == "uint64_t":
        body.append("    x10 = (uint32_t)r;")
        body.append("#ifndef __CC65__\n    x11 = (uint32_t)(r >> 32);\n#else\n    x11 = 0;\n#endif")
    elif ret == "bool":
        body.append("    x10 = r ? 1u : 0u;")
    elif ret in SIGNED_RET:
        body.append("    x10 = (uint32_t)(int32_t)r;")
    else:
        body.append("    x10 = (uint32_t)r;")
    return (f"static void rv_imp_{index}(void) {{ /* {name} */\n" + "\n".join(body) + "\n}\n"), structs


def _ret_ctype(ret: str) -> str:
    return "prg32_u64_t" if ret == "uint64_t" else ret


def imports_code(indices, done: set | None = None) -> str:
    """Thunks for the given ABI indices, with the marshalling functions they use."""
    thunks, structs = [], set()
    for i in sorted(set(indices)):
        code, s = thunk_code(i)
        thunks.append(code)
        structs |= s
    done = done if done is not None else set()
    marshal = "".join(marshal_code(s, done) for s in sorted(structs))
    return marshal + "".join(thunks)
