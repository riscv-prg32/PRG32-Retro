# Evaluation

This chapter asks five questions of PRG32-retro and answers each with a
measurement that a script in `tools/` regenerates:

| | Question | Evidence |
|---|---|---|
| RQ1 | How much of the PRG32 corpus reaches each machine, and why does the rest not? | the corpus × target matrix |
| RQ2 | Is a translated program correct? | the oracles |
| RQ3 | Can the C64 fit be predicted before building? | prediction against the link, every C64 build |
| RQ4 | How fast do the games run? | frame rates in the emulators |
| RQ5 | Would another C64 compiler change the picture? | cc65 against llvm-mos |

## Corpus

The corpus is everything that can be built from the pinned PRG32 SDK
and the featured repositories (`corpus/corpus.lock`), in every language
and variant:

* **SDK games**: the 11 C games, the PRG32 Python game, and the RISC-V
  assembly versions (ASCII and graphics) of each game;
* **SDK feature demos** in C and in RISC-V assembly, one per ABI area;
* **SDK cartridges**: the larger example cartridges, among them a MOD player,
  a device demo and a performance test;
* **Construction Kit samples**: Blocks projects translated by the SDK;
* **featured repositories**: nine community games, each built from its C
  source and from its published `.prg32` binary.

`tools/build_corpus.py` builds every project for both machines with the
default options, which is what a user would get. The categories and their
discovery rules are in `corpus_projects()`.

## RQ1: what reaches each machine

![Corpus outcome per category](figures/corpus.svg)

*Figure 1. Outcome of every corpus project per category and target
(`docs/data/corpus.json`).*

*Table 1. Outcome per category. A `.crt` is an EasyFlash cartridge, built
because the program does not fit in RAM.*

| category | projects | C64 .prg | C64 .crt | C64 not built | Amiga |
|---|---:|---:|---:|---:|---:|
| SDK games, C | 11 | 9 | 2 | 0 | 11 |
| SDK games, PRG32 Python | 1 | 1 | 0 | 0 | 1 |
| SDK games, RISC-V assembly | 22 | 0 | 16 | 6 | 22 |
| SDK feature demos, C | 9 | 6 | 3 | 0 | 9 |
| SDK feature demos, RISC-V assembly | 5 | 0 | 3 | 2 | 5 |
| SDK cartridges | 8 | 0 | 4 | 4 | 8 |
| Construction Kit samples (Blocks) | 8 | 8 | 0 | 0 | 8 |
| featured repositories, C | 9 | 0 | 0 | 9 | 9 |
| featured repositories, .prg32 binaries | 9 | 0 | 0 | 9 | 9 |
| **all** | **82** | **24** | **28** | **30** | **82** |

*Table 2. Causes of the targets that were not built.*

| cause of a target not built | cells |
|---|---:|
| c64: RAM: data and drawing core exceed the C64 even with code in flash | 25 |
| c64: a function larger than an 8 KB flash bank | 3 |
| c64: 64-bit integers (cc65 has none) | 2 |

*Table 3. Every project with a target not built. The full matrix, with all
82 projects, is `docs/data/corpus.md`.*

| project | category | C64 | Amiga | cause |
|---|---|---|---|---|
| asteroids_graphics | game-asm | **skipped** | built | a function larger than an 8 KB flash bank |
| breakout_graphics | game-asm | **skipped** | built | a function larger than an 8 KB flash bank |
| platformer_ascii | game-asm | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| platformer_graphics | game-asm | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| tetris_graphics | game-asm | **skipped** | built | a function larger than an 8 KB flash bank |
| wing_commander_graphics | game-asm | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| dual_playfield_demo | feature-asm | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| scrolling_parallax_demo | feature-asm | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| devicedemo | cartridge | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| moddemo | cartridge | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| performancetest | cartridge | **skipped** | built | 64-bit integers (cc65 has none) |
| poing | cartridge | **skipped** | built | 64-bit integers (cc65 has none) |
| azzurra-s-pro-tennis-challenge | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| drumfight-napoli97 | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| entomotheparallelogramforce-napoli2010 | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| galleria2007 | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| outbun-napoli97 | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| sensationalsoccer | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| spiriti-napoli97 | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| thetrerroteconnection | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| youhavegotpizza-deluxeedition | featured | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| azzurra-s-pro-tennis-challenge_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| drumfight-napoli97_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| entomotheparallelogramforce-napoli2010_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| galleria2007_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| outbun-napoli97_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| sensationalsoccer_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| spiriti-napoli97_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| thetrerroteconnection_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |
| youhavegotpizza-deluxeedition_prg32 | featured-prg32 | **skipped** | built | RAM: data and drawing core exceed the C64 even with code in flash |

Every target that is not built is **rejected by the checker before any
build**, with the reason given above. None fails in the compiler or the
linker. This is an invariant of the corpus run: `tools/build_corpus.py`
exits with an error if any build fails, so `verify` and CI would turn red.
The causes, in order of frequency:

* **The C64's RAM.** The featured games need 95–180 KB on the C64 by the
  checker's estimate. Eight of the nine carry 17–93 KB of data (sprites,
  levels, music), which must stay in RAM even when their code moves to
  flash. Drumfight has little data, but its code's RAM stubs, its strings and
  the runtime it uses land within the estimate's 1 KB margin of the limit,
  and its cartridge link overflows by 215 bytes when forced. moddemo (a
  13.5 KB song), devicedemo and five of the recompiled assembly programs
  also stay above 28 KB of RAM as cartridges. This is the C64's capacity,
  not a defect of the translation: the same projects build for the Amiga.
* **A function larger than a flash bank.** A recompiled RISC-V program
  becomes one C function (`rv_run`) with a label per branch target. When
  that function exceeds 8 KB, it cannot be banked. Splitting the generated
  code at RISC-V function boundaries would lift this
  ([Limitations](limitations.md)).
* **64-bit integers.** `poing` and `performancetest` use `int64_t`, which
  cc65 does not have. Both build for the Amiga.

The Amiga builds every project of the corpus.

## RQ2: correctness

Translation correctness is checked by five oracles at different levels:

| Oracle | What it compares | Where |
|---|---|---|
| **build** | the checker's verdict against the outcome of the build: a project the checker accepts must link and pass the RAM check of the link map | `tools/build_corpus.py`, every corpus run |
| **differential (RISC-V)** | each C game, built once from its C source and once from the `.prg32` the upstream SDK compiles from it through the recompiler, run on the host with the same input: the CRC32 of framebuffer and palette must agree on every frame | `tools/rv_oracle.py` |
| **instruction semantics** | the decoder and assembler against GNU as encodings; the recompiled arithmetic against the RISC-V specification's edge cases (division by zero, overflow, shifts) | `tests/test_rv.py` |
| **emulator probes** | probe cartridges in VICE and FS-UAE with the free ROMs: the clock on PAL and NTSC, recolouring, persistence and the sprite cache, keyboard input, CTRL+ESC back to AmigaDOS, disk boot, the EasyFlash boot, fast-RAM placement | `tests/test_prg32retro.py`, `TestInEmulator` |
| **runs** | every SDK game, built for both machines, reaches its frame loop in the emulator and keeps presenting frames | `tools/fps.py` (a game whose frame counter does not advance has no frame rate) |

**Results.**

* *build*: in the corpus run, every one of the 134 targets the checker
  accepted (82 Amiga, 52 C64) linked and passed the link-map check. No
  build failed after an accepting verdict.
* *differential*: all 11 C games of the SDK give identical framebuffer and
  palette CRCs, from the C source and from the recompiled `.prg32`, on
  every one of 600 frames with a scripted random input after START. The
  input trace is seeded by the game's name, so the run is repeatable.
* *instruction semantics* and *emulator probes*: part of the unit test
  suite, which passes in the pinned image (`docker compose run --rm test`).
* *runs*: every SDK game built for each machine advanced its frame counter
  in the emulator (Table 5).

## RQ3: predicting the C64 fit

The checker predicts the RAM a C64 build will need from a table of the
runtime's measured module sizes and two corpus-calibrated constants
([Architecture](architecture.md#the-check-decision-flow)). For an EasyFlash
build it also predicts the part that stays in RAM. The build prints the
prediction next to the size the linker produced, and
`tools/evaluation_tables.py` collects the two for every C64 build of the
corpus.

![Fit prediction against the link](figures/fit.svg)

*Figure 2. Predicted against linked RAM use, every C64 build of the corpus
(`docs/data/fit.json`).*

*Table 4. Prediction error (predicted − linked) over the corpus's C64 builds.
The per-project values are in `docs/data/fit.md`.*

| build | n | mean error (B) | mean absolute error (B) | largest error (B) | within ±1 KB |
|---|---:|---:|---:|---:|---:|
| prg | 24 | +608 | 709 | 1208 | 23/24 |
| crt | 28 | -88 | 236 | 858 | 28/28 |
| all | 52 | +234 | 454 | 1208 | 51/52 |

The prediction decides between three outcomes (a `.prg`, a `.crt`, or a
rejection), so what matters is whether it errs on the right side of the
28,671-byte limit. The checker treats estimates within 1 KB of the limit as
uncertain: a warning for a `.prg`, a rejection for a `.crt`. Over 52 builds the mean absolute error is
454 bytes, and 51 of 52 predictions are within the margin. The
`.prg` estimate errs on the high side on average, by +608 bytes, which
is the safe direction: a game the checker accepts links. The exception is
`save_data`, predicted 1,208 bytes low at 26,583 linked bytes. It
still fits, with 2 KB to spare. No project that the checker accepted
failed to link. Of the projects it rejected for size, all but drumfight
are more than 1 KB over by the estimate. Drumfight is within the margin, and
a forced build confirms that it does not fit.

Two corrections came out of this measurement. Static data defined in a
project's own headers was not counted: moddemo keeps a 13.5 KB song in
`moddemo_song.h`, and the checker saw 9 bytes. String literals were counted
as code, so the cartridge estimate moved them to flash with the code,
although cc65 keeps them in RAM. Both have regression tests.

## RQ4: frame rates

`tools/fps.py` reads each game's own frame counter and the runtime's clock
twice, in emulated time, so the emulator's speed does not affect the
result. The C64 is a PAL C64 in VICE; the Amiga is FS-UAE's default A500
model with the AROS ROM. No input is given, so each game measures its
attract or first-level screen. PRG32 presents at most one frame per 33 ms,
which is 25 fps on a PAL display that refreshes every 20 ms.

![Frame rates](figures/fps.svg)

*Figure 3. Frame rates of the SDK games (`docs/data/fps.json`).*

*Table 5. Frames per second, PAL, no input.*

| project | amiga fps | c64 fps |
|---|---:|---:|
| asteroids | 25.0 | 25.6 |
| breakout | 25.0 | 24.6 |
| frogger | 8.3 | 1.3 |
| pacman | 25.0 | 10.0 |
| platformer | 1.2 | 0.1 |
| pong | 25.0 | 16.8 |
| pong_py | 25.0 | 16.7 |
| prg32_bounce | 10.0 | 1.6 |
| raycaster | 2.8 | 0.1 |
| space_invaders | 25.0 | 24.9 |
| tetris | 16.7 | 3.8 |
| wing_commander | 1.0 | 0.1 |

The tool reads the counters a few frames apart, so a rate has a resolution
of about ±0.5 fps. Asteroids shows 25.6 on the C64, slightly above the
ceiling, for that reason.

Six of the twelve run at the full rate on the Amiga, and three come within
the method's resolution of it on the C64:
Asteroids, Breakout and Space Invaders. They redraw little per frame, and the
C64's cell lists make a clear cost only what was drawn. Everything is slower
on the C64, whose 6510 runs at about 1 MHz against the 68000's 7 MHz and has no
32-bit arithmetic. The raycaster, which computes
every screen column per frame in 32-bit fixed point, drops to 0.1 fps on the
C64.

Platformer and Wing Commander are slow on both machines (0.1 fps on the C64
as cartridges, 1–1.2 fps on the A500). The cause is the same in both: they
call `prg32_playfield_draw_dual` every frame, and the runtime emulates the
two playfields by redrawing both 40×25 tile layers in software, 2,000 tiles
per frame, pixel by pixel when the scroll offset is not a multiple of 8. The
console does this in its framebuffer at 160 MHz. Both retro machines have
hardware for it: character mode with fine scrolling on the C64, dual
playfields and hardware scrolling on the Amiga. Mapping the playfield API to
that hardware is the largest performance gain left
([Limitations](limitations.md)).

## RQ5: cc65 against llvm-mos

`tools/c64_compilers.py` puts each SDK game's own code (not the runtime)
through the same C99 → C89 rewrite as the C64 build, with 32-bit `int`. It
compiles the result with cc65 (`-Oirs`) and with llvm-mos (`-Os` and `-O2`,
no LTO, as cc65 has none). A harness calls `init` once, then `update` and
`draw` for 30 frames in each toolchain's cycle-counting simulator (`sim65`,
`mos-sim`). The PRG32 calls are stubs, so the cycles are the game's own
logic, the part that differs between compilers.

![cc65 against llvm-mos](figures/compilers.svg)

*Figure 4. Speed-up and code size of llvm-mos relative to cc65
(`docs/data/compilers.json`).*

*Table 6. Code size of the game's own objects and cycles for `init` plus
30 frames of `update` and `draw`.*

| Project | cc65 code (B) | cc65 cycles | llvm-mos -Os code (B) | llvm-mos -Os cycles | llvm-mos -O2 code (B) | llvm-mos -O2 cycles | speed-up -O2 |
|---|---:|---:|---:|---:|---:|---:|---:|
| asteroids | 671 | 163,343 | 755 | 96,885 | 763 | 96,535 | 1.69× |
| breakout | 977 | 348,960 | 1177 | 154,040 | 1343 | 115,320 | 3.03× |
| frogger | 2708 | 1,725,165 | 2681 | 362,608 | 2923 | 271,704 | 6.35× |
| pacman | 716 | 423,095 | 826 | 149,096 | 1003 | 113,796 | 3.72× |
| platformer | 3110 | 999,401 | 3962 | 324,474 | 4601 | 305,605 | 3.27× |
| pong | 1066 | 196,406 | 1252 | 114,545 | 1256 | 114,195 | 1.72× |
| prg32_bounce | 712 | 149,238 | 879 | 98,657 | 893 | 99,143 | 1.51× |
| raycaster | 2775 | 330,224,531 | 3971 | 37,109,837 | 5910 | 37,100,601 | 8.90× |
| space_invaders | 698 | 161,607 | 750 | 97,417 | 757 | 97,097 | 1.66× |
| tetris | 1057 | 400,391 | 863 | 130,558 | 1380 | 123,368 | 3.25× |
| wing_commander | 4005 | 2,874,964 | 4768 | 388,249 | 5039 | 347,079 | 8.28× |
| pong_py | 1500 | 298,265 | 1243 | 111,534 | 1247 | 111,177 | 2.68× |

llvm-mos is faster on every game, by 1.5× to 8.9× (geometric mean 3.2×). Its
code is larger at `-Os`: geometric mean 1.11×, 0.8× to 1.4× per game. The
largest gains are on 32-bit arithmetic (the raycaster, Wing Commander,
Frogger), where cc65 calls library routines through its software stack.

cc65 remains the C64 compiler for this release. The runtime's 6502
assembly, its interrupt handler and the EasyFlash trampolines follow
cc65's calling convention and zero-page layout. Porting them is a
self-contained piece of work, and `--c64-compiler llvm-mos` is reserved for
it. At about 11% more code, llvm-mos would also move a few projects from
`.prg` to `.crt`.

## ABI coverage

All 182 functions of PRG32 ABI 1.17 exist on both machines: 30 native, 116
emulated by the shared runtime with the firmware's results, and 36
fallbacks with the firmware's behaviour on a board without the feature
(Wi-Fi, multiplayer, some sensors). The [coverage matrix](abi-coverage.md)
is generated from markers in the runtime sources, and CI fails if a
function is missing or unclassified.

![ABI coverage](figures/abi-coverage.svg)

*Figure 5. ABI functions per feature group and status.*

## Reproducibility

Two consecutive corpus runs in the pinned image produced byte-identical
artefacts: the same SHA-256 for all 240 files (`.prg`, `.d64`, `.crt`, `.adf`
and AmigaDOS executables of the 82 projects). Their SHA-256 are the golden checksums in
`reproducibility/golden.sha256`, which `verify` checks on every CI run
([Reproducibility](reproducibility.md)).

## Threats to validity

**Internal.**

* *Emulators instead of hardware.* VICE (`x64sc`) is cycle-exact for the
  C64, and FS-UAE emulates the A500 at its highest accuracy by default.
  The frame rates should therefore be close to the hardware's, but they
  have not been checked on real machines.
* *Free ROMs.* The Open ROMs and AROS differ from the originals. The
  runtime uses the KERNAL only at start-up (C64), for disk access and for
  the EasyFlash cold start, and the OS only to load and to return to the
  shell (Amiga), which limits their influence. AROS cannot boot a 512 KB
  chip-only Amiga, so that configuration is checked by computation only.
* *No input.* Frame rates are measured on each game's first screen without
  input. Gameplay screens may be slower or faster.
* *Calibration on the corpus.* The fit prediction's two constants were
  calibrated on the same corpus that RQ3 measures it on. The
  featured repositories, added after the calibration, are the closest thing
  to a held-out set.

**External.**

* *Corpus size.* The corpus is every PRG32 program that was public at the
  pinned commits. That is complete for PRG32, but small. Cartridges written
  later may use the ABI differently.
* *One compiler per machine.* Results for the C64 are for cc65. RQ5 shows
  that the choice of compiler changes speed by a factor of three.

**Construct.**

* *Building is not playing.* The build and runs oracles show that a game is
  built and running. They do not show that it is fun on a C64.
  Screenshots (`docker compose run --rm screenshots`, collected in the
  [Gallery](gallery.md)) show what each game looks like with colour clash. Whether that is acceptable is a judgment
  for the reader.
