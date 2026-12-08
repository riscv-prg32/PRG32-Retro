"""PRG32-retro command line.

    PRG32-retro check PROJECT          (or: python3 -m prg32retro ...)
    PRG32-retro doctor
    PRG32-retro build PROJECT --target c64|amiga|all [--out DIR]

PROJECT is a cartridge .c file, a PRG32 Python game.py, or a folder holding
either.
"""
from __future__ import annotations

import argparse
import sys
import tempfile
from pathlib import Path

from . import checker, project as projmod, toolchain


def _load(args, work):
    return projmod.load(Path(args.project), work, entry_prefix=args.entry_prefix,
                        name=args.name, sdk=Path(args.sdk) if args.sdk else None)


def cmd_check(args) -> int:
    with tempfile.TemporaryDirectory() as tmp:
        try:
            proj = _load(args, Path(tmp))
        except projmod.ProjectError as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        report = checker.check(proj.sources, proj.entry_prefix)
        print(f"{proj.name}: entry prefix '{proj.entry_prefix}', "
              f"{len(proj.sources)} source file(s)")
        print(checker.format_report(report))
        return 0 if all(report.ok(t) for t in checker.TARGETS) else 1


def cmd_build(args) -> int:
    targets = list(checker.TARGETS) if args.target == "all" else [args.target]
    out = Path(args.out)
    status = 0
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(args.keep_work) if args.keep_work else Path(tmp)
        try:
            proj = _load(args, work)
        except projmod.ProjectError as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        report = checker.check(proj.sources, proj.entry_prefix)
        for t in targets:
            findings = report.findings[t]
            for f in findings:
                print(f"{t}: {f.level}: {f.message}", file=sys.stderr)
            if not report.ok(t) and not args.force:
                print(f"{t}: skipped ({proj.name} uses features this target does not support; "
                      "--force tries anyway)", file=sys.stderr)
                status = 1
                continue
            try:
                if t == "c64":
                    from . import target_c64 as mod
                else:
                    from . import target_amiga as mod
                if t == "c64":
                    files = mod.build(proj, work / t, out, int_bits=args.c64_int)
                else:
                    files = mod.build(proj, work / t, out, m68k_prefix=args.m68k_prefix)
            except Exception as exc:  # BuildError and toolchain failures
                print(f"{t}: build failed: {exc}", file=sys.stderr)
                status = 1
                continue
            extra = mod.memory_summary(work / t)
            print(f"{t}: built {', '.join(str(f) for f in files)}" + (f" ({extra})" if extra else ""))
    return status


def cmd_doctor(args) -> int:
    report, ok = toolchain.doctor(args.m68k_prefix)
    print(report)
    return 0 if ok else 1


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="PRG32-retro",
                                 description="Build PRG32 cartridges for the Commodore 64 and the Amiga.")
    sub = ap.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("doctor", help="show which compilers were found, with install hints")
    d.add_argument("--m68k-prefix", help="m68k gcc prefix, e.g. m68k-elf- or C:/m68k/bin/m68k-elf-")
    for name in ("check", "build"):
        p = sub.add_parser(name)
        p.add_argument("project", help="cartridge .c, game.py, or a folder with either")
        p.add_argument("--entry-prefix", help="prefix of the <prefix>_init/_update/_draw functions")
        p.add_argument("--name", help="output name (default: folder name)")
        p.add_argument("--sdk", help="PRG32 SDK checkout, for PRG32 Python games")
        if name == "build":
            p.add_argument("--target", choices=["c64", "amiga", "all"], default="all")
            p.add_argument("--out", default="dist", help="output folder (default: dist)")
            p.add_argument("--force", action="store_true", help="build even when the check fails")
            p.add_argument("--keep-work", help="keep intermediate files in this folder")
            p.add_argument("--m68k-prefix",
                           help="m68k gcc prefix (default: PRG32_RETRO_M68K_PREFIX, else the first "
                                "of m68k-elf-, m68k-linux-gnu-, ... found on PATH)")
            p.add_argument("--c64-int", type=int, choices=[16, 32], default=32,
                           help="width of int in the cartridge's own C64 code: 32 (default) computes "
                                "like the RISC-V console, 16 is faster but can overflow")
    args = ap.parse_args(argv)
    if args.cmd == "doctor":
        return cmd_doctor(args)
    return cmd_check(args) if args.cmd == "check" else cmd_build(args)
