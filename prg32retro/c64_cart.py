"""EasyFlash cartridge (.crt) builds for programs too large for the C64's RAM.

The RAM build keeps everything between $0801 and $7800. The EasyFlash build
moves the code that does not touch the screens into flash and runs it in
place, so only data, the drawing core and small stubs stay in RAM.

Banked code. The cartridge's ROML window is $8000-$9FFF, 64 banks of 8 KB
selected through $DE00. It is visible only with EasyFlash in 8 KB mode and
$01 = $37, which also shows BASIC at $A000 and the KERNAL at $E000. The CPU
then cannot read the screen at $8000, the bitmaps at $A000 and $E000 or the
runtime tables at $8400. Drawing code therefore stays in RAM: c64.c,
c64_draw.s, c64_irq.s and c64_store.c (which switches $01 itself). The
cartridge's own C, prg32_common.c and the optional runtime modules go into
flash; their data stays in RAM.

The trampoline ABI. cc65 is asked for assembly (cl65 -S). Every function
`_f` gets its own segment and is renamed `_f__b`. A RAM stub with the old
name saves the caller's bank, maps the function's bank, calls it and maps
the caller's bank back. Every reference to `_f`, whether a call, a function
pointer or an export, therefore reaches the stub and works from anywhere.
Calls from flash to RAM code (`jsr _x` for any C symbol that no banked
function defines) go through `_x__off`, which maps the cartridge out for the
call. The stubs keep A, X and Y, so cc65's fastcall and variadic
conventions are unchanged. They cost about 45 cycles per call.

Placement. The functions are sized (od65 --dump-segsize) and packed into
8 KB banks, first fit by decreasing size. The ld65 configuration gives each
bank a memory area at $8000 with `bank = N`, and the stubs load the bank
number with `.bank()`.

Boot. Bank 0 holds the start-up code. At power-on the EasyFlash is in
Ultimax mode and the CPU takes the reset vector from ROMH. A few bytes
copied to $0100 switch to 16 KB mode and jump to ROML. That code runs the
KERNAL's IOINIT, RAMTAS, RESTOR and CINT through the jump table (the Open
ROMs have it too). It then copies a loader to $0340, which copies the RAM
image from banks 1 and 2 to $0801, maps the cartridge out and jumps to the
program's SYS address. From there on the program is the same as one loaded
from disk, apart from the banked calls.
"""
from __future__ import annotations

import re
import struct
import subprocess
from pathlib import Path

BANK_SIZE = 0x2000
FIRST_CODE_BANK = 3          # 0: boot, 1-2: the RAM image (up to 32 KB)
LAST_BANK = 63
STUB_BYTES = 21              # one far stub (and one off stub)

PROC = re.compile(r"^\.proc\s+(_\w+)\s*:\s*near\s*$")
CODE_SEG = re.compile(r'^\.segment\s+"CODE"\s*$')
# A call, possibly on the same line as a label ("L09F8:\tjsr _f", which cc65
# writes for a branch target).
CALL = re.compile(r"^(\s*(?:[\w@]+:)?\s+)(jsr|jmp)(\s+)(_\w+)\s*$")


class CartError(Exception):
    pass


def _run(cmd, cwd=None):
    out = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if out.returncode != 0:
        raise CartError(f"{' '.join(map(str, cmd[:2]))} failed:\n{out.stderr or out.stdout}")
    return out


def procs(asm: str) -> list[str]:
    return [m.group(1) for line in asm.splitlines() if (m := PROC.match(line.strip()))]


def bank_module(asm: str, tag: str, banked: set[str]) -> tuple[str, list[str], set[str]]:
    """Rewrite cc65 output: each proc into segment B<tag>_<n>, renamed _f__b,
    with a RAM stub _f; calls to non-banked C symbols through _x__off.
    Return (assembly, segment names, off-stub targets)."""
    lines = asm.splitlines()
    out: list[str] = []
    segs: list[str] = []
    offs: set[str] = set()
    pending: list[int] = []        # CODE segment lines since the last .endproc
    cur = None
    stubs: list[str] = []
    for line in lines:
        s = line.strip()
        m = PROC.match(s)
        if m:
            cur = m.group(1)
            seg = f"B{tag}_{len(segs)}"
            segs.append(seg)
            for i in pending:
                out[i] = f'.segment\t"{seg}"'
            pending = []
            out.append(f".proc\t{cur}__b: near")
            continue
        if CODE_SEG.match(s):
            if cur:
                out.append(f'.segment\t"{segs[-1]}"')
            else:
                pending.append(len(out))
                out.append(line)
            continue
        if s == ".endproc" and cur:
            out.append(line)
            stubs.append(cur)
            out += ['.segment\t"CODE"', *far_stub(cur)]
            cur = None
            pending = []
            continue
        c = CALL.match(line)
        if c and cur and c.group(4) not in banked:
            offs.add(c.group(4))
            line = f"{c.group(1)}{c.group(2)}{c.group(3)}{c.group(4)}__off"
        out.append(line)
    head = ["\t.import\trt_far_a, rt_cart_bank, rt_bank_set, rt_far_ret"]
    head += [f"\t.import\t{x}__off" for x in sorted(offs)]
    # after the .importzp lines (the first .import is a good anchor)
    for i, line in enumerate(out):
        if line.strip().startswith(".import") or line.strip().startswith(".export") \
                or line.strip().startswith(".segment"):
            out[i:i] = head
            break
    return "\n".join(out) + "\n", segs, offs


def far_stub(name: str) -> list[str]:
    return [f"{name}:",
            "\tsta\trt_far_a",
            "\tlda\trt_cart_bank",
            "\tpha",
            f"\tlda\t#<.bank({name}__b)",
            "\tjsr\trt_bank_set",
            "\tlda\trt_far_a",
            f"\tjsr\t{name}__b",
            "\tjmp\trt_far_ret"]


def off_stub(name: str) -> str:
    return "\n".join([
        "; generated by PRG32-retro: call RAM code from flash with the cartridge mapped out",
        "\t.import\trt_far_a, rt_cart_bank, rt_bank_set, rt_far_ret",
        f"\t.import\t{name}",
        f"\t.export\t{name}__off",
        '.segment\t"CODE"',
        f"{name}__off:",
        "\tsta\trt_far_a",
        "\tlda\trt_cart_bank",
        "\tpha",
        "\tlda\t#$ff",
        "\tjsr\trt_bank_set",
        "\tlda\trt_far_a",
        f"\tjsr\t{name}",
        "\tjmp\trt_far_ret", ""])


def segment_sizes(od65: str, obj: Path) -> dict[str, int]:
    text = _run([od65, "--dump-segsize", str(obj)]).stdout
    return {m[0]: int(m[1]) for m in re.findall(r"^\s*(\w+):\s*(\d+)\s*$", text, re.M)}


def pack(sizes: dict[str, int]) -> dict[str, int]:
    """First fit by decreasing size into 8 KB banks from FIRST_CODE_BANK."""
    free: list[int] = []
    where: dict[str, int] = {}
    for seg, n in sorted(sizes.items(), key=lambda kv: (-kv[1], kv[0])):
        if n > BANK_SIZE:
            raise CartError(f"a function needs {n} bytes of code, more than one 8 KB bank "
                            f"({seg}); split it")
        for i, room in enumerate(free):
            if room >= n:
                free[i] -= n
                where[seg] = FIRST_CODE_BANK + i
                break
        else:
            free.append(BANK_SIZE - n)
            where[seg] = FIRST_CODE_BANK + len(free) - 1
    if where and max(where.values()) > LAST_BANK:
        raise CartError("the banked code needs more than the EasyFlash's 61 code banks")
    return where


def config(base: str, where: dict[str, int], work: Path) -> str:
    """c64.cfg plus one memory area per code bank and the banked segments."""
    banks = sorted(set(where.values()))
    mem = "".join(f'    ROM{b}: file = "{work / f"bank{b}.bin"}", start = $8000, size = $2000, '
                  f"fill = yes, fillval = $FF, bank = {b};\n" for b in banks)
    seg = "".join(f"    {s}: load = ROM{b}, type = ro, optional = yes;\n"
                  for s, b in sorted(where.items()))
    base = re.sub(r"(MEMORY\s*\{)", r"\1\n" + mem.replace("\\", "/"), base, count=1)
    base = re.sub(r"(SEGMENTS\s*\{)", r"\1\n" + seg, base, count=1)
    return base


def sys_address(prg: bytes) -> int:
    m = re.search(rb"\x9e\s*(\d+)", prg[2:40])
    if not m or prg[:2] != b"\x01\x08":
        raise CartError("the program has no BASIC SYS line at $0801")
    return int(m.group(1))


def chip(bank: int, addr: int, data: bytes) -> bytes:
    data = data + b"\xff" * (BANK_SIZE - len(data))
    return b"CHIP" + struct.pack(">IHHHH", 0x10 + BANK_SIZE, 2, bank, addr, BANK_SIZE) + data


def write_crt(path: Path, name: str, boot_lo: bytes, boot_hi: bytes, prg: bytes,
              banks: dict[int, bytes]) -> None:
    image = prg[2:]
    if len(image) > 2 * 2 * BANK_SIZE:
        raise CartError("the RAM image is larger than 32 KB")
    title = re.sub(r"[^A-Z0-9 ]", " ", name.upper())[:32].encode("ascii")
    out = bytearray(b"C64 CARTRIDGE   ")
    out += struct.pack(">IHHBBB", 0x40, 0x0100, 32, 1, 0, 0) + b"\0" * 5
    out += title + b"\0" * (32 - len(title))
    out += chip(0, 0x8000, boot_lo) + chip(0, 0xA000, boot_hi)
    for i in range(2):
        lo = image[(2 * i) * BANK_SIZE:(2 * i + 1) * BANK_SIZE]
        hi = image[(2 * i + 1) * BANK_SIZE:(2 * i + 2) * BANK_SIZE]
        out += chip(1 + i, 0x8000, lo) + chip(1 + i, 0xA000, hi)
    for b in sorted(banks):
        out += chip(b, 0x8000, banks[b])
    path.write_bytes(bytes(out))


def boot(cl65: str, runtime: Path, work: Path, image_len: int, start: int) -> tuple[bytes, bytes]:
    """Assemble the bank 0 start-up code (ROML and ROMH halves)."""
    pages = (image_len + 255) // 256
    lo, hi = work / "boot_lo.bin", work / "boot_hi.bin"
    cfg = work / "easyflash_boot.cfg"
    cfg.write_text(
        "MEMORY {\n"
        f'    LO: file = "{lo}", start = $8000, size = $2000, fill = yes, fillval = $FF;\n'
        f'    HI: file = "{hi}", start = $E000, size = $2000, fill = yes, fillval = $FF;\n'
        "}\nSEGMENTS {\n"
        "    COLD: load = LO, type = ro;\n"
        "    RESET: load = HI, type = ro, start = $FF00;\n"
        "    VECTORS: load = HI, type = ro, start = $FFFA;\n"
        "}\n", encoding="utf-8")
    obj = work / "easyflash_boot.o"
    _run([cl65, "-t", "none", "-c", "-o", str(obj), "--asm-define", f"IMAGE_PAGES={pages}",
          "--asm-define", f"START={start}", str(runtime / "c64" / "easyflash_boot.s")], cwd=work)
    _run([cl65, "-t", "none", "-C", str(cfg), "-o", str(work / "boot.bin"), str(obj)], cwd=work)
    return lo.read_bytes(), hi.read_bytes()
