# Assessment of PRG32-retro before the overhaul

This document records the state of PRG32-retro at commit `c227f37` (the
baseline imported into version control), measured against the goal of
translating *any* PRG32 project into a Commodore 64 or Amiga executable. Each
finding names its evidence; the resolution column is filled in as the
corresponding change lands, so the page doubles as a change log of the
overhaul.

## Method

The baseline was read in full (Python package, both runtimes, tests and
tools) and compared with the PRG32 firmware at commit
`79428bb52853ee7a5296c8b1eea1cf2517a73e3b`, which is also the pin in
`corpus/corpus.lock`. The authoritative list of cartridge-visible functions is
that commit's `prg32/abi/prg32_abi.json` (ABI 1.17, 182 functions); the
semantics were taken from the firmware sources in `components/prg32/`.
The unit suite was run on macOS 15 (arm64) with Python 3.12: 17 tests, 14
passed and 3 skipped because neither cc65 nor an m68k gcc was installed on
the host. Toolchain-dependent evidence is collected inside the pinned image
(`docker/Dockerfile`).

## Coverage of the cartridge ABI

The baseline runtime header declares 24 of the 182 ABI functions. By feature
group of `prg32_abi.json`:

| Feature group | Functions | Declared at baseline |
|---|---:|---:|
| core | 55 | 11 |
| graphics | 5 | 5 |
| sprites | 11 | 5 |
| audio | 21 | 3 |
| audio_buses, _handles, _mix, _mod, _schedule, _voices | 28 | 0 |
| tilemap | 19 | 0 |
| platformer | 5 | 0 |
| keyboard | 4 | 0 |
| saves | 7 | 0 |
| metrics | 9 | 0 |
| wifi | 6 | 0 |
| multiplayer | 10 | 0 |
| read_key, read_mouse | 2 | 0 |

(`docs/abi-coverage.md` is the generated, per-function version of this table.)

## Input paths

| Project kind | Baseline behaviour |
|---|---|
| C cartridge | supported (C99 rewritten to C89 for cc65) |
| PRG32 Python | supported through the SDK's `python to-c` |
| Blocks IR (Construction Kit) | not recognised |
| RISC-V assembly (`.S`) | refused by `project.py` with "not supported yet" |
| Binary `.prg32` | not recognised |

## Findings

| # | Finding | Evidence | Resolution |
|---|---|---|---|
| A1 | RGB565 sprites treat **black** as transparent; the firmware's `prg32_sprite_draw_16x16/24x24` skip **white** (`PRG32_COLOR_WHITE`) and draw black. Games with white sprite backgrounds render boxes; black sprite pixels vanish. | `prg32_sprite.c` passes `PRG32_COLOR_WHITE` as the key; baseline `rt_sprite_rgb` skips `0x0000`. | open |
| A2 | `char` is signed with m68k gcc, unsigned on RISC-V and cc65 (§6.1 of the brief). | `target_amiga.CFLAGS` lacks `-funsigned-char`. | open |
| A3 | `prg32_platform_actor_t` would have 16-bit `int` fields under cc65, breaking `PRG32_PLATFORM_ACTOR_*_OFFSET`. | struct uses `int`; cc65 `int` is 16 bits. | open |
| A4 | `prg32_buzzer_tone` blocks on the firmware, not here. | `prg32_audio.c` waits for the note; `c64.c`/`amiga.c` return at once. | open |
| A5 | C64 `voice_start` re-enables interrupts unconditionally (`SEI`/`CLI`). | `c64.c`. | open |
| A6 | C64 `prg32_palette_set` does not recolour pixels already drawn. | `rt_palette_changed` only updates `cmap`. | open |
| A7 | Sprite caches keyed by pointer only (6 entries C64, 8 Amiga), round-robin. | `sprite_convert` in both targets. | open |
| A8 | `prg32_ticks_ms` steps 20 ms (PAL) / 16.7 ms (NTSC). | IRQ counter. | open |
| A9 | NTSC display window and timing untested. | — | open |
| A10 | No Amiga keyboard; taking the keyboard without the CIA-A handshake can lock it. | `amiga.c` has no keyboard code. | open |
| A11 | The AmigaDOS executable never returns to the OS. | `crt0.s` ends in `bra.s 4b`. | open |
| A12 | The checker is regex based: macros, aliases and function pointers to the API are missed. | `checker.py`. | open |
| A13 | C89 rewrite refuses designated initialisers and other compound literals; `_Bool`, VLAs, `static inline` in headers and declarations after `case` labels untested. | `c89.py`, tests. | open |
| A14 | The Windows/macOS toolchain paths and the CI never ran. | no workflow in the repository. | CI added (`.github/workflows/ci.yml`) |
| A15 | `.d64` boot untested in VICE (Open ROMs and VICE drive traps). | brief §1.2. | open |
| A16 | Output determinism not checked. | no golden checksums. | `tools/verify.py`, `reproducibility/golden.sha256` |
| A17 | Endianness: save data and struct punning differ between RISC-V/6502 (little) and 68000 (big); nothing detects it. | — | open |
| A18 | `sizeof(int)` and casts keep 16 bits after the `int`→`long` widening on the C64. | `c89._Widen` only rewrites declarations. | open |
