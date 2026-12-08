# Tutorial: a PRG32 game on the C64 and the Amiga

This tutorial converts two example games from the PRG32 SDK. Pong fits the
C64's RAM. The platformer does not, so it becomes an EasyFlash cartridge.
Both run in emulators at the end. It takes about fifteen minutes, most of
it building the Docker image once.

## 1. Get the tools

The simplest route is the pinned Docker image, which has cc65, an m68k gcc,
VICE, FS-UAE, free ROMs and the PRG32 SDK with its examples:

```bash
git clone https://github.com/riscv-prg32/PRG32-Retro.git
```

```bash
cd PRG32-Retro && docker compose build dev
```

```bash
docker compose run --rm dev
```

The rest of the tutorial runs in that shell. In the container, the SDK is
at `$PRG32_SDK` (`/corpus/PRG32`).

To work without Docker instead, install the package with
`pip install -e .` and install cc65 and an m68k ELF gcc
(`m68k-elf-gcc` or `m68k-linux-gnu-gcc`) from your package manager.
`PRG32-retro doctor` tells you what it finds:

```text
$ PRG32-retro doctor
Python   3.12.3 on Linux x86_64
C64       OK  /usr/bin/cl65  (cl65 V2.18 - Ubuntu 2.19-1)
Amiga     OK  /usr/bin/m68k-linux-gnu-gcc  (m68k-linux-gnu-gcc (Ubuntu 13.3.0-6ubuntu2~24.04) 13.3.0)
pycparser OK
pcpp      OK
elftools  OK
```

## 2. Check a game

Copy pong's C version somewhere writable and ask what it needs:

```text
$ cp -r $PRG32_SDK/examples/games/pong/c pong
$ PRG32-retro check pong
pong: entry prefix 'pong_c', 1 source file(s)
PRG32 API used: prg32_gfx_clear, prg32_gfx_rect, prg32_gfx_text8, prg32_input_read, prg32_sprite_hitbox
static data: c64 ~24 B, amiga ~24 B
c64    OK
amiga  OK
```

`check` builds nothing. It parses the preprocessed C and lists the ABI
functions the game calls. It flags what a target cannot compile (64-bit
integers or floating point on the C64, byte-order tricks on the Amiga) with
the line, and it predicts whether the game fits in the C64's RAM.

## 3. Run it on the host first

The host target runs the same runtime code on your computer, with no
emulator. It writes frames as PPM images and sounds as log lines. It is
the quickest way to see that a game works after conversion:

```text
$ PRG32-retro run pong --frames 120 --dump 119 --out host
host: 120 frames in host
$ ls host
audio.log  debug.log  frame_00119.ppm  frames.txt  store
```

`--input` replays a scripted input trace, so the same run can be repeated
exactly.

## 4. Build for both machines

```text
$ PRG32-retro build pong --target all --out dist
c64: built dist/pong-c64.prg, dist/pong-c64.d64 (uses $0801-$5521 (19744 bytes) of $8000)
amiga: built dist/pong-amiga.adf, dist/pong-amiga (7096 bytes code+data, 17784 bytes bss,
       235 relocations, in any RAM; plus 113168 bytes of chip RAM (screens, copper list,
       audio); 134 KB in all: fits a 512 KB chip-only Amiga)
```

You get four files:

| File | What it is |
|---|---|
| `pong-c64.prg` | a C64 program: `LOAD "*",8,1` and `RUN` |
| `pong-c64.d64` | a 1541 disk image with that program on it |
| `pong-amiga.adf` | a bootable Amiga disk: insert and reset |
| `pong-amiga` | an AmigaDOS executable, to run from a shell or a hard disk |

## 5. Play

```bash
x64sc -autostart dist/pong-c64.d64
```

```bash
fs-uae --amiga_model=A500 --floppy_drive_0=dist/pong-amiga.adf
```

In the container the emulators use the free ROMs in `/opt/roms`
([Reproducibility](reproducibility.md)). On the C64 use joystick port 2
(fire = A), or W A S D, SPACE, K and RETURN. On the Amiga use joystick
port 2, or the cursor keys, SPACE, K and RETURN. Started from the AmigaDOS
shell, CTRL+ESC returns to it.

## 6. A game too large for the C64

```text
$ cp -r $PRG32_SDK/examples/games/platformer/c plat
$ PRG32-retro check plat
...
c64    OK with warnings
         warning: needs about 40970 bytes below $7800 but 28671 are free (runtime 33336 +
         game code ~4736 + static data 98 + cc65 library ~2800); with its code in flash it
         needs about 26866: built as an EasyFlash cartridge (.crt) instead of a .prg
amiga  OK
```

The platformer uses tiles, playfields with parallax and the platform
physics, and with those runtime modules it needs 41 KB. `build` makes an
EasyFlash cartridge instead. The game's functions and the runtime's go
into 8 KB flash banks, and only the drawing core and the data stay in RAM
([C64 runtime](runtime-c64.md#the-easyflash-cartridge-build)):

```text
$ PRG32-retro build plat --target c64 --out dist
c64: built dist/plat-c64.crt (uses $0801-$6FEB (26602 bytes) of $8000)
```

```bash
x64sc -cartcrt dist/plat-c64.crt
```

`--c64-cart none` forces a `.prg` (and fails if it does not fit), and
`--c64-cart easyflash` forces a `.crt` even for a small game. On a real
C64 the `.crt` needs an EasyFlash or a compatible flash cartridge.

When even the cartridge does not fit, `check` says by how much. The usual
cause is large data: a song or a level map that must stay in RAM.

## 7. Other languages

The same commands take any PRG32 language:

```bash
PRG32-retro build $PRG32_SDK/examples/games/pong/python/game.py --target all
```

```bash
PRG32-retro build mygame.json --sdk $PRG32_SDK --target all
```

```bash
PRG32-retro build game.S --target all
```

```bash
PRG32-retro build cartridge.prg32 --target all
```

PRG32 Python and Blocks (a Construction Kit project saved as `.json`) are
translated to C by the SDK itself, which is why they need the SDK: `--sdk`,
or `PRG32_SDK` as in the container. RISC-V assembly and `.prg32` binaries
are lifted to C by the recompiler ([Translation](translation.md)). A
recompiled cartridge is larger and slower than its C original. Use the
C source when you have it.

## 8. When something goes wrong

* **"64-bit integer" or "floating point" on the C64.** cc65 has neither. Use
  `int32_t` and fixed-point arithmetic. The Amiga build is unaffected.
* **"constant above 65535 without an L suffix".** The game computes with
  32-bit `int` by default (`--c64-int 32`), so this is a warning. Check
  that the value is stored in a 32-bit type.
* **A game that runs on the host but looks wrong on the C64.** That is
  usually colour clash: two colours inside one 8×8 cell. See
  [C64 runtime](runtime-c64.md#display).
* **`--keep-work DIR`** keeps the generated C89 and assembly for
  inspection.

[Limitations](limitations.md) lists what cannot carry over, and why.
