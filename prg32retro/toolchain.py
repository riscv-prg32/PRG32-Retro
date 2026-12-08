"""Find the external compilers PRG32-retro needs, on Linux, macOS and Windows.

Only two programs are needed, one per machine:

* C64:   cl65 from cc65.
* Amiga: a gcc that targets m68k ELF (bare-metal ``m68k-elf-`` or a Linux
  cross gcc such as ``m68k-linux-gnu-``). The gcc driver also assembles and
  links, so no separate as/ld/objcopy is called.

Everything else (preprocessing, disk images, AmigaDOS executables) is Python.
"""
from __future__ import annotations

import os
import platform
import shutil
import subprocess
from dataclasses import dataclass
from pathlib import Path

M68K_PREFIXES = (
    "m68k-elf-",
    "m68k-linux-gnu-",
    "m68k-unknown-elf-",
    "m68k-none-elf-",
    "m68k-unknown-linux-gnu-",
    "m68k-suse-linux-",
    "m68k-atari-mintelf-",
)


class ToolMissing(Exception):
    pass


@dataclass
class Tool:
    path: str
    version: str = ""


def _system() -> str:
    s = platform.system()
    return {"Darwin": "macos", "Windows": "windows"}.get(s, "linux")


def _version(cmd) -> str:
    try:
        out = subprocess.run(cmd, capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.TimeoutExpired):
        return ""
    text = (out.stdout or out.stderr).strip().splitlines()
    return text[0] if text else ""


def _which_in(name: str, dirs) -> str | None:
    for d in dirs:
        if d:
            found = shutil.which(name, path=str(d))
            if found:
                return found
    return None


HINTS = {
    "cl65": {
        "linux": "Debian/Ubuntu: sudo apt install cc65 (other distributions: package 'cc65')",
        "macos": "brew install cc65",
        "windows": "choco install cc65-compiler, or unzip a cc65 Windows snapshot and set "
                   "CC65_HOME to its folder",
    },
    "m68k": {
        "linux": "Debian/Ubuntu: sudo apt install gcc-m68k-linux-gnu (Arch: m68k-elf-gcc from AUR)",
        "macos": "brew install m68k-elf-gcc",
        "windows": "install a prebuilt m68k-elf gcc for Windows and add its bin folder to PATH, "
                   "or set PRG32_RETRO_M68K_PREFIX to the full path prefix "
                   "(for example C:/m68k/bin/m68k-elf-)",
    },
}


def find_cl65() -> Tool:
    dirs = []
    if os.environ.get("CC65_HOME"):
        dirs.append(Path(os.environ["CC65_HOME"]) / "bin")
    found = _which_in("cl65", dirs) or shutil.which("cl65")
    if not found and _system() == "windows":
        found = _which_in("cl65", [Path("C:/cc65/bin"), Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "cc65" / "bin"])
    if not found:
        raise ToolMissing("cl65 (cc65) not found. Install: " + HINTS["cl65"][_system()])
    return Tool(found, _version([found, "--version"]))


def _gcc_for_prefix(prefix: str) -> str | None:
    return shutil.which(prefix + "gcc")


def find_m68k_gcc(prefix: str | None = None) -> Tool:
    """prefix: explicit choice (option or PRG32_RETRO_M68K_PREFIX), may include a path."""
    prefix = prefix or os.environ.get("PRG32_RETRO_M68K_PREFIX")
    candidates = [prefix] if prefix else list(M68K_PREFIXES)
    for p in candidates:
        gcc = _gcc_for_prefix(p)
        if gcc:
            machine = _version([gcc, "-dumpmachine"])
            if machine and not machine.startswith("m68k"):
                continue
            return Tool(gcc, _version([gcc, "--version"]))
    where = f"'{prefix}gcc'" if prefix else "an m68k gcc (" + ", ".join(x + "gcc" for x in M68K_PREFIXES[:2]) + ", ...)"
    raise ToolMissing(f"{where} not found. Install: " + HINTS["m68k"][_system()])


def doctor(m68k_prefix: str | None = None) -> tuple[str, bool]:
    """Human-readable report of the tools found; True when both targets can build."""
    import sys
    lines = [f"Python   {platform.python_version()} on {platform.system()} {platform.machine()}"]
    ok = True
    for label, finder in (("C64", find_cl65), ("Amiga", lambda: find_m68k_gcc(m68k_prefix))):
        try:
            tool = finder()
            lines.append(f"{label:9} OK  {tool.path}  ({tool.version})")
        except ToolMissing as exc:
            ok = False
            lines.append(f"{label:9} --  {exc}")
    for mod in ("pycparser", "pcpp", "elftools"):
        try:
            __import__(mod)
            lines.append(f"{mod:9} OK")
        except ImportError:
            ok = False
            lines.append(f"{mod:9} --  pip install {'pyelftools' if mod == 'elftools' else mod}")
    if sys.version_info < (3, 9):
        ok = False
        lines.append("Python 3.9 or newer is required")
    return "\n".join(lines), ok
