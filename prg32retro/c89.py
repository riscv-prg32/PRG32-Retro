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
typedef unsigned char bool;
#define true 1
#define false 0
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
        if isinstance(node.init, c_ast.InitList) and any(
                isinstance(e, c_ast.NamedInitializer) for e in node.init.exprs):
            raise Unsupported(f"{node.coord}: designated initializers are not supported by cc65")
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
    as it does on RISC-V. Declarations from headers keep their types."""

    def __init__(self, own_files):
        self.own_files = {_norm(f) for f in own_files}
        self._seen = {}

    def _own(self, name) -> bool:
        # pcpp may write a file's name relative to the working directory.
        if name not in self._seen:
            self._seen[name] = _norm(name) in self.own_files
        return self._seen[name]

    def visit_IdentifierType(self, node):
        if node.coord is not None and node.coord.file and self._own(node.coord.file):
            new = _WIDEN.get(tuple(node.names))
            if new:
                node.names = list(new)


class _Leftovers(c_ast.NodeVisitor):
    def visit_CompoundLiteral(self, node):
        raise Unsupported(f"{node.coord}: this compound literal form is not supported by cc65 "
                          "(only 'x = (T){...};' and 'T x = (T){...};' are rewritten)")


def _reject_leftovers(ast):
    _Leftovers().visit(ast)


def to_c89(source: Path, include_dirs: list[Path], work: Path, defines: list[str] | None = None,
           widen_int: bool = True) -> str:
    _temp_counter[0] = 0          # same input, same output
    text = preprocess(source, include_dirs, work, defines or [])
    try:
        ast = c_parser.CParser().parse(text, filename=str(source))
    except Exception as exc:  # pycparser raises ParseError with file:line
        raise Unsupported(f"cannot parse {source.name}: {exc}") from exc
    ast = _transform(ast)
    _reject_leftovers(ast)
    if widen_int:
        _Widen({source_label(source)}).visit(ast)
    # cc65 turns string literals into PETSCII by default; PRG32 text is ASCII.
    charmap = "".join("#pragma charmap (%d, %d)\n" % (i, i) for i in range(1, 256))
    return "/* C89 form of %s, generated by PRG32-retro for cc65. */\n%s%s" % (
        source.name, charmap, c_generator.CGenerator().visit(ast))
