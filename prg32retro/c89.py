"""Turn a C99 cartridge source into C89 that cc65 accepts.

cc65 2.19 rejects two C99 forms that PRG32 cartridges use all the time:
declarations in a for statement (``for (int i = 0; ...)``) and declarations
after statements in a block. The source is preprocessed with pcpp (a C preprocessor in pure Python)
against small cc65-sized standard headers, parsed with pycparser, and
rewritten:

* ``for (int i = 0; c; n) s``      ->  ``{ int i = 0; for (; c; n) s }``
* ``{ a; int b = 1; c; }``         ->  ``{ a; { int b = 1; c; } }``

Both keep C semantics. The output is one self-contained translation unit.
"""
from __future__ import annotations

import copy
import io
import os
from pathlib import Path

from pcpp.preprocessor import Action, OutputDirective, Preprocessor
from pycparser import c_ast, c_generator, c_parser

FAKE_HEADERS = {
    "stdint.h": """#ifndef _STDINT_H
#define _STDINT_H
typedef signed char int8_t;
typedef unsigned char uint8_t;
typedef int int16_t;
typedef unsigned int uint16_t;
typedef long int32_t;
typedef unsigned long uint32_t;
typedef unsigned int uintptr_t;
typedef int intptr_t;
#define INT8_MIN (-128)
#define INT8_MAX 127
#define UINT8_MAX 255
#define INT16_MIN (-32767-1)
#define INT16_MAX 32767
#define UINT16_MAX 65535u
#define INT32_MIN (-2147483647L-1)
#define INT32_MAX 2147483647L
#define UINT32_MAX 4294967295UL
#endif
""",
    "stddef.h": """#ifndef _STDDEF_H
#define _STDDEF_H
typedef unsigned int size_t;
typedef int ptrdiff_t;
#define NULL ((void *)0)
#define offsetof(t, m) ((size_t)&(((t *)0)->m))
#endif
""",
    "stdbool.h": """#ifndef _STDBOOL_H
#define _STDBOOL_H
#ifndef __bool_true_false_are_defined
typedef unsigned char bool;
#define true 1
#define false 0
#define __bool_true_false_are_defined 1
#endif
#endif
""",
    "string.h": """#ifndef _STRING_H
#define _STRING_H
#include <stddef.h>
void *memset(void *s, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
char *strcpy(char *d, const char *s);
int strcmp(const char *a, const char *b);
#endif
""",
    "stdlib.h": """#ifndef _STDLIB_H
#define _STDLIB_H
#include <stddef.h>
int abs(int v);
long labs(long v);
#endif
""",
}


class Unsupported(Exception):
    pass


def _fake_include_dir(work: Path, headers: dict | None = None, sub: str = "c89include") -> Path:
    inc = work / sub
    inc.mkdir(parents=True, exist_ok=True)
    for name, text in (headers or FAKE_HEADERS).items():
        (inc / name).write_text(text, encoding="utf-8")
    return inc


class _Preprocessor(Preprocessor):
    def __init__(self):
        super().__init__()
        self.errors = []
        self.line_directive = "#line"
        self.compress = 1

    def on_error(self, file, line, msg):
        self.errors.append(f"{file}:{line}: {msg}")

    def on_include_not_found(self, is_malformed, is_system_include, curdir, includepath):
        self.errors.append(f"cannot find include file {includepath}")
        raise OutputDirective(Action.IgnoreAndRemove)


def source_label(source: Path) -> str:
    """The file name the preprocessor records for the cartridge's own lines."""
    return Path(source).resolve().as_posix()


def preprocess(source: Path, include_dirs: list, work: Path, defines: list,
               headers: dict | None = None, header_dir: str = "c89include", cc65: bool = True) -> str:
    """Preprocess with pcpp (pure Python): the same result on every system."""
    fake = _fake_include_dir(work, headers, header_dir)
    pp = _Preprocessor()
    for name in ("__STDC__ 1", "__STDC_VERSION__ 199901L") + (("__CC65__ 1",) if cc65 else ()):
        pp.define(name)
    # GNU attributes (optimize, aligned, used, ...) mean nothing to cc65 or
    # pycparser; the Amiga's gcc compiles the original source and keeps them.
    pp.define("__attribute__(x)")
    for d in [fake, *include_dirs]:
        pp.add_path(Path(d).resolve().as_posix())
    pp.rewrite_paths = []         # keep absolute names: no relpath across Windows drives
    for d in defines:
        pp.define(d.replace("=", " ", 1))
    text = Path(source).read_text(encoding="utf-8", errors="replace")
    pp.parse(text, source_label(source))
    out = io.StringIO()
    pp.write(out)
    if pp.errors:
        raise Unsupported("; ".join(pp.errors))
    # Windows paths: forward slashes, so pycparser sees no backslash escapes.
    return "".join(line.replace("\\", "/") if line.startswith("#line") else line
                   for line in out.getvalue().splitlines(keepends=True))


def _is_decl(node) -> bool:
    return isinstance(node, (c_ast.Decl, c_ast.Typedef))


_temp_counter = [0]


def _literal_to_temp(item):
    """``lvalue = (T){...};`` -> ``{ T tmp = {...}; lvalue = tmp; }``"""
    lit = item.rvalue
    _temp_counter[0] += 1
    name = "prg32retro_lit%d" % _temp_counter[0]
    tdecl = copy.deepcopy(lit.type.type)
    target = tdecl
    while not isinstance(target, c_ast.TypeDecl):
        target = target.type
    target.declname = name
    decl = c_ast.Decl(name=name, quals=[], align=[], storage=[], funcspec=[],
                      type=tdecl, init=lit.init, bitsize=None)
    return c_ast.Compound(block_items=[decl, c_ast.Assignment("=", item.lvalue, c_ast.ID(name))])


def _fix_block(items):
    items = [_literal_to_temp(it) if isinstance(it, c_ast.Assignment) and it.op == "="
             and isinstance(it.rvalue, c_ast.CompoundLiteral) else it for it in items]
    out = []
    seen_statement = False
    for i, item in enumerate(items):
        if _is_decl(item) and seen_statement:
            out.append(c_ast.Compound(block_items=_fix_block(items[i:])))
            return out
        if not _is_decl(item):
            seen_statement = True
        out.append(item)
    return out


def _transform(node):
    if isinstance(node, list):
        return [_transform(n) for n in node]
    if not isinstance(node, c_ast.Node):
        return node
    for name in node.__slots__:
        if name in ("coord", "__weakref__"):
            continue
        value = getattr(node, name, None)
        if isinstance(value, (c_ast.Node, list)):
            setattr(node, name, _transform(value))
    if isinstance(node, c_ast.FuncDef) and node.decl is not None:
        node.decl.funcspec = [s for s in node.decl.funcspec if s != "inline"]
    if isinstance(node, c_ast.Decl) and isinstance(node.init, c_ast.CompoundLiteral):
        node.init = node.init.init
    if isinstance(node, c_ast.Decl):
        node.funcspec = [s for s in node.funcspec if s != "inline"]
    if isinstance(node, c_ast.For) and isinstance(node.init, c_ast.DeclList):
        decls = list(node.init.decls)
        node.init = None
        return c_ast.Compound(block_items=decls + [node])
    if isinstance(node, c_ast.Compound) and node.block_items:
        node.block_items = _fix_block(node.block_items)
    return node


_WIDEN = {
    ("int",): ["long"], ("signed",): ["long"], ("signed", "int"): ["long"],
    ("unsigned",): ["unsigned", "long"], ("unsigned", "int"): ["unsigned", "long"],
    ("int", "unsigned"): ["unsigned", "long"],
}


def _norm(name: str) -> str:
    return os.path.normcase(str(Path(name).resolve()))


class _Widen(c_ast.NodeVisitor):
    """int -> long in the cartridge's own code, so it computes with 32 bits
    as it does on RISC-V. The cartridge's code is every file but the PRG32
    runtime headers and the C library headers (system_dirs): its own headers
    and any .c file it #includes are widened with it, so a prototype and the
    variable whose address is passed to it keep matching."""

    def __init__(self, system_dirs):
        self.system_dirs = [_norm(d) for d in system_dirs]
        self._seen = {}

    def _own(self, name) -> bool:
        # pcpp may write a file's name relative to the working directory.
        if name not in self._seen:
            n = _norm(name)
            self._seen[name] = not any(n == d or n.startswith(d + os.sep) for d in self.system_dirs)
        return self._seen[name]

    def visit_IdentifierType(self, node):
        if node.coord is not None and node.coord.file and self._own(node.coord.file):
            new = _WIDEN.get(tuple(node.names))
            if new:
                node.names = list(new)


# Standard C functions a cartridge may define itself: PRG32 cartridges are
# linked with -nostdlib, so some carry their own memset and memcpy for the
# calls gcc emits. Under cc65 the C library has them too, and the linker
# would see two definitions.
LIBC_NAMES = {"memset", "memcpy", "memmove", "memcmp", "strlen", "strcmp", "strncmp", "strcpy",
              "strncpy", "strcat", "strchr", "abs", "labs", "rand", "srand", "qsort"}


class _LibcClash(c_ast.NodeVisitor):
    """Rename the cartridge's own definitions of C library functions, and its
    uses of them, to cart_<name>; the C library's keep their names."""

    def __init__(self, ast, own):
        self.own = own
        self.names = {n.decl.name for n in ast.ext if isinstance(n, c_ast.FuncDef)
                      and n.decl.name in LIBC_NAMES and n.coord and self.own(n.coord.file)}

    def _new(self, name):
        return "cart_" + name

    def visit_ID(self, node):
        if node.name in self.names:
            node.name = self._new(node.name)

    def visit_Decl(self, node):
        if node.name in self.names and node.coord and self.own(node.coord.file):
            node.name = self._new(node.name)
            t = node.type
            while t is not None and not isinstance(t, c_ast.TypeDecl):
                t = getattr(t, "type", None)
            if t is not None:
                t.declname = node.name
        self.generic_visit(node)


class _Leftovers(c_ast.NodeVisitor):
    def visit_CompoundLiteral(self, node):
        raise Unsupported(f"{node.coord}: this compound literal form is not supported by cc65 "
                          "(only 'x = (T){...};' and 'T x = (T){...};' are rewritten)")


def _reject_leftovers(ast):
    _Leftovers().visit(ast)


# ---- designated initializers -> positional (brief 6.13) ----

class _Types:
    """Typedefs, structure tags, enum constants and function prototypes of a translation unit."""

    def __init__(self, ast):
        self.typedefs, self.tags, self.enums, self.funcs = {}, {}, set(), {}
        for node in _walk(ast):
            if isinstance(node, c_ast.Typedef):
                self.typedefs[node.name] = node.type
            if isinstance(node, (c_ast.Struct, c_ast.Union)) and node.name and node.decls:
                self.tags[node.name] = node
            if isinstance(node, c_ast.Enumerator):
                self.enums.add(node.name)
            if isinstance(node, c_ast.Decl) and isinstance(node.type, c_ast.FuncDecl):
                self.funcs[node.name] = node.type

    def resolve(self, t):
        """Strip TypeDecl/typedef layers down to a Struct, Union, ArrayDecl, PtrDecl or IdentifierType."""
        for _ in range(32):
            if isinstance(t, c_ast.TypeDecl):
                t = t.type
            elif isinstance(t, c_ast.Typename):
                t = t.type
            elif isinstance(t, c_ast.IdentifierType) and len(t.names) == 1 and t.names[0] in self.typedefs:
                t = self.typedefs[t.names[0]]
            elif isinstance(t, (c_ast.Struct, c_ast.Union)) and not t.decls and t.name in self.tags:
                t = self.tags[t.name]
            else:
                return t
        return t

    def is_bool(self, t) -> bool:
        t0 = t
        for _ in range(32):
            if isinstance(t0, (c_ast.TypeDecl, c_ast.Typename)):
                t0 = t0.type
                continue
            if isinstance(t0, c_ast.IdentifierType):
                if t0.names in (["_Bool"], ["bool"]):
                    return True
                if len(t0.names) == 1 and t0.names[0] in self.typedefs:
                    t0 = self.typedefs[t0.names[0]]
                    continue
            return False
        return False


def _walk(node):
    stack = [node]
    while stack:
        n = stack.pop()
        yield n
        stack.extend(c for _, c in n.children())


def _designator(node):
    """pycparser 3 wraps an array designator in ArrayDesignator(expr); 2.x gives
    the expression itself. Field designators are IDs in both."""
    return node.expr if type(node).__name__ == "ArrayDesignator" else node


def _zero():
    return c_ast.Constant("int", "0")


def _positional(init, t, types: _Types, coord):
    """An InitList for type t without designators."""
    if not isinstance(init, c_ast.InitList):
        return init
    rt = types.resolve(t)
    if isinstance(rt, c_ast.ArrayDecl):
        elem = rt.type
        slots: dict[int, object] = {}
        pos = 0
        for e in init.exprs:
            if isinstance(e, c_ast.NamedInitializer):
                first = _designator(e.name[0])
                idx = _const_index(first, types, coord)
                if idx is None:
                    raise Unsupported(f"{coord}: array designator is not a constant")
                pos = idx
                value = _designated_value(e, slots.get(pos), elem, types, coord)
            else:
                value = _positional(e, elem, types, coord)
            slots[pos] = value
            pos += 1
        return _fill(slots, elem, types, init.coord)
    if isinstance(rt, (c_ast.Struct, c_ast.Union)):
        fields = rt.decls or []
        names = [d.name for d in fields]
        slots, pos = {}, 0
        for e in init.exprs:
            if isinstance(e, c_ast.NamedInitializer):
                first = _designator(e.name[0])
                if not isinstance(first, c_ast.ID) or first.name not in names:
                    raise Unsupported(f"{coord}: unknown member in designated initializer")
                pos = names.index(first.name)
                if isinstance(rt, c_ast.Union) and pos != 0:
                    raise Unsupported(f"{coord}: a union initialised through a member other than the "
                                      "first has no C89 form")
                value = _designated_value(e, slots.get(pos), fields[pos].type, types, coord)
            else:
                if pos >= len(fields):
                    break
                value = _positional(e, fields[pos].type, types, coord)
            slots[pos] = value
            pos += 1
        return _fill(slots, None, types, init.coord, [f.type for f in fields])
    return init


def _designated_value(e, previous, t, types, coord):
    """Value for a (possibly chained) designator: .a.b = v or [i].x = v."""
    if len(e.name) == 1:
        return _positional(e.expr, t, types, coord)
    inner = c_ast.NamedInitializer(e.name[1:], e.expr)
    base = previous if isinstance(previous, c_ast.InitList) else c_ast.InitList([])
    merged = c_ast.InitList(list(_relabel(base, t, types)) + [inner])
    return _positional(merged, t, types, coord)


def _relabel(init, t, types):
    """Positional elements of an already converted InitList, as designators again."""
    rt = types.resolve(t)
    for i, e in enumerate(init.exprs):
        if isinstance(rt, (c_ast.Struct, c_ast.Union)):
            yield c_ast.NamedInitializer([c_ast.ID(rt.decls[i].name)], e)
        else:
            yield c_ast.NamedInitializer([c_ast.Constant("int", str(i))], e)


def _const_index(node, types, coord):
    from .checker import _const
    try:
        return _const(node)
    except Exception:
        return None


def _fill(slots, elem, types, coord, elems=None):
    if not slots:
        return c_ast.InitList([_zero()], coord)
    n = max(slots) + 1
    out = []
    for i in range(n):
        if i in slots:
            out.append(slots[i])
        else:
            t = elems[i] if elems is not None else elem
            rt = types.resolve(t)
            out.append(c_ast.InitList([_zero()]) if isinstance(rt, (c_ast.Struct, c_ast.Union, c_ast.ArrayDecl))
                       else _zero())
    return c_ast.InitList(out, coord)


class _Designators(c_ast.NodeVisitor):
    def __init__(self, types: _Types):
        self.types = types

    def visit_Decl(self, node):
        if isinstance(node.init, c_ast.InitList):
            node.init = _positional(node.init, node.type, self.types, node.coord)
        self.generic_visit(node)

    def visit_CompoundLiteral(self, node):
        if isinstance(node.init, c_ast.InitList):
            node.init = _positional(node.init, node.type, self.types, node.coord)
        self.generic_visit(node)


# ---- _Bool: C99 converts any non-zero value to 1 (brief 6.13) ----

def _bang(expr):
    if isinstance(expr, c_ast.Constant) and expr.type == "int":
        try:
            return c_ast.Constant("int", "1" if int(expr.value.rstrip("uUlL"), 0) else "0")
        except ValueError:
            pass
    return c_ast.UnaryOp("!", c_ast.UnaryOp("!", expr))


def _bang_init(init, t, types):
    """Normalise the bool members of an already positional initializer."""
    if not isinstance(init, c_ast.InitList):
        return _bang(init) if types.is_bool(t) else init
    rt = types.resolve(t)
    if isinstance(rt, c_ast.ArrayDecl):
        init.exprs = [_bang_init(e, rt.type, types) for e in init.exprs]
    elif isinstance(rt, (c_ast.Struct, c_ast.Union)):
        fields = rt.decls or []
        init.exprs = [_bang_init(e, fields[i].type, types) if i < len(fields) else e
                      for i, e in enumerate(init.exprs)]
    return init


class _Bools(c_ast.NodeVisitor):
    """cc65 has no _Bool; bool is unsigned char there. Every store into a bool is
    normalised with !!: declarations, assignments (compound ones too), returns
    of bool functions and arguments of bool parameters."""

    def __init__(self, types: _Types):
        self.types = types
        self.scopes = [set()]
        self.fields = set()
        self.ret_bool = False

    def bool_name(self, name):
        return any(name in s for s in self.scopes)

    def visit_IdentifierType(self, node):
        if node.names == ["_Bool"]:
            node.names = ["unsigned", "char"]

    def visit_Struct(self, node):
        for d in node.decls or []:
            if self.types.is_bool(d.type):
                self.fields.add(d.name)
        self.generic_visit(node)

    def visit_Decl(self, node):
        if node.name and not isinstance(node.type, c_ast.FuncDecl) and self.types.is_bool(node.type):
            self.scopes[-1].add(node.name)
            if node.init is not None and not isinstance(node.init, c_ast.InitList):
                node.init = _bang(node.init)
        if isinstance(node.init, c_ast.InitList):
            node.init = _bang_init(node.init, node.type, self.types)
        self.generic_visit(node)

    def visit_FuncDef(self, node):
        prev = self.ret_bool
        self.ret_bool = self.types.is_bool(node.decl.type.type)
        self.scopes.append(set())
        params = node.decl.type.args.params if node.decl.type.args else []
        for p in params:
            if isinstance(p, c_ast.Decl) and self.types.is_bool(p.type):
                self.scopes[-1].add(p.name)
        self.generic_visit(node)
        self.scopes.pop()
        self.ret_bool = prev

    def visit_Compound(self, node):
        self.scopes.append(set())
        self.generic_visit(node)
        self.scopes.pop()

    def _is_bool_lvalue(self, lv) -> bool:
        if isinstance(lv, c_ast.ID):
            return self.bool_name(lv.name)
        if isinstance(lv, c_ast.StructRef):
            return lv.field.name in self.fields
        return False

    def visit_Assignment(self, node):
        self.generic_visit(node)
        if self._is_bool_lvalue(node.lvalue):
            if node.op == "=":
                node.rvalue = _bang(node.rvalue)
            else:
                op = node.op[:-1]
                node.rvalue = _bang(c_ast.BinaryOp(op, copy.deepcopy(node.lvalue), node.rvalue))
                node.op = "="

    def visit_Return(self, node):
        self.generic_visit(node)
        if self.ret_bool and node.expr is not None:
            node.expr = _bang(node.expr)

    def visit_FuncCall(self, node):
        self.generic_visit(node)
        if isinstance(node.name, c_ast.ID) and node.args and node.name.name in self.types.funcs:
            fd = self.types.funcs[node.name.name]
            params = fd.args.params if fd.args else []
            for i, p in enumerate(params):
                if i < len(node.args.exprs) and isinstance(p, (c_ast.Decl, c_ast.Typename)) \
                        and self.types.is_bool(p.type):
                    node.args.exprs[i] = _bang(node.args.exprs[i])


# ---- variable-length arrays have no C89 form ----

class _VLAs(c_ast.NodeVisitor):
    def __init__(self, types: _Types):
        self.types = types
        self.depth = 0

    def visit_FuncDef(self, node):
        self.depth += 1
        self.generic_visit(node.body)
        self.depth -= 1

    def visit_ArrayDecl(self, node):
        if self.depth and node.dim is not None:
            for n in _walk(node.dim):
                if isinstance(n, c_ast.ID) and n.name not in self.types.enums:
                    raise Unsupported(f"{node.dim.coord}: variable-length array: its size '{n.name}' "
                                      "is not a constant, and cc65 has no VLAs")
                if isinstance(n, c_ast.FuncCall):
                    raise Unsupported(f"{node.dim.coord}: variable-length array (cc65 has no VLAs)")
        self.generic_visit(node)


def to_c89(source: Path, include_dirs: list[Path], work: Path, defines: list[str] | None = None,
           widen_int: bool = True) -> str:
    _temp_counter[0] = 0          # same input, same output
    text = preprocess(source, include_dirs, work, defines or [])
    try:
        ast = c_parser.CParser().parse(text, filename=str(source))
    except Exception as exc:  # pycparser raises ParseError with file:line
        raise Unsupported(f"cannot parse {source.name}: {exc}") from exc
    types = _Types(ast)
    _VLAs(types).visit(ast)
    _Designators(types).visit(ast)
    _Bools(types).visit(ast)
    ast = _transform(ast)
    _reject_leftovers(ast)
    system = _Widen([Path(__file__).resolve().parent, Path(work) / "c89include"])
    clash = _LibcClash(ast, system._own)
    if clash.names:
        clash.visit(ast)
    if widen_int:
        system.visit(ast)
    # cc65 turns string literals into PETSCII by default; PRG32 text is ASCII.
    charmap = "".join("#pragma charmap (%d, %d)\n" % (i, i) for i in range(1, 256))
    return "/* C89 form of %s, generated by PRG32-retro for cc65. */\n%s%s" % (
        source.name, charmap, c_generator.CGenerator().visit(ast))
