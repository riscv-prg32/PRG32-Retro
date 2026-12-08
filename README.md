# PRG32-retro

Run [PRG32](https://github.com/riscv-prg32/PRG32) cartridges on the
**Commodore 64** and the **Amiga**.

A PRG32 cartridge is an `init` / `update` / `draw` game loop that talks to
the console only through the 182 functions of the PRG32 ABI. PRG32-retro
takes a cartridge in any PRG32 language (C, PRG32 Python, Blocks, RISC-V
assembly, or a binary `.prg32`), turns it into C, and compiles it for the
6510 or the 68000 against a runtime that implements the whole ABI on that
machine.

| | Commodore 64 | Amiga |
|---|---|---|
| Compiler | cc65 | any m68k ELF gcc (68000 code) |
| Output | `.prg` and `.d64`; an EasyFlash `.crt` when the game is too large for RAM | bootable `.adf` (own trackloader) and an AmigaDOS executable |
| Screen | 320×200 hires bitmap, 2 colours per 8×8 cell | 320×200, 5 bitplanes (32 colours) |
| Sound | SID, 3 voices | Paula, 4 channels, PCM |
| Memory | 28 KB for code and data; code in banked flash for `.crt` | code and data in any RAM, chip RAM only for DMA buffers |
| Machines | any PAL or NTSC C64 | A500 (OCS, 512 KB) to A1200 (AGA, fast RAM) |

Of the 82 programs in the PRG32 corpus (the SDK's games, demos and
cartridges in every language, the Construction Kit samples and nine
community games), **all 82 build for the Amiga**. On the C64, **52 build**:
24 as programs and 28 as EasyFlash cartridges. The checker rejects the other
30 before building and says why, mostly because their data exceeds the C64's
64 KB ([Evaluation](docs/evaluation.md)).

## Quick start

With Docker (everything pinned: compilers, emulators, free ROMs, the SDK):

```bash
docker compose build dev
```

```bash
docker compose run --rm dev
```

Then, in the container:

```bash
PRG32-retro check $PRG32_SDK/examples/games/pong/c
```

```bash
PRG32-retro build $PRG32_SDK/examples/games/pong/c --target all --out dist
```

```bash
x64sc -autostart dist/pong-c64.d64
```

Without Docker: `pip install .`, plus cc65 and an m68k gcc from your
package manager (`apt install cc65 gcc-m68k-linux-gnu`,
`brew install cc65 m68k-elf-gcc`). `PRG32-retro doctor` says what it found.
The [tutorial](docs/tutorial.md) walks through a whole conversion,
including a game that needs an EasyFlash cartridge.

## Commands

| Command | What it does |
|---|---|
| `PRG32-retro check PROJECT` | lists the ABI functions used, flags what each machine cannot compile, predicts the C64 fit; builds nothing |
| `PRG32-retro build PROJECT [--target c64\|amiga\|host\|all]` | builds the artefacts into `dist/` |
| `PRG32-retro run PROJECT` | runs the game on the host reference runtime, writing frames (PPM) and sound events |
| `PRG32-retro doctor` | shows which compilers were found, or how to get them |

`PROJECT` is a `.c` file, a folder of `.c` files, a PRG32 Python `game.py`,
a Blocks `.json`, a RISC-V `.S` or a `.prg32` cartridge. Useful options:
`--c64-cart auto|none|easyflash`, `--c64-int 32|16`,
`--c64-compiler cc65|llvm-mos`, `--sdk PATH`, `--force` and
`--keep-work DIR`. `PRG32-retro build --help` lists them all.

## Documentation

| | |
|---|---|
| [Overview](docs/index.md) | what PRG32-retro does and what it contributes |
| [Tutorial](docs/tutorial.md) | a game on both machines in fifteen minutes |
| [Background](docs/background.md) | PRG32, the C64 and the Amiga |
| [Architecture](docs/architecture.md), [Translation](docs/translation.md) | how a project becomes an artefact |
| [C64 runtime](docs/runtime-c64.md), [Amiga runtime](docs/runtime-amiga.md) | the two machine layers, EasyFlash included |
| [ABI coverage](docs/abi-coverage.md) | all 182 functions, per machine |
| [Evaluation](docs/evaluation.md) | the corpus, the oracles, frame rates, the compiler comparison |
| [Gallery](docs/gallery.md) | a screenshot of every artefact on both machines |
| [Assessment](docs/assessment.md) | the defects of the baseline, and how each was fixed |
| [Reproducibility](docs/reproducibility.md) | rebuilding every artefact bit for bit |
| [Limitations](docs/limitations.md) | what cannot carry over, and why |
| [Licences](docs/licences.md), [References](docs/references.md) | |

## Testing and reproducibility

```bash
make verify
```

This runs the unit tests (coverage ≥ 85%), builds the whole corpus for
both machines in the pinned image, and compares every artefact's SHA-256
with `reproducibility/golden.sha256`. `make unit` runs the pure-Python tests
on the host. CI runs both on every push.

No original ROM is included or needed. The emulator tests use the MEGA65
Open ROMs and AROS ([Licences](docs/licences.md)).

## Citing

See [`CITATION.cff`](CITATION.cff).

## Licence

MIT ([`LICENSE`](LICENSE)). Files derived from PRG32 keep their MIT notice
([Licences](docs/licences.md)).
