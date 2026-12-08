# PRG32-retro

Build [PRG32](https://github.com/riscv-prg32/prg32) cartridges for the
**Commodore 64** and the **Amiga**.

A PRG32 cartridge is an `init` / `update` / `draw` game loop that talks to the
console only through `prg32.h`. PRG32-retro compiles the cartridge's own source
for another CPU and links it against a small runtime that implements
`prg32.h` on that machine:

| | Commodore 64 | Amiga |
|---|---|---|
| Compiler | cc65 (6502) | any m68k ELF gcc, 68000 code |
| Output | `.prg` and `.d64` disk | bootable `.adf` (own trackloader) and an AmigaDOS executable |
| Screen | hires bitmap 320x200, double buffered | 320x200, 5 bitplanes (32 colours), double buffered |
| Colours | 16 fixed; 2 per 8x8 cell (colour clash) | 32 registers, allocated as palette indices are used |
| Drawing | inner loops in 6502 assembly | blitter for clears and rectangles, CPU for text and sprites |
| Input | joystick port 2 (fire = A), port 1 fire = B; keys W A S D, SPACE = A, K = B, RETURN = START | joystick port 2 (fire = A, 2nd button = B), left mouse button = START |
| Sound | SID voices 1-3 | Paula channels 0-3 |
| Memory | program + data below `$8000` (about 30 KB) | everything in chip RAM (about 110 KB + the game) |
| Machines | any PAL or NTSC C64 | any Amiga from the A500 (68000, OCS) to the A1200 (68020, AGA) |

The PRG32 screen is 320x200, the same size as the C64 bitmap and a low-res
Amiga screen, so nothing is scaled.

## Install

PRG32-retro is Python 3.9+ and runs on Linux, macOS and Windows. It needs one
compiler per machine; everything else (preprocessing, C99 to C89, `.d64`
disks, `.adf` disks, AmigaDOS executables) is done in Python.

```sh
pip install .            # from this folder; adds the PRG32-retro command
PRG32-retro doctor       # shows which compilers were found, or how to get them
```

| | C64: cc65 | Amiga: any m68k ELF gcc |
|---|---|---|
| Linux (Debian/Ubuntu) | `sudo apt install cc65` | `sudo apt install gcc-m68k-linux-gnu` |
| Linux (Arch) | `cc65` | `m68k-elf-gcc` (AUR) |
| macOS | `brew install cc65` | `brew install m68k-elf-gcc` |
| Windows | `choco install cc65-compiler`, or unzip cc65 and set `CC65_HOME` | a prebuilt `m68k-elf` gcc for Windows, on `PATH` |

The m68k gcc is found by trying, in order, `--m68k-prefix`, the
`PRG32_RETRO_M68K_PREFIX` environment variable and then `m68k-elf-`,
`m68k-linux-gnu-` and other common prefixes on `PATH`. A prefix may include a
folder, for example `C:/m68k/bin/m68k-elf-`. Only its `gcc` is called; it
assembles and links too. cc65 is found on `PATH` or in `$CC65_HOME/bin`.

Without installing, `python -m prg32retro` works from this folder (the Python
module is `prg32retro`, without the hyphen; `pip install pycparser pyelftools
pcpp` first). PRG32 Python games also need a checkout of the PRG32 SDK.

## Use

```sh
# What runs where, without building
PRG32-retro check path/to/game.c

# Build for both machines into ./dist
PRG32-retro build path/to/game.c
PRG32-retro build path/to/cartridge-folder --target amiga
PRG32-retro build path/to/game.py --sdk path/to/prg32 --target c64

# Every example game of a PRG32 checkout
python tools/build_examples.py path/to/prg32 dist
```

The project can be a `.c` file (other `.c` files beside it are included), a
folder holding `.c` files (directly, or in `c/` or `src/`), or a PRG32
Python `game.py`. The entry points are found from the `<prefix>_init`,
`<prefix>_update` and `<prefix>_draw` functions; `--entry-prefix` overrides it.

`check` lists the PRG32 calls the game makes and gives a verdict per machine.
`build` skips a machine whose check fails (`--force` builds anyway).

## Run

* **C64**: load `game-c64.d64` or `game-c64.prg` in VICE or on a real C64
  (`LOAD"*",8,1` then `RUN`, or autostart).
* **Amiga**: insert `game-amiga.adf` in DF0: and boot. On a hard disk,
  run the `game-amiga` executable from the Shell or Workbench. The game takes
  over the machine; reset to leave.

## What is supported

The runtimes implement this part of the PRG32 API (`prg32retro/runtime/include/prg32.h`):

* `prg32_ticks_ms`, `prg32_input_read`, `prg32_input_read_player` (player 0),
  `prg32_random_number`
* `prg32_gfx_clear`, `_clear_indexed`, `_rect`, `_rect_indexed`, `_pixel`,
  `_pixel_indexed`, `_text8`, `_present`, `prg32_palette_set` / `_get`,
  `prg32_splash_draw_game`
* `prg32_sprite_draw_8x8`, `_16x16`, `_24x24` (RGB565, black transparent),
  `prg32_sprite_hitbox`, `prg32_sprite_anim_frame`
* `prg32_buzzer_tone`, `prg32_audio_note`, `prg32_audio_note_off`,
  `prg32_debug` (ignored)

Colours follow the PRG32 framebuffer: an RGB565 colour becomes a palette
index (the eight named colours exactly, others the 6x6x6 cube) and each
machine maps indices to its own colours. On the Amiga, `prg32_palette_set`
recolours what is already on screen, as on the console.

With the 11 C example games of PRG32 (December 2026): Pong, Breakout,
Tetris, Asteroids, Pac-Man, Space Invaders, Raycaster, Frogger and PRG32
Bounce build and run on both machines; Platformer and Wing Commander use the
tile, playfield and platform API and are refused by the check. The PRG32
Python Pong and the SDK's Python starter game build for both.

## How it works

### C64

cc65 accepts C89 only, and PRG32 cartridges are C99. `prg32retro/c89.py`
preprocesses the cartridge with pcpp (a C preprocessor written in Python, so
the result is the same on every system) and cc65-sized standard headers,
parses it with pycparser and rewrites it: declarations in `for` statements and after
statements move into new blocks, and `x = (T){...}` compound literals become
temporaries. It also emits identity `#pragma charmap` lines, because cc65
would otherwise turn ASCII strings into PETSCII.

On RISC-V `int` is 32 bits; with cc65 it is 16. By default the converter
turns `int` into `long` in the cartridge's own code (not in the PRG32
prototypes), so arithmetic such as the Raycaster's `256 * 760` gives the same
result as on the console. `--c64-int 16` keeps 16-bit `int`: faster, but
only safe for code that stays within -32768..32767.

The runtime takes over the machine: BASIC and KERNAL ROMs are banked out and
one raster interrupt per frame counts time, flips the page and ends notes. The
two screens are VIC banks 2 and 3 (`$8000`/`$A000` and `$C000`/`$E000`).
Every 8x8 cell has one foreground and one background colour:

* a rectangle that covers a whole cell sets the cell's background;
* a partial draw in the cell's background colour clears pixels;
* any other partial draw sets pixels and changes the cell's foreground.

Each buffer remembers the cells drawn since its last clear, so
`prg32_gfx_clear` only wipes those. Rectangles, aligned text and clears run
in 6502 assembly (`prg32retro/runtime/c64/c64_draw.s`).

### Amiga

The cartridge compiles unchanged with gcc for the 68000 (32-bit `int`, as on
RISC-V). It is linked at address 0 with `--emit-relocs`; `target_amiga.py`
reads the ELF with pyelftools and writes the absolute relocations twice:

* as `HUNK_RELOC32` in a one-hunk AmigaDOS executable flagged for chip RAM;
* as a table read by a 1 KB bootblock (`prg32retro/runtime/amiga/bootblock.s`) that
  allocates chip RAM, loads the program with `trackdisk.device`, relocates it
  and jumps to it, so the disk needs no file system.

`crt0.s` switches to supervisor mode, sets its own stack and finds the
vector base (68010+). `amiga.c` turns off the OS's interrupts and DMA,
installs a level 3 handler for the vertical blank and drives the display with
bitplane pointers and colour registers written in that handler. The 68000
has no 32-bit multiply or divide; `crt0.s` provides `__mulsi3`, `__divsi3`
and friends instead of linking `libgcc`, which many m68k toolchains build
for the 68020. The bootblock's bytes are read from its object file with
pyelftools, so no `objcopy` is needed.

## Measured

On VICE (PAL C64) with the 6502 inner loops, a 64x8 rectangle takes about
6 ms, an 8x8 rectangle about 3 ms and a six-character aligned string about
4 ms, so a Pong-like frame fits in the 33 ms PRG32 frame. Games that compute
a lot, such as the Raycaster, run at a few frames per second. On the Amiga
every example runs at the full PRG32 rate.

Sound was checked by recording the emulators: `prg32_buzzer_tone(440, ...)`
gives 440 Hz on the SID and 442 Hz on Paula (period rounding), and MIDI note
81 gives 880 / 888 Hz.

## Testing

```sh
python -m unittest discover -s tests -v
```

The tests cover the C99-to-C89 rewrite, the checker, the project loader, the
`.d64` writer and the AmigaDOS executable and `.adf` layouts, and build a small
cartridge for each machine when its compiler is installed (otherwise those
tests are skipped). `.github/workflows/ci.yml` runs them on Linux, macOS and
Windows with Python 3.9 and 3.13, and builds every PRG32 example with each
system's toolchain packages.

`tools/screenshot.py` boots a build in VICE or FS-UAE and saves a screenshot
(on Linux without a display it uses Xvfb). It needs system ROMs; the free
replacements work for the `.prg` and `.adf` builds:
[Open ROMs](https://github.com/MEGA65/open-roms) for the C64 and the AROS 68k
Kickstart replacement for the Amiga. Loading the `.d64` in VICE needs the
original KERNAL and 1541 ROMs. `tests/carts/` holds a call benchmark, a
frame-rate counter and a sound test.

## Not yet

* Tile grid, playfield, scrolling and platform helpers (`prg32_tile_*`,
  `prg32_playfield_*`, `prg32_platform_*`): the next step. They match the
  C64 character mode and Amiga hardware scrolling well.
* Indexed and bitplane sprites, tracker music and audio blocks, saves,
  multiplayer, Wi-Fi, status bands and the performance API.
* RISC-V assembly cartridges: a planned `lift` step that translates them to
  C first.
* Hardware sprites (C64 VIC sprites, Amiga sprites) for moving objects.
* Amiga keyboard input; the C64 build has no 64-bit integers or floating point.

## Licence

MIT. `prg32retro/runtime/common/font8.c` is the PRG32 8x8 font, MIT License,
Copyright (c) 2026 Raffaele Montella.
