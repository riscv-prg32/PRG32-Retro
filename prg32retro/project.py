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
    kind: str = "c"                 # c | python | blocks | asm | prg32
    notes: list[str] = field(default_factory=list)
    audio_block: bytes | None = None   # AUD0 block carried by a .prg32 cartridge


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
            carts = sorted(path.glob("*.prg32"))
            blocks = sorted(p for p in path.glob("*.json") if _is_blocks(p))
            pys = sorted(path.glob("*.py"))
            asm = sorted(list(path.glob("*.S")) + list(path.glob("*.s")))
            if pys:
                path = pys[0]
            elif carts and not asm:
                path = carts[0]
            elif blocks and not asm:
                path = blocks[0]
            elif asm:
                path = asm[0]
            else:
                raise ProjectError(f"no .c, .py or .S source in {path}")
    if path.is_file():
        if path.suffix == ".py":
            kind = "python"
            sources = [_python_to_c(path, work, sdk)]
        elif path.suffix in (".S", ".s"):
            kind = "asm"
            src, notes = _asm_to_c(path, work, entry_prefix)
            sources, entry_prefix = [src], RV_PREFIX
        elif path.suffix == ".json":
            kind = "blocks"
            sources = [_blocks_to_c(path, work, sdk)]
        elif path.suffix == ".prg32":
            kind = "prg32"
            src, notes, audio = _prg32_to_c(path, work)
            sources, entry_prefix = [src], RV_PREFIX
        else:
            sources = [path]
            # Other .c files next to it belong to the same cartridge.
            sources += sorted(p for p in path.parent.glob("*.c") if p != path)
    texts = {s: s.read_text(encoding="utf-8", errors="replace") for s in sources}
    # A .c file that another source #includes is part of that translation
    # unit (the upstream builder compiles one), not a unit of its own.
    included = {m for t in texts.values() for m in re.findall(r'#\s*include\s+"([^"]+\.c)"', t)}
    if included and len(sources) > 1:
        sources = [s for s in sources if s.name not in included] or sources
        texts = {s: texts[s] for s in sources}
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
    if name is None and path.is_file() and path.suffix in (".prg32", ".json"):
        name = path.stem
    if name is None:
        base = path if path.is_dir() else path.parent
        generic = ("c", "src", "python", "py", "asm", "graphics", "ascii")
        name = base.name if base.name not in generic else base.parent.name
    name = re.sub(r"[^A-Za-z0-9_-]+", "_", name).strip("_") or "game"
    proj = Project(name=name, sources=sources, entry_prefix=entry_prefix, kind=kind)
    if kind in ("asm", "prg32"):
        proj.notes = notes
    if kind == "prg32":
        proj.audio_block = audio
    return proj


RV_PREFIX = "rvgame"

BLOCKS_ABIS = ("prg32-construction-kit-project-1.0", "prg32-construction-kit-game-1.1")

_BLOCKS_SCRIPT = """
import json, sys
from prg32.python import generator
data = json.load(open(sys.argv[1], encoding="utf-8"))
if data.get("abi") == "prg32-construction-kit-game-1.1":
    ir = data
else:
    ir = generator.blocks_to_ir(data.get("blocks_json", data), data)
open(sys.argv[2], "w", encoding="utf-8").write(generator.ir_to_c(ir))
"""


def _is_blocks(path: Path) -> bool:
    try:
        head = path.read_text(encoding="utf-8", errors="replace")[:400]
    except OSError:
        return False
    return any(abi in head for abi in BLOCKS_ABIS)


def _blocks_to_c(path: Path, work: Path, sdk: Path | None) -> Path:
    """A PRG32-Construction-Kit project (Blocks) or game IR, through the SDK's generator."""
    if not _is_blocks(path):
        raise ProjectError(f"{path.name} is not a PRG32-Construction-Kit project or game IR "
                           f"(abi {' or '.join(BLOCKS_ABIS)})")
    sdk = sdk or (Path(os.environ["PRG32_SDK"]) if os.environ.get("PRG32_SDK") else None)
    if sdk is None or not (sdk / "prg32" / "python" / "generator.py").is_file():
        raise ProjectError("a Blocks project needs the PRG32 SDK: pass --sdk /path/to/prg32 "
                           "or set PRG32_SDK")
    work.mkdir(parents=True, exist_ok=True)
    out = work / (re.sub(r"\W+", "_", path.stem) + ".c")
    run = subprocess.run([sys.executable, "-c", _BLOCKS_SCRIPT, str(path.resolve()), str(out.resolve())],
                         cwd=sdk, capture_output=True, text=True)
    if run.returncode != 0:
        raise ProjectError("Blocks to C failed:\n" + (run.stderr or run.stdout)[-1500:])
    return out


def _prg32_to_c(path: Path, work: Path):
    from .rv import prg32file, recomp
    try:
        cart = prg32file.read(path)
        text, prog = recomp.recompile(cart.image, RV_PREFIX)
    except (prg32file.CartridgeError, recomp.RecompileError) as exc:
        raise ProjectError(f"{path.name}: {exc}") from exc
    work.mkdir(parents=True, exist_ok=True)
    out = work / "rvgame.c"
    out.write_text(text, encoding="utf-8")
    notes = [f"recompiled {len(prog.code)} RV32IMAC instructions, {len(prog.imports)} ABI imports"]
    return out, notes, cart.audio_block


def _asm_to_c(path: Path, work: Path, entry_prefix: str | None):
    from .rv import asm, recomp
    try:
        img = asm.assemble_file(path, entry_prefix)
        text, prog = recomp.recompile(img, RV_PREFIX)
    except (asm.AsmError, recomp.RecompileError) as exc:
        raise ProjectError(f"{path.name}: {exc}") from exc
    work.mkdir(parents=True, exist_ok=True)
    out = work / "rvgame.c"
    out.write_text(text, encoding="utf-8")
    notes = [f"lifted {len(prog.code)} RV32IMAC instructions, {len(prog.imports)} ABI imports"]
    return out, notes
