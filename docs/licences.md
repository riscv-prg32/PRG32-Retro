# Licences

## PRG32-retro

PRG32-retro is released under the MIT License ([`LICENSE`](../LICENSE)). This
covers the Python package, the runtimes, the tools, the tests and this
documentation.

## Material derived from PRG32

PRG32 and its SDK are MIT-licensed (Copyright (c) 2026 PRG32 and Raffaele
Montella). PRG32-retro reuses the following, with the notice in each file:

| File | Origin |
|---|---|
| `runtime/include/prg32.h`, `prg32_abi.h`, `prg32_abi_index.h`, `prg32_audio.h`, `prg32_metrics.h`, `prg32_multiplayer.h` | interface of the firmware headers: same names, constants, layouts and signatures |
| `runtime/include/prg32_save_data.h` | copied unchanged from the SDK at the commit in `corpus/corpus.lock` |
| `runtime/common/font8.c` | the firmware's 8×8 font, converted |
| `prg32retro/abi_data.py` | generated from the SDK's `prg32_abi.json` by `tools/gen_abi.py` |

The runtime's implementations (the `common/`, `c64/`, `amiga/` and `host/`
sources) are original. Where they follow a firmware algorithm (the
platformer physics, the audio engine's voice allocation), the source comment
names the firmware file it follows.

## The corpus

The evaluation corpus is **fetched, not vendored**. `tools/fetch_corpus.py`
clones each repository in `corpus/corpus.lock` at its pinned commit when the
Docker image is built. Every repository in the lock is MIT-licensed, and its
licence travels with it. The artefacts built from the corpus (in
`artifacts/`) are derived works of those cartridges and keep their licences.
They are not committed. Only their checksums are
(`reproducibility/golden.sha256`).

## ROMs

No original Commodore ROM (KERNAL, BASIC, character generator) and no Amiga
Kickstart is included in the repository or in the Docker image, and none is
needed to build. The emulator tests use free replacements, downloaded at
image build time at pinned commits and checked against
`docker/roms.sha256`:

| ROM | Project | Licence |
|---|---|---|
| `c64/kernal_generic.rom`, `basic_generic.rom`, `chargen_openroms.rom` | MEGA65 Open ROMs | LGPL-3.0 (some BASIC parts MIT), licence file kept beside the ROMs |
| `amiga/aros-amiga-m68k-rom.bin`, `aros-amiga-m68k-ext.bin` | AROS, as packaged by Lakka/LibreELEC | AROS Public License |

Users who own original ROMs may put them in `roms-user/`. That folder is
ignored by git and mounted read-only into the container.

## Tools used, not distributed

| Tool | Licence |
|---|---|
| cc65 | zlib |
| llvm-mos and its SDK | Apache-2.0 with LLVM exceptions |
| GNU binutils and gcc (m68k, RISC-V) | GPL-3.0 (with the GCC runtime library exception) |
| VICE | GPL-2.0 |
| FS-UAE | GPL-2.0 |
| pycparser | BSD-3-Clause |
| pcpp | BSD |
| pyelftools | public domain (Unlicense) |
| coverage.py | Apache-2.0 |

The Amiga build links no compiler library: it is linked with `-nostdlib`, and
`crt0.s` and `softfp.c` supply the integer and floating-point helpers. The
C64 build links the cc65 C library (zlib licence).
