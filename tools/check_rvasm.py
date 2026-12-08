#!/usr/bin/env python3
"""Compare prg32retro.rv.asm with GNU as on RISC-V assembly files.

    python3 tools/check_rvasm.py FILE.S... [--as riscv64-unknown-elf-as]

Each file is preprocessed once (pcpp), assembled by both assemblers
(-march=rv32im -mabi=ilp32 -mno-relax, so no compressed or relaxed forms),
and the .text, .rodata and .data bytes are compared. Words GNU as leaves for
the linker (relocations: calls, la, %hi/%lo) are skipped, since only the
final link fills them. Exit status 1 on any difference.
"""
from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from prg32retro.rv import asm  # noqa: E402


def gnu_sections(obj: Path, objcopy: str, objdump: str):
    out = {}
    for sec in ("text", "rodata", "data"):
        b = obj.with_suffix(f".{sec}")
        subprocess.run([objcopy, "-O", "binary", f"--only-section=.{sec}", str(obj), str(b)], check=True)
        out[sec] = b.read_bytes() if b.exists() else b""
    relocs = {"text": set(), "rodata": set(), "data": set()}
    text = subprocess.run([objdump, "-r", str(obj)], capture_output=True, text=True, check=True).stdout
    cur = None
    for line in text.splitlines():
        if line.startswith("RELOCATION RECORDS FOR [."):
            cur = line.split("[.")[1].split("]")[0]
        elif cur in relocs and line[:8].strip() and all(c in "0123456789abcdef" for c in line[:8]):
            off = int(line[:8], 16)
            relocs[cur].add(off & ~3)
            if "PCREL_HI20" in line or "CALL" in line:
                relocs[cur].add((off & ~3) + 4)
    return out, relocs


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    ap.add_argument("--as", dest="gas", default="riscv64-unknown-elf-as")
    a = ap.parse_args()
    prefix = a.gas[:-2]
    bad = 0
    for f in a.files:
        path = Path(f)
        text = asm.preprocess(path)
        a_ = asm.Assembler(text, path.name)
        a_.assemble(None)
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "g.s"
            # GNU as comments are '#'; the preprocessed text has none left.
            src.write_text(text.replace(".option norelax", ""), encoding="utf-8")
            obj = Path(tmp) / "g.o"
            r = subprocess.run([a.gas, "-march=rv32im", "-mabi=ilp32", "-mno-relax", "-o", str(obj), str(src)],
                               capture_output=True, text=True)
            if r.returncode:
                print(f"{path}: GNU as failed: {r.stderr.strip()[:300]}")
                bad += 1
                continue
            gnu, relocs = gnu_sections(obj, prefix + "objcopy", prefix + "objdump")
        mine = a_._sections
        diffs = []
        for sec in ("text", "rodata", "data"):
            m, g = mine[sec], gnu[sec]
            if len(m) != len(g):
                diffs.append(f".{sec}: {len(m)} bytes here, {len(g)} from GNU as")
                continue
            for off in range(0, len(g), 4):
                if (off & ~3) in relocs[sec]:
                    continue
                if m[off:off + 4] != g[off:off + 4]:
                    diffs.append(f".{sec}+{off:#x}: {m[off:off + 4].hex()} vs {g[off:off + 4].hex()}")
        status = "ok" if not diffs else "DIFFERENT"
        print(f"{status:9} {path}" + "".join(f"\n          {d}" for d in diffs[:8]))
        bad += bool(diffs)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
