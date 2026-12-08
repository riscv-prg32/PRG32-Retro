"""PRG32-retro command line.

    PRG32-retro check PROJECT          (or: python3 -m prg32retro ...)
    PRG32-retro doctor
    PRG32-retro build PROJECT --target c64|amiga|host|all [--out DIR]
    PRG32-retro run PROJECT [--frames N] [--input TRACE] [--dump 0,30|all]

`run` builds the host reference target and runs it with a simulated clock:
it writes frames.txt (a CRC per frame), PPM frames, audio.log and debug.log.

PROJECT is a cartridge .c file, a PRG32 Python game.py, or a folder holding
either.
"""
from __future__ import annotations

import argparse
import sys
import tempfile
from pathlib import Path

from . import checker, project as projmod, runtime_build, toolchain


def _load(args, work):
    return projmod.load(Path(args.project), work, entry_prefix=args.entry_prefix,
                        name=args.name, sdk=Path(args.sdk) if args.sdk else None)


def _check(proj):
    """The AST check of the project's C; recompiled RISC-V code is checked by the recompiler."""
    if proj.kind in ("asm", "prg32"):
        report = checker.Report()
        for note in proj.notes:
            report.add(checker.ALL_TARGETS, "warning", note)
        report.add(["c64"], "warning", "recompiled RISC-V code runs far below 30 fps on the 6510 "
                                       "and needs its image in RAM; prefer the C source")
        return report
    return checker.check(proj.sources, proj.entry_prefix, audio_bytes=len(proj.audio_block or b""))


def cmd_check(args) -> int:
    with tempfile.TemporaryDirectory() as tmp:
        try:
            proj = _load(args, Path(tmp))
        except projmod.ProjectError as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        report = _check(proj)
        print(f"{proj.name}: entry prefix '{proj.entry_prefix}', "
              f"{len(proj.sources)} source file(s)")
        print(checker.format_report(report))
        return 0 if all(report.ok(t) for t in checker.TARGETS) else 1


def cmd_build(args) -> int:
    targets = list(checker.TARGETS) if args.target == "all" else [args.target]
    out = Path(args.out).resolve()
    status = 0
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(args.keep_work).resolve() if args.keep_work else Path(tmp)
        try:
            proj = _load(args, work)
        except projmod.ProjectError as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        report = _check(proj)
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
                files, mod = _build_one(t, proj, work, out, args)
            except Exception as exc:  # BuildError and toolchain failures
                print(f"{t}: build failed: {exc}", file=sys.stderr)
                status = 1
                continue
            extra = mod.memory_summary(work / t)
            print(f"{t}: built {', '.join(str(f) for f in files)}" + (f" ({extra})" if extra else ""))
    return status


def _audio_block(args, proj):
    if getattr(args, "audio_block", None):
        return Path(args.audio_block).read_bytes()
    if getattr(proj, "audio_block", None):
        return proj.audio_block
    base = Path(args.project).resolve()
    return runtime_build.find_audio_block(base if base.is_dir() else base.parent)


def _build_one(t, proj, work, out, args):
    block = _audio_block(args, proj)
    blocking = getattr(args, "buzzer", "block") == "block"
    if t == "c64":
        from . import target_c64 as mod
        files = mod.build(proj, work / t, out, int_bits=args.c64_int, audio_block=block,
                          buzzer_blocking=blocking)
    elif t == "amiga":
        from . import target_amiga as mod
        files = mod.build(proj, work / t, out, m68k_prefix=args.m68k_prefix, audio_block=block,
                          buzzer_blocking=blocking)
    else:
        from . import target_host as mod
        files = mod.build(proj, work / t, out, audio_block=block, buzzer_blocking=blocking)
    return files, mod


def cmd_run(args) -> int:
    from . import target_host
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(args.keep_work).resolve() if args.keep_work else Path(tmp)
        try:
            proj = _load(args, work)
            exe = target_host.build(proj, work / "host", work / "bin",
                                    audio_block=_audio_block(args, proj),
                                    buzzer_blocking=args.buzzer == "block")[0]
        except (projmod.ProjectError, target_host.BuildError) as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        res = target_host.run(exe, Path(args.out), frames=args.frames,
                              input_trace=Path(args.input) if args.input else None,
                              dump=args.dump or "")
        sys.stdout.write(res.stdout)
        sys.stderr.write(res.stderr)
        print(f"host: {args.frames} frames in {args.out}" if res.returncode == 0
              else f"host: exited with {res.returncode}")
        return res.returncode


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
    for name in ("check", "build", "run"):
        p = sub.add_parser(name)
        p.add_argument("project", help="cartridge .c, game.py, or a folder with either")
        p.add_argument("--entry-prefix", help="prefix of the <prefix>_init/_update/_draw functions")
        p.add_argument("--name", help="output name (default: folder name)")
        p.add_argument("--sdk", help="PRG32 SDK checkout, for PRG32 Python games")
        if name in ("build", "run"):
            p.add_argument("--keep-work", help="keep intermediate files in this folder")
            p.add_argument("--audio-block", help="packed AUD0 audio block to embed "
                           "(default: the project's build/audio.block, if any)")
            p.add_argument("--buzzer", choices=["block", "async"], default="block",
                           help="prg32_buzzer_tone waits for the tone like the firmware (block, "
                                "default) or returns at once (async)")
        if name == "run":
            p.add_argument("--out", default="host-out", help="output folder (default: host-out)")
            p.add_argument("--frames", type=int, default=300, help="frames to run (default 300)")
            p.add_argument("--input", help="input trace: lines 'FRAME HEXMASK [PLAYER]' or 'FRAME key CODE'")
            p.add_argument("--dump", help="frames to save as PPM: comma list or 'all'")
        if name == "build":
            p.add_argument("--target", choices=["c64", "amiga", "host", "all"], default="all")
            p.add_argument("--out", default="dist", help="output folder (default: dist)")
            p.add_argument("--force", action="store_true", help="build even when the check fails")
            p.add_argument("--m68k-prefix",
                           help="m68k gcc prefix (default: PRG32_RETRO_M68K_PREFIX, else the first "
                                "of m68k-elf-, m68k-linux-gnu-, ... found on PATH)")
            p.add_argument("--c64-int", type=int, choices=[16, 32], default=32,
                           help="width of int in the cartridge's own C64 code: 32 (default) computes "
                                "like the RISC-V console, 16 is faster but can overflow")
    args = ap.parse_args(argv)
    if args.cmd == "doctor":
        return cmd_doctor(args)
    if args.cmd == "run":
        return cmd_run(args)
    return cmd_check(args) if args.cmd == "check" else cmd_build(args)
