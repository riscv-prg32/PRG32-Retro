#!/usr/bin/env python3
"""Boot a PRG32-retro build in an emulator and save a screenshot.

    python3 tools/screenshot.py game-c64.prg  shot.png --roms ROMDIR [--cycles N]
    python3 tools/screenshot.py game-amiga.adf shot.png --roms ROMDIR [--seconds S] [--model A500]
    ... [--video ntsc]       (both machines; PAL is the default)

C64: VICE (x64sc) saves the screenshot itself (-exitscreenshot), on any
system. A .d64 is booted from the disk (LOAD"*",8,1) through VICE's IEC
device emulation, which needs no 1541 ROM. ROMDIR holds kernal, basic and chargen images; the file names of the
free Open ROMs (kernal_generic.rom, ...) and of VICE's own (kernal, basic,
chargen) are both recognised. Without ROMDIR VICE uses its installed ROMs.

Amiga: FS-UAE runs for S seconds, then the screen is captured with Pillow.
ROMDIR holds a Kickstart image (any *.rom, or the AROS replacement files
aros-amiga-m68k-rom.bin and -ext.bin). On Linux without a display both
emulators run inside Xvfb when it is installed.

A development aid: the build itself does not need it.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path


def _first(directory: Path, names):
    for n in names:
        p = directory / n
        if p.exists():
            return p
    return None


@contextmanager
def _display():
    """Yield an X display name to use, starting Xvfb when needed (Linux only)."""
    if sys.platform.startswith("linux") and not os.environ.get("DISPLAY") and shutil.which("Xvfb"):
        r, w = os.pipe()
        proc = subprocess.Popen(["Xvfb", "-displayfd", str(w), "-screen", "0", "1024x768x24"],
                                pass_fds=(w,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        os.close(w)
        number = b""
        while not number.endswith(b"\n"):
            chunk = os.read(r, 16)
            if not chunk:
                break
            number += chunk
        os.close(r)
        try:
            yield ":" + number.decode().strip()
        finally:
            proc.terminate()
            proc.wait()
    else:
        yield os.environ.get("DISPLAY")


def shot_c64(prg: Path, out: Path, roms: Path | None, cycles: int, video: str = "pal") -> bool:
    vice = shutil.which("x64sc") or shutil.which("x64sc.exe")
    if not vice:
        sys.exit("x64sc (VICE) not found")
    cmd = [vice, "-default", "-warp", "-sounddev", "dummy", "-autostartprgmode", "1",
           "-autostart", str(prg), "-limitcycles", str(cycles), "-exitscreenshot", str(out)]
    cmd[2:2] = ["-ntsc" if video == "ntsc" else "-pal"]
    if prg.suffix.lower() == ".crt":
        # An EasyFlash cartridge: attached, not autostarted; the reset vector
        # in its bank 0 boots it (prg32retro/c64_cart.py).
        cmd = [vice, "-default", "-warp", "-sounddev", "dummy", "-cartcrt", str(prg),
               "-limitcycles", str(cycles), "-exitscreenshot", str(out)]
        cmd[2:2] = ["-ntsc" if video == "ntsc" else "-pal"]
    if prg.suffix.lower() == ".d64":
        # Boot from the disk image with LOAD"*",8,1 (brief 6.15). VICE's IEC-level
        # device emulation needs neither the 1541 DOS ROM nor KERNAL traps, so
        # the free Open ROMs boot it as well as the original KERNAL does.
        cmd[2:2] = ["+drive8truedrive", "+virtualdev8", "-iecdevice8"]
    if roms:
        for opt, names in (("-kernal", ["kernal_generic.rom", "kernal", "kernal.rom"]),
                           ("-basic", ["basic_generic.rom", "basic", "basic.rom"]),
                           ("-chargen", ["chargen_openroms.rom", "chargen", "chargen.rom"])):
            f = _first(roms, names)
            if f:
                cmd[2:2] = [opt, str(f)]   # after -default, which would reset them
    if out.exists():
        out.unlink()
    with _display() as disp:
        env = dict(os.environ)
        if disp:
            env["DISPLAY"] = disp
        subprocess.run(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                       timeout=600)
    return out.exists()


def shot_amiga(adf: Path, out: Path, roms: Path | None, seconds: float, model: str,
               video: str = "pal", uae_options: list[str] | None = None) -> bool:
    try:
        from PIL import ImageGrab
    except ImportError:
        sys.exit("the Amiga screenshot needs Pillow: pip install pillow")
    uae = shutil.which("fs-uae")
    if not uae:
        sys.exit("fs-uae not found")
    with tempfile.TemporaryDirectory() as home:
        cmd = [uae, f"--amiga_model={model}", f"--floppy_drive_0={adf.resolve()}",
               "--floppy_drive_speed=0", "--audio_driver=null", "--fullscreen=0",
               "--window_width=1024", "--window_height=768", f"--base_dir={home}",
               f"--ntsc_mode={1 if video == 'ntsc' else 0}", *(uae_options or [])]
        if roms:
            aros = roms / "aros-amiga-m68k-rom.bin"
            if aros.exists():
                cmd += [f"--kickstart_file={aros}",
                        f"--kickstart_ext_file={roms / 'aros-amiga-m68k-ext.bin'}"]
            else:
                kick = next(iter(sorted(roms.glob("*.rom"))), None)
                if kick:
                    cmd.append(f"--kickstart_file={kick}")
        with _display() as disp:
            env = dict(os.environ, HOME=home)
            if disp:
                env["DISPLAY"] = disp
            proc = subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL)
            try:
                time.sleep(seconds)
                image = ImageGrab.grab(xdisplay=disp) if disp and sys.platform.startswith("linux") \
                    else ImageGrab.grab()
                image.save(out)
            finally:
                proc.terminate()
                try:
                    proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    proc.kill()
    return out.exists()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image", help=".prg/.d64/.crt for the C64, .adf for the Amiga")
    ap.add_argument("out", help="PNG file to write")
    ap.add_argument("--roms", help="folder with system ROM images")
    ap.add_argument("--cycles", type=int, default=15_000_000, help="C64: cycles to run (default 15M)")
    ap.add_argument("--seconds", type=float, default=25, help="Amiga: seconds to run (default 25)")
    ap.add_argument("--model", default="A500", help="Amiga: FS-UAE model (default A500)")
    ap.add_argument("--uae", action="append", default=[], metavar="OPTION",
                    help="Amiga: extra FS-UAE option, e.g. --uae=--fast_memory=2048 (repeatable)")
    ap.add_argument("--video", choices=["pal", "ntsc"], default="pal", help="video standard (brief 6.9)")
    a = ap.parse_args()
    image, out = Path(a.image), Path(a.out).resolve()
    roms = Path(a.roms) if a.roms else None
    if image.suffix.lower() == ".adf":
        ok = shot_amiga(image, out, roms, a.seconds, a.model, a.video, a.uae)
    else:
        ok = shot_c64(image, out, roms, a.cycles, a.video)
    print(out if ok else "no screenshot was saved")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
