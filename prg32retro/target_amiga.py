"""Build a PRG32 project into an Amiga program: a bootable trackloader disk
(.adf) and an AmigaDOS executable for hard-disk or CLI use.

The C sources are compiled with any m68k ELF gcc (m68k-elf-, m68k-linux-gnu-, ...) for the 68000 (int is
32 bits, as on RISC-V), linked at address 0 with --emit-relocs, and the
absolute 32-bit relocations are turned into a HUNK_RELOC32 table or the
bootblock's own table. Code, data and bss load into any memory (fast RAM when
present); the runtime allocates the chip RAM the custom chips read (CHIP_BYTES).
"""
from __future__ import annotations

import struct
import subprocess
from pathlib import Path

from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection

from . import runtime_build as rb, toolchain
from .project import Project

RUNTIME = Path(__file__).resolve().parent / "runtime"
ADF_SIZE = 80 * 2 * 11 * 512
# two 5-plane 320x200 screens, copper list, Paula waveforms and sample pool
# (keep in step with rt_chip_bytes in runtime/amiga/amiga.c)
CHIP_BYTES = 2 * 40000 + 8 + 128 + 256 + 8 + 32768
# What a 512 KB chip-only machine (A500/A1000/A2000 without expansion) has
# free after Kickstart 1.3 boots from floppy: about 430 KB; leave a margin.
FREE_512K = 400 * 1024


def fits_512k(image: int, bss: int) -> bool:
    """Whether the program and its chip buffers fit a 512 KB chip-only machine."""
    return image + bss + CHIP_BYTES <= FREE_512K

R_68K_NONE, R_68K_32 = 0, 1
R_68K_PC = {4, 5, 6}    # PC-relative: position independent already


class BuildError(Exception):
    pass


def _run(cmd, cwd=None):
    out = subprocess.run([str(c) for c in cmd], cwd=cwd, capture_output=True, text=True)
    if out.returncode != 0:
        raise BuildError(f"{Path(str(cmd[0])).name} failed:\n{out.stderr or out.stdout}")
    return out


# -funsigned-char and -fwrapv: char and overflow behave as on the RISC-V
# console (finding A2); sections let the linker drop unused runtime modules.
# -fno-store-merging: gcc 13's store merging joins adjacent byte stores into
# a word store at an odd address even with -m68000 -mstrict-align
# (p->b = 0; p->c = 0; on a struct of chars gives clr.w 1(a0)). The 68020
# allows that; the 68000 raises an address error, which stopped Galleria2007,
# Drumfight and four other corpus games on an A500. -mstrict-align keeps the
# rest of the code generator (block moves) to aligned accesses.
CFLAGS = ["-m68000", "-mstrict-align", "-fno-store-merging", "-O2", "-std=gnu99", "-ffreestanding", "-fno-pic", "-fno-pie",
          "-fomit-frame-pointer", "-fno-asynchronous-unwind-tables", "-fno-exceptions",
          "-msoft-float", "-funsigned-char", "-fwrapv", "-ffunction-sections",
          "-fdata-sections", "-Wall", "-Wno-unused-function"]


def _gcc(m68k_prefix: str | None) -> str:
    try:
        return toolchain.find_m68k_gcc(m68k_prefix).path
    except toolchain.ToolMissing as exc:
        raise BuildError(str(exc)) from exc


def _assemble(gcc: str, src: Path, obj: Path, defsyms=()):
    cmd = [gcc, "-m68000", "-c", "-x", "assembler", src, "-o", obj]
    for name, value in defsyms:
        cmd.insert(1, f"-Wa,--defsym,{name}={value}")
    _run(cmd)


def compile_and_link(project: Project, work: Path, m68k_prefix: str | None = None,
                     audio_block: bytes | None = None, buzzer_blocking: bool = True) -> Path:
    gcc = _gcc(m68k_prefix)
    work.mkdir(parents=True, exist_ok=True)
    defs = rb.entry_defines(project.entry_prefix)
    inc = ["-I", RUNTIME / "amiga" / "include", "-I", RUNTIME / "include", "-I", RUNTIME / "common"]
    objs = []
    config = rb.write_build_config(work, audio_block, buzzer_blocking)
    units = [(s, [s.parent]) for s in project.sources] + [
        (m, []) for m in rb.common_sources()] + [
        (RUNTIME / "amiga" / "amiga.c", []), (RUNTIME / "amiga" / "softfp.c", []), (config, [])]
    for i, (src, extra) in enumerate(units):
        obj = work / f"{i:02d}_{src.stem}.o"
        cmd = [gcc, *CFLAGS, *defs, *inc]
        for d in extra:
            cmd += ["-I", d]
        _run(cmd + ["-c", src, "-o", obj])
        objs.append(obj)
    crt0 = work / "crt0.o"
    _assemble(gcc, RUNTIME / "amiga" / "crt0.s", crt0)
    elf = work / "game.elf"
    link = [gcc, "-m68000", "-nostdlib", "-nostartfiles", "-static", "-no-pie",
            "-T", RUNTIME / "amiga" / "amiga.ld", "-Wl,-q", "-Wl,--gc-sections", "-o", elf, crt0,
            *objs]
    try:
        _run(link[:1] + ["-Wl,--no-warn-rwx-segments"] + link[1:])
    except BuildError as exc:
        if "no-warn-rwx-segments" not in str(exc):   # older binutils lack the option
            raise
        _run(link)
    return elf


def extract(elf_path: Path):
    """Return (image bytes, bss size, sorted relocation offsets)."""
    with open(elf_path, "rb") as fh:
        elf = ELFFile(fh)
        syms = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()}
        data_end, bss_end = syms["__data_end"], syms["__bss_end"]
        image = bytearray(data_end)
        for sec in elf.iter_sections():
            if sec["sh_type"] == "SHT_PROGBITS" and sec["sh_flags"] & 2 and sec["sh_size"]:
                a = sec["sh_addr"]
                image[a:a + sec["sh_size"]] = sec.data()
        relocs = set()
        for sec in elf.iter_sections():
            if not isinstance(sec, RelocationSection):
                continue
            target = elf.get_section(sec["sh_info"])
            if not target["sh_flags"] & 2:      # not loaded (debug etc.)
                continue
            for rel in sec.iter_relocations():
                t = rel["r_info_type"]
                if t == R_68K_32:
                    off = rel["r_offset"]
                    if off >= data_end:
                        raise BuildError("relocation inside .bss")
                    relocs.add(off)
                elif t not in R_68K_PC and t != R_68K_NONE:
                    raise BuildError(f"unsupported relocation type {t} at 0x{rel['r_offset']:x} "
                                     f"in {target.name}")
    if any(o & 1 for o in relocs):
        raise BuildError("odd relocation offset")
    return bytes(image), bss_end - data_end, sorted(relocs)


def write_hunk(path: Path, image: bytes, bss: int, relocs: list[int]):
    code = image + b"\0" * (-len(image) % 4)
    total_longs = (len(code) + bss + 3) // 4
    out = bytearray()
    out += struct.pack(">IIIII", 0x3F3, 0, 1, 0, 0)
    out += struct.pack(">I", total_longs)    # MEMF_ANY: crt0 allocates the chip RAM it needs
    out += struct.pack(">II", 0x3E9, len(code) // 4) + code
    if relocs:
        out += struct.pack(">III", 0x3EC, len(relocs), 0)
        out += b"".join(struct.pack(">I", r) for r in relocs)
        out += struct.pack(">I", 0)
    out += struct.pack(">I", 0x3F2)
    path.write_bytes(out)


def _bootblock(work: Path, gcc: str, image_len: int, read_len: int, alloc: int) -> bytes:
    obj = work / "bootblock.o"
    _assemble(gcc, RUNTIME / "amiga" / "bootblock.s", obj,
              (("IMAGE", image_len), ("READLEN", read_len), ("ALLOC", alloc)))
    with open(obj, "rb") as fh:
        text = ELFFile(fh).get_section_by_name(".text")
        rel = ELFFile(fh).get_section_by_name(".rela.text")
        if rel is not None and rel.num_relocations():
            raise BuildError("bootblock must not need relocations")
        bb = bytearray(text.data())
    if len(bb) > 1024:
        raise BuildError("bootblock larger than 1024 bytes")
    bb += b"\0" * (1024 - len(bb))
    total = 0
    for i in range(0, 1024, 4):
        total += struct.unpack(">I", bb[i:i + 4])[0]
        if total > 0xFFFFFFFF:
            total = (total & 0xFFFFFFFF) + 1
    struct.pack_into(">I", bb, 4, (~total) & 0xFFFFFFFF)
    return bytes(bb)


def write_adf(path: Path, work: Path, gcc: str, image: bytes, bss: int, relocs: list[int]):
    code = image + b"\0" * (-len(image) % 4)
    table = struct.pack(">I", len(relocs)) + b"".join(struct.pack(">I", r) for r in relocs)
    payload = code + table
    read_len = (len(payload) + 511) // 512 * 512
    alloc = max(read_len, len(code) + bss)
    if 1024 + read_len > ADF_SIZE:
        raise BuildError("program does not fit on one disk")
    disk = bytearray(ADF_SIZE)
    disk[0:1024] = _bootblock(work, gcc, len(code), read_len, alloc)
    disk[1024:1024 + len(payload)] = payload
    path.write_bytes(disk)


_last = {}


def build(project: Project, work: Path, dist: Path, m68k_prefix: str | None = None,
          audio_block: bytes | None = None, buzzer_blocking: bool = True) -> list[Path]:
    dist.mkdir(parents=True, exist_ok=True)
    gcc = _gcc(m68k_prefix)
    elf = compile_and_link(project, work, m68k_prefix, audio_block, buzzer_blocking)
    image, bss, relocs = extract(elf)
    adf = dist / f"{project.name}-amiga.adf"
    exe = dist / f"{project.name}-amiga"
    write_adf(adf, work, gcc, image, bss, relocs)
    write_hunk(exe, image, bss, relocs)
    _last[str(work)] = (len(image), bss, len(relocs))
    return [adf, exe]


def memory_summary(work: Path) -> str:
    info = _last.get(str(work))
    if not info:
        return ""
    image, bss, nrel = info
    need = image + bss + CHIP_BYTES
    return (f"{image} bytes code+data, {bss} bytes bss, {nrel} relocations, in any RAM; "
            f"plus {CHIP_BYTES} bytes of chip RAM (screens, copper list, audio); "
            f"{need // 1024} KB in all: " +
            ("fits a 512 KB chip-only Amiga" if fits_512k(image, bss) else
             "needs more than a 512 KB chip-only Amiga (1 MB, or fast RAM)"))
