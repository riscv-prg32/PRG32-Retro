#!/usr/bin/env python3
"""cc65 against llvm-mos on the corpus's own code (brief 4.4).

    python3 tools/c64_compilers.py --out artifacts/compilers [--corpus DIR] [--frames 30]

Every corpus project's C is put through the same C99->C89 rewrite as the C64
build, with int widened to 32 bits so both compilers compute like the RISC-V
console. It is then compiled for a bare 6502 simulator by each compiler:

  cc65       cl65 -t sim6502 -Oirs                run by sim65 --cycles
  llvm-mos   mos-sim-clang -Os, and -O2, no LTO   run by mos-sim --cycles

Without link-time optimisation, as cc65 has none: LTO would inline the stubs
into the game and fold them away.

A harness calls <prefix>_init() once and then <prefix>_update() and
<prefix>_draw() for N frames. The PRG32 calls it makes are stubs: the clock
advances 33 ms per call, the input is a fixed pseudo-random sequence and the
rest return 0. So the cycle count is the game's own logic, the part that
differs between compilers, and not the C64 runtime (which is hand-tuned 6502
in c64_draw.s for cc65). The code size is the game's own objects only.

Writes compilers.json and compilers.md (docs/evaluation.md).
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(HERE))

from prg32retro import abi_data, c89, checker, project  # noqa: E402
import build_corpus  # noqa: E402

RUNTIME = ROOT / "prg32retro" / "runtime"
STUB_BODY = {
    "prg32_ticks_ms": "bench_ms += 33u; return bench_ms;",
    "prg32_input_read": "bench_rng = bench_rng * 1103515245ul + 12345ul; return (bench_rng >> 16) & 0xFFul;",
}


def stubs(used: set[str]) -> str:
    out = ['#include "prg32.h"', "unsigned long bench_ms, bench_rng = 1;"]
    for name, ret, args, _ in abi_data.FUNCTIONS:
        if name not in used:
            continue
        params = ", ".join("..." if a == "..." else f"{a} a{i}" for i, a in enumerate(args)) or "void"
        uses = " ".join(f"(void)a{i};" for i, a in enumerate(args) if a != "...")
        body = STUB_BODY.get(name, "return 0;" if ret != "void" else "")
        if ret != "void" and name not in STUB_BODY:
            body = f"return ({ret})0;"
        out.append(f"{ret} {name}({params}) {{ {uses} {body} }}")
    return "\n".join(out) + "\n"


def harness(prefix: str, frames: int) -> str:
    return (f"void {prefix}_init(void);\nvoid {prefix}_update(void);\nvoid {prefix}_draw(void);\n"
            "int main(void) {\n    int i;\n"
            f"    {prefix}_init();\n    for (i = 0; i < {frames}; ++i) {{ {prefix}_update(); {prefix}_draw(); }}\n"
            "    return 0;\n}\n")


def _run(cmd, cwd):
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=1800)


def _cycles(text: str) -> int | None:
    m = re.search(r"(\d+)\s+cycles", text)
    return int(m.group(1)) if m else None


def measure(name: str, path: Path, extra: list[str], frames: int, work: Path) -> dict:
    work.mkdir(parents=True, exist_ok=True)
    args = dict(zip(extra[::2], extra[1::2]))
    proj = project.load(path, work, entry_prefix=args.get("--entry-prefix"),
                        sdk=Path(args["--sdk"]) if "--sdk" in args else None)
    report = checker.check(proj.sources, proj.entry_prefix)
    inc = RUNTIME / "include"
    games = []
    for src in proj.sources:
        text = c89.to_c89(src, [inc, src.parent], work, widen_int=True)
        dst = work / f"game_{src.stem}.c"
        dst.write_text(text, encoding="utf-8")
        games.append(dst)
    (work / "stubs.c").write_text(stubs(set(report.used_api)), encoding="utf-8")
    (work / "main.c").write_text(harness(proj.entry_prefix, frames), encoding="utf-8")
    common = [str(g) for g in games] + [str(work / "stubs.c"), str(work / "main.c")]
    res = {"project": name}
    # cc65
    r = _run(["cl65", "-t", "sim6502", "-Oirs", "-I", str(inc), "-o", "g65", *common], work)
    if r.returncode == 0:
        size = 0
        for g in games:
            obj = work / (g.stem + ".o65")
            _run(["cl65", "-t", "sim6502", "-Oirs", "-I", str(inc), "-c", "-o", str(obj), str(g)], work)
            seg = _run(["od65", "--dump-segsize", str(obj)], work).stdout
            size += sum(int(n) for n in re.findall(r"^\s*CODE:\s*(\d+)", seg, re.M))
        run = _run(["sim65", "-c", "g65"], work)
        res["cc65"] = {"code": size, "cycles": _cycles(run.stdout + run.stderr), "exit": run.returncode}
    else:
        res["cc65"] = {"error": (r.stderr or r.stdout).strip().splitlines()[-1][:200]}
    # llvm-mos
    for opt in ("-Os", "-O2"):
        key = f"llvm-mos {opt}"
        r = _run(["mos-sim-clang", opt, "-fno-lto", "-I", str(inc), "-o", f"gmos{opt}", *common], work)
        if r.returncode != 0:
            res[key] = {"error": (r.stderr or r.stdout).strip().splitlines()[-1][:200]}
            continue
        size = 0
        for g in games:
            obj = work / (g.stem + f"{opt}.o")
            _run(["mos-sim-clang", opt, "-fno-lto", "-I", str(inc), "-c", "-o", str(obj), str(g)], work)
            out = _run(["llvm-size", "-A", str(obj)], work).stdout
            size += sum(int(n) for n in re.findall(r"^\.text\S*\s+(\d+)", out, re.M))
        run = _run(["mos-sim", "--cycles", f"gmos{opt}"], work)
        res[key] = {"code": size, "cycles": _cycles(run.stdout + run.stderr), "exit": run.returncode}
    return res


def table(results: list[dict]) -> str:
    cols = ["cc65", "llvm-mos -Os", "llvm-mos -O2"]
    lines = ["| Project | " + " | ".join(f"{c} code (B) | {c} cycles" for c in cols) + " | speed-up -O2 |",
             "|---|" + "---:|" * (2 * len(cols) + 1)]
    for r in results:
        cells = []
        for c in cols:
            v = r.get(c, {})
            if "error" in v or not v.get("cycles"):
                cells += ["—", "—"]
            else:
                cells += [str(v["code"]), f"{v['cycles']:,}"]
        a, b = r.get("cc65", {}).get("cycles"), r.get("llvm-mos -O2", {}).get("cycles")
        cells.append(f"{a / b:.2f}×" if a and b else "—")
        lines.append(f"| {r['project']} | " + " | ".join(cells) + " |")
    return "\n".join(lines) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default="artifacts/compilers")
    ap.add_argument("--corpus", default=os.environ.get("PRG32_CORPUS"))
    ap.add_argument("--frames", type=int, default=30)
    ap.add_argument("--only", nargs="*", help="project names")
    args = ap.parse_args()
    if not args.corpus:
        ap.error("no corpus: pass --corpus or set PRG32_CORPUS")
    for tool in ("cl65", "sim65", "mos-sim-clang", "mos-sim", "llvm-size"):
        if not shutil.which(tool):
            ap.error(f"{tool} not found (the pinned image has it)")
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    results = []
    with tempfile.TemporaryDirectory() as tmp:
        for name, path, extra in build_corpus.projects(Path(args.corpus)):
            if args.only and name not in args.only:
                continue
            r = measure(name, path, extra, args.frames, Path(tmp) / name)
            results.append(r)
            print(json.dumps(r))
    (out / "compilers.json").write_text(json.dumps(results, indent=1) + "\n")
    (out / "compilers.md").write_text(table(results))
    print(table(results))
    return 0


if __name__ == "__main__":
    sys.exit(main())
