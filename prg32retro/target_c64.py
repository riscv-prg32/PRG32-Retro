"""Build a PRG32 project into a Commodore 64 program (.prg) and disk (.d64)."""
from __future__ import annotations

import re
import subprocess
from pathlib import Path

from . import c89, d64, toolchain
from .project import Project

RUNTIME = Path(__file__).resolve().parent / "runtime"
HIMEM = 0x8000   # VIC banks 2 and 3 above hold the two screens


class BuildError(Exception):
    pass


def _run(cmd, cwd=None):
    out = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if out.returncode != 0:
        raise BuildError(f"{' '.join(map(str, cmd[:2]))} failed:\n{out.stderr or out.stdout}")
    return out


def build(project: Project, work: Path, dist: Path, int_bits: int = 32) -> list[Path]:
    try:
        cl65 = toolchain.find_cl65().path
    except toolchain.ToolMissing as exc:
        raise BuildError(str(exc)) from exc
    work.mkdir(parents=True, exist_ok=True)
    dist.mkdir(parents=True, exist_ok=True)
    inc = RUNTIME / "include"
    game_c = []
    for src in project.sources:
        try:
            text = c89.to_c89(src, [inc, src.parent], work, widen_int=(int_bits == 32))
        except c89.Unsupported as exc:
            raise BuildError(str(exc)) from exc
        out = work / f"game_{src.stem}.c"
        out.write_text(text, encoding="utf-8")
        game_c.append(out)
    prg = dist / f"{project.name}-c64.prg"
    mapfile = work / "c64.map"
    p = project.entry_prefix
    common = ["-t", "c64", "-Oirs", "-I", str(inc), "-I", str(RUNTIME / "common")]
    objs = []
    # Cartridge code: normal (reentrant) locals.
    for c in game_c:
        obj = c.with_suffix(".o")
        _run([cl65, *common, "-c", "-o", str(obj), str(c)], cwd=work)
        objs.append(obj)
    # Runtime: static locals (-Cl) are much faster on the 6502.
    runtime_units = [RUNTIME / "common" / "prg32_common.c", RUNTIME / "common" / "font8.c",
                     RUNTIME / "c64" / "c64.c", RUNTIME / "c64" / "c64_tables.c",
                     RUNTIME / "c64" / "c64_irq.s", RUNTIME / "c64" / "c64_draw.s"]
    for i, src in enumerate(runtime_units):
        obj = work / f"rt{i}_{src.stem}.o"
        flags = ["-Cl", f"-DPRG32_ENTRY_INIT={p}_init", f"-DPRG32_ENTRY_UPDATE={p}_update",
                 f"-DPRG32_ENTRY_DRAW={p}_draw"] if src.suffix == ".c" else []
        _run([cl65, *common, *flags, "-c", "-o", str(obj), str(src)], cwd=work)
        objs.append(obj)
    try:
        _run([cl65, "-t", "c64", "-Wl", f"-D,__HIMEM__=0x{HIMEM:04X}", "-m", str(mapfile),
              "-o", str(prg), *map(str, objs)], cwd=work)
    except BuildError as exc:
        msg = str(exc)
        if "overflow" in msg.lower() or "exceeds" in msg.lower():
            msg += f"\nThe program does not fit below ${HIMEM:04X} (about 30 KB for code and data)."
        raise BuildError(msg) from exc
    disk = dist / f"{project.name}-c64.d64"
    disk_name = re.sub(r"[^A-Z0-9 ]", " ", project.name.upper())[:16].strip() or "PRG32"
    file_name = re.sub(r"[^A-Z0-9 ]", " ", project.name.upper())[:16].strip() or "GAME"
    d64.write_d64(disk, disk_name, [(file_name, prg.read_bytes())])
    return [prg, disk]


def memory_summary(work: Path) -> str:
    mapfile = work / "c64.map"
    if not mapfile.exists():
        return ""
    text = mapfile.read_text(encoding="utf-8", errors="replace")
    seg = dict(re.findall(r"^(CODE|RODATA|DATA|BSS)\s+\w+\s+(\w+)", text, re.M))
    if "BSS" in seg:
        end = int(seg["BSS"], 16)
        return f"uses $0801-${end:04X} ({end - 0x0801} bytes) of ${HIMEM:04X}"
    return ""
