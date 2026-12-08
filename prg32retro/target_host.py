"""Build a PRG32 project for the host reference target: the shared runtime on
the build machine itself, with a simulated clock, an input trace and frame,
audio and debug logs. It is the oracle the C64 and Amiga builds are compared
with (docs/evaluation.md)."""
from __future__ import annotations

import os
import shlex
import shutil
import subprocess
from pathlib import Path

from . import runtime_build as rb
from .project import Project

# As on the RISC-V console: char is unsigned, signed overflow wraps.
CFLAGS = ["-std=gnu99", "-O1", "-funsigned-char", "-fwrapv", "-fno-strict-aliasing",
          "-w"]


class BuildError(Exception):
    pass


def find_cc() -> str:
    for cand in (os.environ.get("CC"), "cc", "gcc", "clang"):
        if cand and shutil.which(cand):
            return cand
    raise BuildError("no host C compiler found (set CC)")


def build(project: Project, work: Path, dist: Path, audio_block: bytes | None = None,
          buzzer_blocking: bool = True, extra_sources=(), defines=()) -> list[Path]:
    cc = find_cc()
    work.mkdir(parents=True, exist_ok=True)
    dist.mkdir(parents=True, exist_ok=True)
    config = rb.write_build_config(work, audio_block, buzzer_blocking)
    exe = dist / (f"{project.name}-host" + (".exe" if os.name == "nt" else ""))
    inc = ["-I", str(rb.INCLUDE), "-I", str(rb.COMMON)]
    for s in project.sources:
        inc += ["-I", str(s.parent)]
    extra = shlex.split(os.environ.get("PRG32_HOST_CFLAGS", ""))   # e.g. -g -fsanitize=address
    cmd = [cc, *CFLAGS, *extra, *inc, *rb.entry_defines(project.entry_prefix), *defines,
           *map(str, project.sources), *map(str, extra_sources),
           *map(str, rb.common_sources()), str(rb.RUNTIME / "host" / "host.c"), str(config),
           "-o", str(exe)]
    out = subprocess.run(cmd, capture_output=True, text=True)
    if out.returncode != 0:
        raise BuildError(f"{cc} failed:\n{out.stderr or out.stdout}")
    return [exe]


def run(exe: Path, out_dir: Path, frames: int = 300, input_trace: Path | None = None,
        dump: str = "", timeout: float = 120.0) -> subprocess.CompletedProcess:
    env = dict(os.environ)
    env.update(PRG32_HOST_OUT=str(out_dir), PRG32_HOST_FRAMES=str(frames),
               PRG32_HOST_DUMP=dump, PRG32_HOST_INPUT=str(input_trace) if input_trace else "")
    out_dir.mkdir(parents=True, exist_ok=True)
    return subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=timeout)


def memory_summary(work: Path) -> str:
    return ""
