"""Find the sources and entry points of a PRG32 project."""
from __future__ import annotations

import os
import re
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

ENTRY_RE = re.compile(r"\bvoid\s+([A-Za-z_]\w*)_(init|update|draw)\s*\(\s*(?:void)?\s*\)\s*\{")


class ProjectError(Exception):
    pass


@dataclass
class Project:
    name: str
    sources: list[Path]
    entry_prefix: str
    kind: str = "c"                 # c | python
    notes: list[str] = field(default_factory=list)


def _entry_prefixes(text: str) -> set[str]:
    found: dict[str, set[str]] = {}
    for m in ENTRY_RE.finditer(text):
        found.setdefault(m.group(1), set()).add(m.group(2))
    return {p for p, kinds in found.items() if kinds == {"init", "update", "draw"}}


def _python_to_c(py: Path, work: Path, sdk: Path | None) -> Path:
    sdk = sdk or (Path(os.environ["PRG32_SDK"]) if os.environ.get("PRG32_SDK") else None)
    if sdk is None or not (sdk / "prg32" / "python").is_dir():
        raise ProjectError("a PRG32 Python game needs the PRG32 SDK: pass --sdk /path/to/prg32 "
                           "or set PRG32_SDK")
    out = work / (py.stem + ".c")
    cmd = [sys.executable, "-m", "prg32", "python", "to-c", str(py.resolve()), "--out", str(out.resolve())]
    run = subprocess.run(cmd, cwd=sdk, capture_output=True, text=True)
    if run.returncode != 0:
        raise ProjectError("PRG32 Python to C failed:\n" + (run.stderr or run.stdout))
    return out


def load(path: Path, work: Path, entry_prefix: str | None = None, name: str | None = None,
         sdk: Path | None = None) -> Project:
    path = path.resolve()
    if not path.exists():
        raise ProjectError(f"{path} does not exist")
    kind = "c"
    if path.is_dir():
        sources = sorted(p for p in path.glob("*.c"))
        for sub in ("c", "src"):
            if not sources and (path / sub).is_dir():
                sources = sorted((path / sub).glob("*.c"))
        if not sources:
            pys = sorted(path.glob("*.py"))
            asm = sorted(list(path.glob("*.S")) + list(path.glob("*.s")))
            if pys:
                path = pys[0]
            elif asm:
                path = asm[0]
            else:
                raise ProjectError(f"no .c, .py or .S source in {path}")
    if path.is_file():
        if path.suffix == ".py":
            kind = "python"
            sources = [_python_to_c(path, work, sdk)]
        elif path.suffix in (".S", ".s"):
            raise ProjectError(
                f"{path.name} is RISC-V assembly. Assembly cartridges are not supported yet: "
                "the planned 'lift' step will translate them to C first.")
        else:
            sources = [path]
            # Other .c files next to it belong to the same cartridge.
            sources += sorted(p for p in path.parent.glob("*.c") if p != path)
    texts = {s: s.read_text(encoding="utf-8", errors="replace") for s in sources}
    if entry_prefix is None:
        prefixes = set()
        for t in texts.values():
            prefixes |= _entry_prefixes(t)
        if len(prefixes) != 1:
            raise ProjectError(
                "cannot tell the entry points: found " +
                (", ".join(sorted(prefixes)) or "no <prefix>_init/_update/_draw functions") +
                "; pass --entry-prefix")
        entry_prefix = prefixes.pop()
    if name is None:
        base = path if path.is_dir() else path.parent
        generic = ("c", "src", "python", "py", "asm", "graphics", "ascii")
        name = base.name if base.name not in generic else base.parent.name
    name = re.sub(r"[^A-Za-z0-9_-]+", "_", name).strip("_") or "game"
    return Project(name=name, sources=sources, entry_prefix=entry_prefix, kind=kind)
