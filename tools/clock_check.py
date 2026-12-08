#!/usr/bin/env python3
"""Check the C64 clock on PAL and NTSC in VICE (brief 6.9).

    python3 tools/clock_check.py clock-c64.prg --roms ROMDIR [--video pal|ntsc]

The probe (tests/carts/clock) draws prg32_ticks_ms()/10 and the raster
interrupt count as bars. The tool takes two VICE screenshots SPAN cycles
apart; VICE is cycle exact, so every run gives the same numbers. Two checks:

  * milliseconds per interrupt, from values read at the same instant:
    20 on PAL, 16.67 on NTSC (steps 17, 17, 16) within 1 %;
  * between interrupts the clock follows the raster (1 ms steps, A8): the
    largest ticks % 20 the probe saw must be at least 10;
  * interrupts per frame: the count must advance by SPAN / cycles-per-frame
    (19656 PAL, 17095 NTSC) within 3 %. The probe redraws slowly, so a
    screenshot shows a value up to a few frames old; the span is long enough
    for that not to matter.
"""
from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

FRAME_CYCLES = {"pal": 63 * 312, "ntsc": 65 * 263}
MS_PER_FRAME = {"pal": 20.0, "ntsc": 50 / 3}
HERE = Path(__file__).resolve().parent


def decode(png: Path) -> list[int]:
    """The values of the bar rows, top to bottom."""
    from PIL import Image
    img = Image.open(png).convert("L")
    w, h = img.size
    values, y = [], 0
    while y < h:
        lit = [img.getpixel((x, y)) > 128 for x in range(w)]
        if any(lit):
            runs, x = [], 0
            while x < w:
                if lit[x]:
                    s = x
                    while x < w and lit[x]:
                        x += 1
                    runs.append((s + x - 1) / 2)
                x += 1
            left, step = runs[0], (runs[-1] - runs[0]) / 17
            v = 0
            for i in range(1, 17):
                v = v << 1 | any(abs(r - (left + i * step)) < step / 3 for r in runs)
            values.append(v)
            while y < h and any(img.getpixel((x, y)) > 128 for x in range(0, w, 2)):
                y += 1
        y += 1
    return values


def shot(prg, out, roms, cycles, video):
    cmd = [sys.executable, str(HERE / "screenshot.py"), str(prg), str(out), "--cycles", str(cycles),
           "--video", video]
    if roms:
        cmd += ["--roms", str(roms)]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)


def check(prg, roms, video, start=10_000_000, span=20_000_000) -> tuple[bool, str]:
    with tempfile.TemporaryDirectory() as tmp:
        a, b = Path(tmp) / "a.png", Path(tmp) / "b.png"
        shot(prg, a, roms, start, video)
        shot(prg, b, roms, start + span, video)
        first, last = decode(a), decode(b)
        (ms0, fr0), (ms1, fr1) = first[:2], last[:2]
        finest = last[2] if len(last) > 2 else 0
    dms, dfr = (ms1 - ms0) * 10, fr1 - fr0
    per = dms / dfr
    want_fr = span / FRAME_CYCLES[video]
    ok_ms = abs(per / MS_PER_FRAME[video] - 1) <= 0.01
    ok_fr = abs(dfr / want_fr - 1) <= 0.03
    ok_fine = finest >= 10      # values between the 20 ms steps occur (A8)
    text = (f"{video}: {per:.2f} ms per interrupt (want {MS_PER_FRAME[video]:.2f}) "
            f"{'OK' if ok_ms else 'WRONG'}; {dfr} interrupts in {want_fr:.0f} frames "
            f"{'OK' if ok_fr else 'WRONG'}; largest ticks % 20 seen {finest} "
            f"{'OK' if ok_fine else 'WRONG'}")
    return ok_ms and ok_fr and ok_fine, text


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("prg")
    ap.add_argument("--roms")
    ap.add_argument("--video", choices=list(FRAME_CYCLES), nargs="+", default=["pal", "ntsc"])
    a = ap.parse_args()
    ok = True
    for v in a.video:
        good, text = check(a.prg, a.roms, v)
        print(text)
        ok &= good
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
