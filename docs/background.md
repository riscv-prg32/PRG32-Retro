# Background

This chapter summarises the three machines involved: the PRG32 console that
defines the programs, and the Commodore 64 and Amiga that PRG32-retro
targets. It covers only what the translation and the runtimes depend on.
The primary sources are listed in [References](references.md).

## PRG32

PRG32 [PRG32] is an educational console for teaching RISC-V assembly and C.
A cartridge runs as native RV32IMAC machine code on an Espressif ESP32-C6,
or in Espressif's QEMU for the ESP32-C3. It is never interpreted. The
firmware owns the display, input, sound, storage and network, and a
cartridge reaches them only through the **cartridge ABI**: a table of
function pointers whose layout is fixed by `prg32/abi/prg32_abi.json`.
PRG32-retro tracks ABI 1.17, pinned in `corpus/corpus.lock`: 182 functions
in 19 feature groups. The largest are core (55: time, input, drawing, text,
palette, random numbers, debug), audio and its sub-groups (49 in all), the
tile map (19), sprites (11) and multiplayer (10); smaller groups cover
saves, metrics, Wi-Fi, the keyboard, the mouse and the platformer helpers.
The full list is in [ABI coverage](abi-coverage.md).

**Programming model.** A cartridge defines three functions with a common
prefix, `<prefix>_init`, `<prefix>_update` and `<prefix>_draw`. The firmware
calls `init` once, then `update` and `draw` once per frame. The **frame
contract** is 30 frames per second: a frame lasts 33 ms, and a frame that
overruns delays the next one rather than being dropped. Cartridges are
written in C99, in PRG32 Python (a subset of Python that the SDK translates
to C), as Blocks projects in the Construction Kit (translated to C by the
same generator) or directly in RISC-V assembly. They are distributed as
`.prg32` binary cartridges: a header, the RV32 image and optional assets
such as an `AUD0` audio block.

**Display.** The game area is a 320×200 framebuffer in RGB565. A cartridge
draws with rectangles, pixels, 8×8 text, RGB565 or indexed sprites, tiles
and playfields. It can also use a 256-entry palette (`prg32_palette_set`)
whose changes recolour pixels already drawn in indexed colours. 320×200 is
also the C64's high-resolution bitmap and a low-resolution Amiga screen, so
PRG32-retro never scales.

**Input** is a bit mask (up, down, left, right, A, B, START, SELECT…) read
with `prg32_input_read`, plus a keyboard API. **Time** comes from
`prg32_ticks_ms` (1 ms resolution) and `prg32_perf_now_us`. **Sound** has
two layers: a buzzer (`prg32_buzzer_tone`, which blocks until the tone ends)
and a portable audio engine with voices, samples, a tracker and stereo pan.

**Data model.** RV32 is a little-endian, 32-bit machine: `int`, `long` and
pointers are 32 bits, `char` is unsigned, and `int64_t` and `double` exist.
These properties drive most of the translation work (see
[Translation](translation.md)).

## The Commodore 64

The C64 (1982) is the target with the least room. The facts below are from
*Mapping the Commodore 64* [Mapping64] and the VIC-II and SID data sheets.

**CPU.** A MOS 6510 (a 6502 with an I/O port at `$00`/`$01`) at 0.985 MHz
(PAL) or 1.023 MHz (NTSC). It has three 8-bit registers, a 256-byte
hardware stack and no multiply or divide instruction. A 32-bit addition
takes about 20 cycles, so the 32-bit `int` that PRG32 code expects is
expensive.

**Memory.** 64 KB of RAM. The processor port `$01` selects whether the
BASIC ROM ($A000), the KERNAL ROM ($E000) and the I/O area ($D000) hide
the RAM beneath them. With `$01 = $35` all ROMs are out and I/O is in,
which leaves almost the whole 64 KB to the program. A cartridge on the
expansion port can map ROM at `$8000` (ROML) and `$A000` or `$E000`
(ROMH), depending on its `EXROM` and `GAME` lines. In "Ultimax" mode only
`$0000-$0FFF` of RAM is visible.

**Video: the VIC-II.** It sees one 16 KB bank at a time, chosen through CIA
2 (`$DD00`), and cannot see the ROMs except the character set in banks 0
and 2. In bitmap mode the screen is 320×200 pixels made of 1000 cells of
8×8. Each cell has *two* colours out of 16, taken from a 1000-byte screen
matrix: this is the origin of the **colour clash** that the C64 runtime
has to manage. The raster beam position can raise an interrupt on any line.

**Sound: the SID.** Three voices with pulse, triangle, sawtooth and noise
waveforms, an ADSR envelope each, ring modulation, sync and a multimode
filter.

**I/O: two CIAs.** Each has timers, a time-of-day clock and two 8-bit
ports. CIA 1 scans the keyboard matrix and the joysticks; CIA 2 holds the
VIC bank bits and the serial bus to the 1541 disk drive.

## The Commodore Amiga

The Amiga (1985) adds custom chips to a 32-bit CPU. The facts below are from
the *Amiga Hardware Reference Manual* [HRM] and the ROM Kernel Manuals.

**CPU.** A Motorola 68000 at 7.09 MHz (PAL) in the A500/A1000/A2000, and a
68020 at 14 MHz in the A1200. The 68000 has 32-bit registers but a 16-bit
bus, 16×16→32 multiplication and 32/16 division only, and needs aligned
16- and 32-bit accesses. It is big-endian. `int` is 32 bits with gcc, as on
RISC-V, but gcc's m68k `char` is signed by default.

**Memory.** *Chip RAM* (512 KB to 2 MB) is the only memory the custom chips
can read and write: bitplanes, the copper list, audio samples and blitter
operands must live there. *Fast RAM*, on expansions or accelerators, is
seen only by the CPU and is not slowed by chip DMA. The 512 KB "slow RAM"
expansion of the A500 at `$C00000` is neither: the custom chips cannot see
it, yet it shares the chip bus timing. Exec allocates memory by type
(`MEMF_CHIP`, `MEMF_FAST`, `MEMF_ANY`), and AmigaDOS executables (the HUNK
format) say per hunk which type they need.

**Custom chips (OCS/ECS/AGA).**
* *Agnus/Alice* runs DMA: up to 5 (OCS) or 8 (AGA) **bitplanes**,
  the **copper**, a coprocessor that writes registers in step with the beam,
  and the **blitter**, which copies and combines rectangles of chip RAM
  under a programmable minterm.
* *Denise/Lisa* turns bitplanes into colours through 32 colour registers
  (256 in AGA) and draws eight hardware sprites.
* *Paula* plays four 8-bit DMA audio channels, two on each side, and handles
  the floppy disk and the serial port.

**I/O.** Two 8520 CIAs give timers, the parallel and serial lines, and the
keyboard, which talks to CIA-A's serial port and needs an acknowledge
handshake after every byte.

**Software.** Kickstart in ROM holds exec, the libraries and the
trackdisk device. At boot it reads the first 1 KB of the floppy, the
**bootblock**, and runs it if its checksum is right; a bootblock can load
anything it likes. Games of the period usually **take over** the machine,
turning off the OS's interrupts and DMA and programming the hardware
directly. A well-behaved one restores them on exit.

## Free system software

Original Commodore ROMs and Kickstarts are still under copyright and are
never part of this repository. Testing uses two free replacements, fetched
by checksum when the Docker image is built (see [Licences](licences.md)):

* **Open ROMs** [OpenROMs], a clean-room KERNAL and BASIC for the C64 from
  the MEGA65 project. It has the KERNAL jump table and the IRQ and NMI
  entries that PRG32-retro relies on, but no 1541 DOS ROM. VICE's
  IEC-level device emulation stands in for the drive.
* **AROS 68k** [AROS], a free reimplementation of Kickstart 3.1 that runs on
  every Amiga model in FS-UAE. It needs 1 MB of RAM, which limits what can
  be tested for 512 KB machines (see [Limitations](limitations.md)).
