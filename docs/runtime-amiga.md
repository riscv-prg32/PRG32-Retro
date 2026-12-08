# The Amiga runtime

The Amiga runtime implements `common/rt.h` on a 68000 and the OCS, ECS and
AGA custom chips. It is C compiled by m68k gcc (`runtime/amiga/amiga.c`),
with a start-up stub and integer helpers in assembly (`crt0.s`), a
soft-float library (`softfp.c`) and a trackloader bootblock (`bootblock.s`).
It runs on a stock A500 and on everything above it.

## Two ways to start

`target_amiga.py` produces two artefacts from one ELF file linked at address
0 with `--emit-relocs`:

* **a bootable `.adf`.** Kickstart runs the bootblock, which allocates
  memory, reads the program from byte 1024 of the disk through
  trackdisk.device, applies the relocation table that follows the image and
  jumps to it. No AmigaDOS is involved, so the disk boots on any Kickstart
  from 1.2 on;
* **an AmigaDOS executable** (HUNK format with `HUNK_RELOC32`), loaded by
  `LoadSeg` from a hard disk or the CLI. Started this way, the program can
  return to the shell: CTRL+ESC restores the system (finding A11).

`crt0.s` tells the two apart by a marker the bootblock leaves in `d7`.

## Memory: chip RAM only for the chips

![Amiga memory layouts](figures/amiga-memory.svg)

*Figure 1. Where code, data and DMA buffers go on a chip-only A500, an A500
with a 512 KB trapdoor expansion and an A1200 with fast RAM.*

The custom chips can read only chip RAM, the first 512 KB to 2 MB. Code
and data do not need to be there, and on a machine with fast RAM they run
faster outside it, because the chips do not steal its bus cycles. The
runtime therefore splits its memory:

* **code, data and BSS** load into any memory. The HUNK header carries no
  memory flag (`MEMF_ANY`), so `LoadSeg` prefers fast RAM. The bootblock
  allocates `MEMF_ANY` on Kickstart 2.0 and later, whose trackdisk can read
  into fast RAM. On 1.x it allocates chip RAM, since that trackdisk cannot;
* **DMA buffers** come from one chip RAM block that `crt0.s` allocates
  with `MEMF_CHIP`: two 5-plane 320×200 screens (80,000 bytes), the copper
  list, Paula's tone waveforms and a 32 KB sample pool, `CHIP_BYTES` =
  113,168 bytes in all;
* **samples** that a cartridge passes from fast RAM, at odd addresses or
  in a format Paula cannot play are converted once into the chip pool
  (`IN_CHIP(p)` is `p < 0x200000`). A sample already in chip RAM in
  signed 8-bit format plays in place.

If the chip block cannot be allocated, the program exits with `RETURN_FAIL`
instead of drawing over memory it does not own.

**512 KB machines.** An unexpanded A500, A1000 or A2000 has about 430 KB
free after Kickstart 1.3 boots from floppy. `build` prints the program's
needs (`memory_summary`) and whether they fit 400 KB, which leaves a margin
(`fits_512k`). The corpus table in [Evaluation](evaluation.md) lists the
verdict for each project. The free AROS ROM used in CI needs more than
512 KB of chip RAM to boot, so this configuration is tested by computation,
and on real Kickstart by users who have one ([Limitations](limitations.md)).

## Display

The screen is 320×200 low resolution with five bitplanes (32 colours),
centred in the PAL or NTSC display. Planes are not interleaved: plane *p* of
a buffer starts at *p* × 8000. Bitplane pointers and colour registers are
written in the vertical blank interrupt; the copper list is empty.

PRG32 has a 256-entry palette and the OCS 32 colour registers. A palette
index gets its own register the first time it is drawn. After 32 registers,
a new index shares the nearest existing one. `prg32_palette_set` on an index
that owns a register recolours the screen at once, as on the console.

Clears and rectangles use the blitter, while text and sprites are drawn by
the CPU. Persistence works as on the C64: single-buffered until two
frames in a row start with a full clear, then double-buffered and flipped
in the vertical blank. A frame that starts drawing without a clear first
gets a blitter copy of the shown buffer.

## Time, input and sound

Time is the vertical blank count plus the beam position, which gives 1 ms
steps (finding A8). The joystick in port 2 is player 1 (fire = A, second
button = B). The left mouse button in port 1 is START, and a joystick in
port 1 is player 2. The keyboard is read from the CIA-A serial port with the
handshake the hardware manual requires (finding A10): cursor keys, SPACE
(A), K (B) and RETURN (START), and typed ASCII for `prg32_read_key`.

Paula's four channels play tones from waveform tables and PCM from chip RAM,
at the sample rate the engine asks for. MOD songs therefore sound as they
do on the console, within Paula's 8-bit resolution.

## Saves

After the takeover no OS call is made, so saves are kept in RAM for the
session. A save written to floppy would have to restore the OS around the
transfer. This is the C64's approach and a future extension
([Limitations](limitations.md)).

## Faults

On a 68000 the runtime installs its own bus- and address-error handlers. A
fault writes `@fault address ADDR PC OFFSET` to the serial port and turns
the screen red. `OFFSET` is the PC in the linked image, for `nm` or
`objdump` on the build's ELF file (`--keep-work`). Before, the OS handler ran
on a machine already taken over, and the screen stayed black. This is how
the odd-address word stores described in [Translation](translation.md)
were found.

## Byte order

The 68000 is big-endian and PRG32 is little-endian. The runtime takes host
values, so C cartridges need no conversion. The checker flags code that
reinterprets bytes (unions, pointer casts). The `AUD0` audio block, MOD
files (big-endian already) and RGB565 data from recompiled cartridges are
converted at the boundary ([Translation](translation.md)).
