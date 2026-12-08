#!/usr/bin/env python3
"""Frame rate of every corpus project on the C64 and the Amiga (brief 4.3, 5.3).

    python3 tools/fps.py --out artifacts/fps [--corpus DIR] [--target c64 amiga]
                         [--project NAME ...] [--amiga-seconds S]

The game's own frame counter (rt_frame_count, one per frame shown) and the
runtime clock are read at the same instant, twice, and the rate is frames
over emulated time between the two readings, so the emulator's speed does
not matter and the game runs unmodified:

  * C64: VICE at warp speed; the tool pauses it through the remote monitor
    and reads both counters from RAM (addresses from the link's label file).
  * Amiga: FS-UAE (A500, OCS, AROS ROM); the build defines PRG32_FPS_PROBE
    and the runtime writes "@fps frames ms" to the serial port every two
    seconds (about 15 ms each time), which FS-UAE writes to a file.

No input is given: a game measures its attract or first-level screen.

Writes OUT/fps.json and OUT/fps.md (the table in docs/evaluation.md).
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))

import build_corpus  # noqa: E402


# ---- C64: the runtime's own counters, read through VICE's remote monitor ----

def _labels(lbl: Path) -> dict:
    out = {}
    for line in lbl.read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[0] == "al":
            out[parts[2].lstrip(".")] = int(parts[1], 16)
    return out


def _monitor(port: int, cmds: list[str], timeout=60.0) -> str:
    """Connect (which pauses the machine), run commands, resume."""
    import socket
    import time
    deadline = time.time() + timeout
    while True:
        try:
            sock = socket.create_connection(("127.0.0.1", port), timeout=5)
            break
        except OSError:
            if time.time() > deadline:
                raise
            time.sleep(0.2)
    text = b""
    with sock:
        for c in cmds + ["x"]:
            sock.sendall((c + "\n").encode())
            time.sleep(0.2)
            sock.settimeout(1.0)
            try:
                while True:
                    chunk = sock.recv(65536)
                    if not chunk:
                        break
                    text += chunk
                    if len(chunk) < 65536:
                        break
            except OSError:
                pass
    return text.decode(errors="replace")


def _read_u32(port: int, addr: int) -> int:
    import re
    out = _monitor(port, [f"m {addr:04x} {addr + 3:04x}"])
    m = re.search(r">C:%04x\s+((?:[0-9a-f]{2}\s+){4})" % addr, out, re.I)
    if not m:
        raise RuntimeError(f"monitor gave no bytes for ${addr:04X}: {out[-200:]!r}")
    b = [int(x, 16) for x in m.group(1).split()]
    return b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24


def c64_counters(prg: Path, labels: dict, roms: Path, first_ms=5000, span_ms=30000, port=6510):
    """(frames, ms) between two pauses span_ms apart in emulated time; warp speed."""
    import shutil
    import time
    sys.path.insert(0, str(HERE))
    import screenshot
    vice = shutil.which("x64sc")
    cmd = [vice, "-default", "-warp", "-sounddev", "dummy", "-remotemonitor",
           "-remotemonitoraddress", f"127.0.0.1:{port}"]
    cmd += (["-cartcrt", str(prg)] if prg.suffix == ".crt"           # EasyFlash: boots itself
            else ["-autostartprgmode", "1", "-autostart", str(prg)])
    for opt, names in (("-kernal", ["kernal_generic.rom", "kernal"]), ("-basic", ["basic_generic.rom", "basic"]),
                       ("-chargen", ["chargen_openroms.rom", "chargen"])):
        f = screenshot._first(roms, names)
        if f:
            cmd[2:2] = [opt, str(f)]
    fr_addr, ms_addr = labels["_rt_frame_count"], labels["_rt_ms"]
    with screenshot._display() as disp:
        env = dict(os.environ)
        if disp:
            env["DISPLAY"] = disp
        proc = subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            samples = []
            # Until the program is loaded, the addresses hold the power-on RAM
            # pattern: take a sample only when both counters are plausible and
            # the clock has advanced since the previous reading.
            prev = None
            for target in (first_ms, first_ms + span_ms):
                deadline = time.time() + 300
                while True:
                    fr, ms = _read_u32(port, fr_addr), _read_u32(port, ms_addr)
                    sane = ms < 3_600_000 and fr < 200_000
                    if sane and prev is not None and prev[1] < ms and ms >= target:
                        samples.append((fr, ms))
                        prev = (fr, ms)
                        break
                    prev = (fr, ms) if sane else None
                    if time.time() > deadline:
                        raise RuntimeError("the C64 clock did not advance")
                    time.sleep(0.5)
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
    (f0, m0), (f1, m1) = samples
    return f1 - f0, m1 - m0


def build(path: Path, extra: list[str], target: str, out: Path, probe=True,
          work: Path | None = None) -> Path | None:
    env = dict(os.environ)
    if probe:
        env["PRG32_RETRO_FPS_PROBE"] = "1"
    cmd = [sys.executable, "-m", "prg32retro", "build", str(path), *extra, "--target", target,
           "--out", str(out)] + (["--keep-work", str(work)] if work else [])
    run = subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True, text=True)
    suffixes = ["-c64.prg", "-c64.crt"] if target == "c64" else ["-amiga.adf"]
    files = sorted(f for suffix in suffixes for f in out.glob(f"*{suffix}"))
    return files[0] if run.returncode == 0 and files else None


# ---- Amiga: "@fps frames ms" lines from the probe on the serial port ----

def amiga_counters(adf: Path, roms: Path, seconds: float, model="A500", first_ms=5000):
    import shutil
    import time
    sys.path.insert(0, str(HERE))
    import screenshot
    uae = shutil.which("fs-uae")
    with tempfile.TemporaryDirectory() as home:
        serial = Path(home) / "serial.txt"
        serial.touch()
        cmd = [uae, f"--amiga_model={model}", f"--floppy_drive_0={adf.resolve()}",
               "--floppy_drive_speed=0", "--audio_driver=null", f"--base_dir={home}",
               f"--serial_port={serial}"]
        aros = roms / "aros-amiga-m68k-rom.bin"
        if aros.exists():
            cmd += [f"--kickstart_file={aros}", f"--kickstart_ext_file={roms / 'aros-amiga-m68k-ext.bin'}"]
        else:
            kick = next(iter(sorted(roms.glob("*.rom"))), None)
            if kick:
                cmd.append(f"--kickstart_file={kick}")
        with screenshot._display() as disp:
            env = dict(os.environ, HOME=home)
            if disp:
                env["DISPLAY"] = disp
            proc = subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                time.sleep(seconds)
            finally:
                proc.terminate()
                try:
                    proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    proc.kill()
        lines = serial.read_text(encoding="latin-1").splitlines()
    samples = []
    for line in lines:
        parts = line.split()
        if len(parts) == 3 and parts[0] == "@fps" and parts[1].isdigit() and parts[2].isdigit():
            samples.append((int(parts[1]), int(parts[2])))
    samples = [x for x in samples if x[1] >= first_ms] or samples
    if len(samples) < 2:
        return None
    (f0, m0), (f1, m1) = samples[0], samples[-1]
    return f1 - f0, m1 - m0


def measure(name, path, extra, target, args) -> dict:
    if target == "c64":
        with tempfile.TemporaryDirectory() as tmp:
            image = build(path, extra + ["--name", name], target, Path(tmp) / "out", probe=False,
                          work=Path(tmp) / "w")
            if image is None:
                return {"project": name, "target": target, "status": "not built"}
            frames, ms = c64_counters(image, _labels(Path(tmp) / "w" / "c64" / "c64.lbl"),
                                      Path(args.roms) / "c64")
        return {"project": name, "target": target, "status": "ok", "frames": frames,
                "seconds": ms / 1000, "fps": round(frames * 1000 / ms, 1)}
    with tempfile.TemporaryDirectory() as tmp:
        image = build(path, extra + ["--name", name], target, Path(tmp))
        if image is None:
            return {"project": name, "target": target, "status": "not built"}
        got = amiga_counters(image, Path(args.roms) / "amiga", args.amiga_seconds)
    if got is None:
        return {"project": name, "target": target, "status": "no probe output"}
    frames, ms = got
    return {"project": name, "target": target, "status": "ok", "frames": frames,
            "seconds": ms / 1000, "fps": round(frames * 1000 / ms, 1)}


def table(results) -> str:
    names = sorted({r["project"] for r in results})
    targets = sorted({r["target"] for r in results})
    by = {(r["project"], r["target"]): r for r in results}
    lines = ["| project | " + " | ".join(f"{t} fps" for t in targets) + " |",
             "|---|" + "---:|" * len(targets)]
    for n in names:
        cells = []
        for t in targets:
            r = by.get((n, t))
            cells.append("" if r is None else (f"{r['fps']:.1f}" if r["status"] == "ok" else r["status"]))
        lines.append(f"| {n} | " + " | ".join(cells) + " |")
    return "\n".join(lines) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", required=True)
    ap.add_argument("--corpus", default=os.environ.get("PRG32_CORPUS"))
    ap.add_argument("--roms", default=os.environ.get("PRG32_OPEN_ROMS", "/opt/roms"),
                    help="folder with c64/ and amiga/ ROM folders (default: the free ROMs in the image)")
    ap.add_argument("--target", nargs="+", default=["c64", "amiga"])
    ap.add_argument("--project", nargs="*")
    ap.add_argument("--amiga-seconds", type=float, default=40)
    args = ap.parse_args()
    if not args.corpus:
        ap.error("no corpus: pass --corpus or set PRG32_CORPUS")
    Path(args.out).mkdir(parents=True, exist_ok=True)
    results = []
    for name, path, extra in build_corpus.projects(Path(args.corpus)):
        if args.project and name not in args.project:
            continue
        for t in args.target:
            r = measure(name, path, extra, t, args)
            print(f"{name:16} {t:6} " + (f"{r['fps']:5.1f} fps ({r['frames']} frames in {r['seconds']:.1f} s)"
                                         if r["status"] == "ok" else r["status"]), flush=True)
            results.append(r)
    (Path(args.out) / "fps.json").write_text(json.dumps(results, indent=1) + "\n", encoding="utf-8")
    (Path(args.out) / "fps.md").write_text(table(results), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
