"""Build a PRG32 project into a Commodore 64 program (.prg) and disk (.d64)."""
from __future__ import annotations

import re
import subprocess
from pathlib import Path

from . import c89, d64, runtime_build as rb, toolchain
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


def _compile(cl65: str, flags: list, obj: Path, src: Path, work: Path) -> None:
    """cl65 -c, through an assembly file of our own: cl65 would write its
    intermediate .s beside the source, and the runtime's sources are shared
    by builds that run at the same time (tools/build_corpus.py --jobs)."""
    if src.suffix == ".c":
        asm = obj.with_suffix(".s")
        _run([cl65, *flags, "-S", "-o", str(asm), str(src)], cwd=work)
        src = asm
    _run([cl65, *flags, "-c", "-o", str(obj), str(src)], cwd=work)


def build(project: Project, work: Path, dist: Path, int_bits: int = 32,
          audio_block: bytes | None = None, buzzer_blocking: bool = True,
          cart: str | None = None) -> list[Path]:
    """Build a .prg and .d64, or with cart="easyflash" an EasyFlash .crt
    whose code runs from flash (c64_cart.py)."""
    if cart == "easyflash":
        return build_easyflash(project, work, dist, int_bits, audio_block, buzzer_blocking)
    if cart:
        raise BuildError(f"unknown cartridge type {cart!r}")
    try:
        cl65 = toolchain.find_cl65().path
    except toolchain.ToolMissing as exc:
        raise BuildError(str(exc)) from exc
    ar65 = str(Path(cl65).with_name("ar65" + Path(cl65).suffix))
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
    common = ["-t", "c64", "-Oirs", "-I", str(inc), "-I", str(RUNTIME / "common")]
    objs = []
    # Cartridge code: normal (reentrant) locals.
    for c in game_c:
        obj = c.with_suffix(".o")
        _compile(cl65, common, obj, c, work)
        objs.append(obj)
    # Runtime: static locals (-Cl) are much faster on the 6502. The core is
    # linked whole; the optional modules go into a library, so the linker
    # takes only those the cartridge calls.
    config = rb.write_build_config(work, audio_block, buzzer_blocking)
    core = [RUNTIME / "common" / "prg32_common.c", RUNTIME / "common" / "font8.c",
            RUNTIME / "c64" / "c64.c", RUNTIME / "c64" / "c64_tables.c",
            RUNTIME / "c64" / "c64_irq.s", RUNTIME / "c64" / "c64_draw.s", config]
    optional = [m for m in rb.common_sources() if m.name not in ("prg32_common.c", "font8.c")]
    optional.append(RUNTIME / "c64" / "c64_store.c")
    flags = ["-Cl", *rb.entry_defines(project.entry_prefix)]
    for i, src in enumerate(core):
        obj = work / f"rt{i}_{src.stem}.o"
        _compile(cl65, [*common, *(flags if src.suffix == ".c" else [])], obj, src, work)
        objs.append(obj)
    lib_objs = []
    for src in optional:
        obj = work / f"lib_{src.stem}.o"
        _compile(cl65, [*common, *flags], obj, src, work)
        lib_objs.append(obj)
    lib = work / "prg32rt.lib"
    if lib.exists():
        lib.unlink()
    _run([ar65, "a", str(lib), *map(str, lib_objs)], cwd=work)
    objs.append(lib)
    try:
        _run([cl65, "-t", "c64", "-C", str(RUNTIME / "c64" / "c64.cfg"), "-m", str(mapfile), "-Ln", str(work / "c64.lbl"),
              "-o", str(prg), *map(str, objs)], cwd=work)
    except BuildError as exc:
        msg = str(exc)
        if "overflow" in msg.lower() or "exceeds" in msg.lower():
            msg += f"\nThe program does not fit below ${HIMEM:04X} (about 30 KB for code and data)."
        raise BuildError(msg) from exc
    try:
        check_fit(mapfile)
    except BuildError:
        prg.unlink(missing_ok=True)   # a program that overruns the stack is no artefact
        raise
    disk = dist / f"{project.name}-c64.d64"
    disk_name = re.sub(r"[^A-Z0-9 ]", " ", project.name.upper())[:16].strip() or "PRG32"
    file_name = re.sub(r"[^A-Z0-9 ]", " ", project.name.upper())[:16].strip() or "GAME"
    d64.write_d64(disk, disk_name, [(file_name, prg.read_bytes())])
    return [prg, disk]


def _c89_sources(project: Project, work: Path, int_bits: int) -> list[Path]:
    inc = RUNTIME / "include"
    out = []
    for src in project.sources:
        try:
            text = c89.to_c89(src, [inc, src.parent], work, widen_int=(int_bits == 32))
        except c89.Unsupported as exc:
            raise BuildError(str(exc)) from exc
        dst = work / f"game_{src.stem}.c"
        dst.write_text(text, encoding="utf-8")
        out.append(dst)
    return out


def build_easyflash(project: Project, work: Path, dist: Path, int_bits: int = 32,
                    audio_block: bytes | None = None, buzzer_blocking: bool = True) -> list[Path]:
    from . import c64_cart as cc
    try:
        cl65 = toolchain.find_cl65().path
    except toolchain.ToolMissing as exc:
        raise BuildError(str(exc)) from exc
    tool = Path(cl65)
    ar65 = str(tool.with_name("ar65" + tool.suffix))
    od65 = str(tool.with_name("od65" + tool.suffix))
    work.mkdir(parents=True, exist_ok=True)
    dist.mkdir(parents=True, exist_ok=True)
    inc = RUNTIME / "include"
    common = ["-t", "c64", "-Oirs", "-I", str(inc), "-I", str(RUNTIME / "common")]
    flags = ["-Cl", *rb.entry_defines(project.entry_prefix)]
    config_c = rb.write_build_config(work, audio_block, buzzer_blocking)
    # Banked: the cartridge's C, prg32_common.c and the optional modules
    # (role: "game", "core" or "lib"); in RAM: the drawing core and c64_store.c.
    banked = [(c, [], "game") for c in _c89_sources(project, work, int_bits)]
    banked.append((RUNTIME / "common" / "prg32_common.c", flags, "core"))
    banked += [(m, flags, "lib") for m in rb.common_sources()
               if m.name not in ("prg32_common.c", "font8.c")]
    ram_core = [RUNTIME / "common" / "font8.c", RUNTIME / "c64" / "c64.c",
                RUNTIME / "c64" / "c64_tables.c", RUNTIME / "c64" / "c64_irq.s",
                RUNTIME / "c64" / "c64_draw.s", RUNTIME / "c64" / "c64_cart.s", config_c]
    asm = []
    for i, (src, fl, role) in enumerate(banked):
        s = work / f"bk{i}_{src.stem}.s"
        _run([cl65, *common, *fl, "-S", "-o", str(s), str(src)], cwd=work)
        asm.append((s, s.read_text(encoding="utf-8"), role))
    names = {p for _, text, _ in asm for p in cc.procs(text)}
    objs, lib_objs, sizes, offs = [], [], {}, set()
    for i, (s, text, role) in enumerate(asm):
        out, segs, used = cc.bank_module(text, str(i), names)
        offs |= used
        s.write_text(out, encoding="utf-8")
        obj = s.with_suffix(".o")
        _run([cl65, "-t", "c64", "-c", "-o", str(obj), str(s)], cwd=work)
        sizes.update({k: v for k, v in cc.segment_sizes(od65, obj).items() if k in segs})
        (lib_objs if role == "lib" else objs).append(obj)
    for i, src in enumerate(ram_core):
        obj = work / f"rt{i}_{src.stem}.o"
        _compile(cl65, [*common, *(flags if src.suffix == ".c" else [])], obj, src, work)
        objs.append(obj)
    store = work / "lib_c64_store.o"
    _compile(cl65, [*common, *flags], store, RUNTIME / "c64" / "c64_store.c", work)
    lib_objs.append(store)
    for name in sorted(offs):
        s = work / f"off{name}.s"
        s.write_text(cc.off_stub(name), encoding="utf-8")
        _run([cl65, "-t", "c64", "-c", "-o", str(s.with_suffix(".o")), str(s)], cwd=work)
        lib_objs.append(s.with_suffix(".o"))
    lib = work / "prg32rt.lib"
    lib.unlink(missing_ok=True)
    _run([ar65, "a", str(lib), *map(str, lib_objs)], cwd=work)
    try:
        where = cc.pack(sizes)
    except cc.CartError as exc:
        raise BuildError(str(exc)) from exc
    cfg = work / "c64_easyflash.cfg"
    cfg.write_text(cc.config((RUNTIME / "c64" / "c64.cfg").read_text(encoding="utf-8"), where, work),
                   encoding="utf-8")
    image = work / f"{project.name}-ram.prg"
    mapfile = work / "c64.map"
    try:
        _run([cl65, "-t", "c64", "-C", str(cfg), "-m", str(mapfile), "-Ln", str(work / "c64.lbl"),
              "-o", str(image), *map(str, objs), str(lib)], cwd=work)
    except BuildError as exc:
        msg = str(exc)
        if "overflow" in msg.lower():
            msg += "\nEven with its code in flash, the data and the drawing core do not fit below $7800."
        raise BuildError(msg) from exc
    check_fit(mapfile)
    prg = image.read_bytes()
    banks = {b: (work / f"bank{b}.bin").read_bytes() for b in sorted(set(where.values()))}
    try:
        lo, hi = cc.boot(cl65, RUNTIME, work, len(prg) - 2, cc.sys_address(prg))
        crt = dist / f"{project.name}-c64.crt"
        cc.write_crt(crt, project.name, lo, hi, prg, banks)
    except cc.CartError as exc:
        raise BuildError(str(exc)) from exc
    return [crt]


STACK = 0x0800      # __STACKSIZE__ in c64.cfg
HIBSS_LIMITS = {"HIBSS": (0x8400, 0xA000), "HIBSS2": (0xC400, 0xD000)}


def segments(mapfile: Path) -> dict:
    text = mapfile.read_text(encoding="utf-8", errors="replace")
    part = text.split("Segment list:", 1)[-1].split("Exports list", 1)[0]
    return {m[0]: (int(m[1], 16), int(m[2], 16), int(m[3], 16))
            for m in re.findall(r"^(\w+)\s+([0-9A-F]{6})\s+([0-9A-F]{6})\s+([0-9A-F]{6})", part, re.M)}


def check_fit(mapfile: Path) -> None:
    """ld65 misses an overflow of the BSS area when its computed size is negative
    (BSS starting above HIMEM - stack): check the final addresses ourselves."""
    seg = segments(mapfile)
    end = max((e + 1 for name, (s, e, size) in seg.items()
               if size and name not in HIBSS_LIMITS and name != "ZEROPAGE"
               and not re.fullmatch(r"B\d+_\d+", name)), default=0)   # EasyFlash banks
    if end > HIMEM - STACK:
        raise BuildError(f"the program needs RAM up to ${end:04X}, but code, data and BSS must end below "
                         f"${HIMEM - STACK:04X} (the 2 KB C stack sits under ${HIMEM:04X}): "
                         f"{end - (HIMEM - STACK)} bytes too many")
    for name, (lo, hi) in HIBSS_LIMITS.items():
        if name in seg and seg[name][2] and seg[name][1] + 1 > hi:
            raise BuildError(f"{name} ends at ${seg[name][1] + 1:04X}, past ${hi:04X}")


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
