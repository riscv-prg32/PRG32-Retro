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

The resolution column names the change and the test that confirms it.
Commit hashes refer to the `retro-overhaul` branch. Two commit messages
use the brief's numbering instead of this table's: `fbfe353` says "A1"
for `char` signedness, which is A2 here.

| # | Finding | Evidence | Resolution |
|---|---|---|---|
| A1 | RGB565 sprites treat **black** as transparent; the firmware's `prg32_sprite_draw_16x16/24x24` skip **white** (`PRG32_COLOR_WHITE`) and draw black. Games with white sprite backgrounds render boxes; black sprite pixels vanish. | `prg32_sprite.c` passes `PRG32_COLOR_WHITE` as the key; baseline `rt_sprite_rgb` skips `0x0000`. | Fixed: every target keys on the colour it is given (`b740c22`, `3b45e1e`). Test: `TestHostCompat.test_white_is_transparent_black_is_drawn`. |
| A2 | `char` is signed with m68k gcc, unsigned on RISC-V and cc65 (§6.1 of the brief). | `target_amiga.CFLAGS` lacks `-funsigned-char`. | Fixed: `-funsigned-char` (`b740c22`). Test: `TestDefects.test_amiga_char_is_unsigned`, a compile-time probe that fails without the flag. |
| A3 | `prg32_platform_actor_t` would have 16-bit `int` fields under cc65, breaking `PRG32_PLATFORM_ACTOR_*_OFFSET`. | struct uses `int`; cc65 `int` is 16 bits. | Fixed: the offsets are asserted at compile time on the gcc targets (`c8b3b55`); the RISC-V thunks marshal the struct by its RV32 layout. Test: `test_rv.test_actor_layout_matches_the_abi_offsets`. |
| A4 | `prg32_buzzer_tone` blocks on the firmware, not here. | `prg32_audio.c` waits for the note; `c64.c`/`amiga.c` return at once. | Fixed: blocking by default, `--buzzer async` restores the old behaviour (`f42d71a`). Test: `TestHostCompat.test_buzzer_blocks_by_default_and_not_when_async`. |
| A5 | C64 `voice_start` re-enables interrupts unconditionally (`SEI`/`CLI`). | `c64.c`. | Fixed: `PHP`/`SEI` … `PLP` (`3b45e1e`). Test: `TestDefects.test_c64_keeps_the_interrupt_flag` audits every `SEI` in the C64 runtime's C code. |
| A6 | C64 `prg32_palette_set` does not recolour pixels already drawn. | `rt_palette_changed` only updates `cmap`. | Fixed on the Amiga (colour registers) and, where unambiguous, on the C64 (`3b45e1e`); the C64 rule is in `docs/runtime-c64.md`. Test: `TestInEmulator.test_*_recolour_persistence_and_sprite_cache` in VICE and FS-UAE. |
| A7 | Sprite caches keyed by pointer only (6 entries C64, 8 Amiga), round-robin. | `sprite_convert` in both targets. | Fixed: keyed also by a content hash, least recently used (`3b45e1e`). The C64 hash then cancelled out for periodic data and missed in-place rewrites; fixed in `3d4b1c9`. Test: as A6. |
| A8 | `prg32_ticks_ms` steps 20 ms (PAL) / 16.7 ms (NTSC). | IRQ counter. | Fixed: the raster (C64) or beam (Amiga) position fills in the milliseconds (`3b45e1e`, `b740c22`). Test: `TestInEmulator.test_clock_pal_and_ntsc` requires values between the steps (`256bf7c`). |
| A9 | NTSC display window and timing untested. | — | Tested: 20.00 ms per interrupt on PAL and 16.66 on NTSC, one interrupt per frame (`3e27524`); the Amiga renders correctly with `ntsc_mode`. Test: `TestInEmulator.test_clock_pal_and_ntsc`. |
| A10 | No Amiga keyboard; taking the keyboard without the CIA-A handshake can lock it. | `amiga.c` has no keyboard code. | Fixed: CIA-A serial handshake (`b740c22`). Test: `TestInEmulator.test_amiga_keyboard_keeps_working` types 20 keys into FS-UAE with xdotool. |
| A11 | The AmigaDOS executable never returns to the OS. | `crt0.s` ends in `bra.s 4b`. | Fixed: CTRL+ESC restores DMA, interrupts and the copper list and returns (`b740c22`). Test: `TestInEmulator.test_amiga_ctrl_esc_returns_to_amigados` runs two programs from a startup-sequence. |
| A12 | The checker is regex based: macros, aliases and function pointers to the API are missed. | `checker.py`. | Fixed: pycparser AST after preprocessing (`b72659f`). Tests: `TestChecker`. |
| A13 | C89 rewrite refuses designated initialisers and other compound literals; `_Bool`, VLAs, `static inline` in headers and declarations after `case` labels untested. | `c89.py`, tests. | Fixed: positional initialisers, `_Bool` normalised with `!!`, VLAs refused clearly (`5d83202`, `6d09304`). Tests: `TestC99Gaps`, including cc65 compiling the result and the C89 form computing what the C99 original does. |
| A14 | The Windows/macOS toolchain paths and the CI never ran. | no workflow in the repository. | CI added (`.github/workflows/ci.yml`): native matrix on three systems and two Python versions, and the Docker `verify` job. |
| A15 | `.d64` boot untested in VICE (Open ROMs and VICE drive traps). | brief §1.2. | Tested with the free ROMs: VICE's IEC device emulation needs neither KERNAL traps nor the 1541 ROM (`122e00d`). Test: `TestInEmulator.test_d64_boots_from_disk`. |
| A16 | Output determinism not checked. | no golden checksums. | `tools/verify.py`, `reproducibility/golden.sha256`; builds from another folder and another `SOURCE_DATE_EPOCH` are byte-identical (`9d0dc1b`). Tests: `TestBuilds.test_*_reproducible`. |
| A17 | Endianness: save data and struct punning differ between RISC-V/6502 (little) and 68000 (big); nothing detects it. | — | Detected: the checker warns about pointer casts to wider types and unions on the Amiga (`b72659f`). Save slots stay on the machine that wrote them, and the multiplayer calls are offline, so no data crosses byte orders (`docs/limitations.md`). |
| A18 | `sizeof(int)` and casts keep 16 bits after the `int`→`long` widening on the C64. | `c89._Widen` only rewrites declarations. | Detected: the checker warns about `sizeof(int)` on the C64 (`b72659f`). Test: `TestChecker.test_ast_sees_macros_pointers_and_hazards`. |
| A19 | The PRG32 framebuffer keeps its pixels between frames; the baseline always alternated two buffers, so a game that redraws only what changed showed each change on every other frame. | baseline `rt_present` flips on every frame. | Fixed: single-buffered until two frames in a row start with a full clear (`3b45e1e`, `b740c22`). Test: as A6 (drawn once, still on screen). |

## Defects found during the overhaul

| # | Defect | Resolution |
|---|---|---|
| B1 | ld65 accepts a negative computed BSS size, so a C64 program whose BSS ran into the C stack linked without error (wing_commander did). | `target_c64.check_fit` checks the final addresses (`484b2f9`). |
| B2 | A build rejected by that check still left its `.prg` in the output folder. | The program is removed (`9d0dc1b`). Test: `TestBuilds.test_c64_overrun_leaves_no_program`. |
| B3 | Tagged sprite pointers relied on RISC-V alignment: cc65 does not align `uint16_t` arrays, so an RGB565 sprite at an odd address was taken for a compact asset and not drawn; on m68k an asset at an address ≡ 2 (mod 4) lost bit 1. | Tags are slots of a table owned by the runtime (`5dbaf49`); the table and the compact decoder are a separate module (`aad381f`). Test: as A6 (the C64 sprite sits at an odd address). |
| B4 | A relative `--keep-work` or `--out` broke the C64 build (cl65 runs inside the work folder). | Paths are resolved first (`5f56200`). |
| B5 | The fake `stdbool.h` did not set `__bool_true_false_are_defined`, so including it before `prg32.h` defined `bool` twice under cc65. | Fixed in `5d83202`. Test: `TestC99Gaps.test_cc65_compiles_it`. |
| B6 | pycparser 3 represents array designators differently; the native CI on Python 3.13 failed. | Both forms are read (`6d09304`). |
