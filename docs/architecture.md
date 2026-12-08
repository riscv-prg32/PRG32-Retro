# Architecture

PRG32-retro is a Python package (`prg32retro`) that drives external
compilers, together with two C/assembly runtimes and a host reference
runtime. This chapter follows a project from source to artefact. It then
describes the modules, the layering of the runtimes and how `check` decides
what can be built.

## Pipeline

```mermaid
flowchart LR
    subgraph front[Front ends: project.py]
        C[C99 sources]
        PY[PRG32 Python] -->|SDK: prg32 python to-c| C
        BL[Blocks .json] -->|SDK: generator.ir_to_c| C
        S[RISC-V .S] -->|rv/asm.py| IMG[RV32 image]
        P32[.prg32 binary] -->|rv/prg32file.py| IMG
        IMG -->|rv/recomp.py| C
    end
    C --> CHK[checker.py<br/>AST check, fit prediction]
    CHK -->|c64| C89[c89.py<br/>C99 to C89, int widening] --> CC65[cc65] --> PRG[.prg + .d64]
    CC65 -->|too big for RAM| CART[c64_cart.py<br/>banked code] --> CRT[EasyFlash .crt]
    CHK -->|amiga| GCC[m68k gcc<br/>-funsigned-char] --> ELF[ELF] -->|target_amiga.py| ADF[.adf + HUNK exe]
    CHK -->|host| HCC[cc] --> HOST[reference build<br/>frames, audio log]
```

*Figure 1. From a project to an artefact. Every arrow is a Python module or
an external tool. The runtime is compiled with the cartridge for each
target.*

All five front ends end in C, so everything after them is shared: the
checker, the targets and the runtime. This choice is the main design
decision of the tool. RISC-V code is *lifted to C* and compiled, not
emulated at run time, because neither a 1 MHz 6502 nor a 7 MHz 68000
could interpret RV32 at a playable speed. C is also the only input every
PRG32 language can reach.

## Modules

| Module | Role |
|---|---|
| `cli.py` | `check`, `build`, `run`, `doctor`; target selection and the cartridge choice (`--c64-cart`) |
| `project.py` | finds sources and entry points; runs the Python, Blocks, assembly and `.prg32` front ends |
| `checker.py` | parses the preprocessed C with pycparser; collects the ABI calls; flags constructs each target cannot handle; predicts the C64 fit |
| `c89.py` | C99 → C89 rewrite for cc65 and `int` → `long` widening |
| `rv/asm.py` | a GNU-as-subset RISC-V assembler (pcpp-preprocessed `.S`) |
| `rv/decode.py` | RV32IMAC decoder, compressed instructions included |
| `rv/prg32file.py` | `.prg32` container reader (header, image, `AUD0` block) |
| `rv/recomp.py`, `rv/thunks.py` | static recompiler of an RV32 image to C, and the C thunks that map the ABI table onto the runtime |
| `target_c64.py` | cc65 build: runtime modules as a library, `c64.cfg`, link checks, `.prg` and `.d64` |
| `c64_cart.py` | EasyFlash build: function-per-segment rewrite, bank packing, stubs, boot bank, `.crt` |
| `d64.py` | 1541 disk image writer |
| `target_amiga.py` | gcc build, ELF reader (pyelftools), HUNK executable, trackloader `.adf` |
| `target_host.py` | host build of the same runtime, used as the reference |
| `runtime_build.py` | the module list shared by all targets, `build_config.c` (audio block, buzzer mode) |
| `toolchain.py` | locates cc65 and an m68k gcc on every OS; `doctor` |
| `abi_data.py` | the ABI table, generated from upstream `prg32_abi.json` by `tools/gen_abi.py` |
| `c64_sizes.json` | measured sizes of the C64 runtime modules (`tools/c64_sizes.py`) |

The package needs only pure-Python dependencies: pycparser, pcpp and
pyelftools. External programs are the compilers and, for tests, the
emulators. This is why the same build runs on Linux, macOS and Windows.

## Runtime layering

```mermaid
flowchart TB
    G[cartridge code] --> H[prg32.h: the 182 ABI functions]
    H --> COM[common/*.c<br/>portable: text, sprites, tiles, audio engine,<br/>saves, scores, network fallbacks, metrics]
    COM --> RT[rt.h: about 30 machine primitives<br/>rt_clear, rt_rect, rt_glyph, rt_voice_*, rt_present, ...]
    RT --> C64[c64/: c64.c, c64_draw.s, c64_irq.s, c64_store.c]
    RT --> AMI[amiga/: amiga.c, crt0.s, bootblock.s, softfp.c]
    RT --> HOST[host/host.c: PPM frames, audio log]
```

*Figure 2. Runtime layering. The common layer implements the ABI in terms of
a small set of machine primitives (`common/rt.h`). Each machine provides
the primitives.*

The common layer is plain C89 that builds with cc65, m68k gcc and the host
compiler. It holds everything whose result is defined by the firmware rather
than by the hardware: text layout, sprite decoding, tile maps and
playfields, the platformer physics, the audio engine's voice allocation and
mixing decisions, save slots, score tables, multiplayer and Wi-Fi fallbacks,
and the metrics API. The machine layer is about 30 primitives: draw a
rectangle in a palette index, draw a glyph, present a frame, start a voice,
read the joystick, read and write persistent storage, and a few more. Two
consequences follow:

* **Same results everywhere.** A host build (`PRG32-retro run`) executes
  the same common code and writes every frame as a PPM image and every
  sound as a log line. It is the reference for the differential oracle of
  the RISC-V recompiler ([Evaluation](evaluation.md)).
* **Optional modules cost nothing.** On the C64 the common modules form an
  `ar65` library, so the linker takes only those a cartridge calls. Each
  definition carries an `@abi native|emulated|fallback` marker, from which
  `tools/abi_coverage.py` generates the [coverage matrix](abi-coverage.md).

## The `check` decision flow

```mermaid
flowchart TD
    A[preprocess with pcpp,<br/>runtime headers] --> B{pycparser parses?}
    B -- no --> T[token scan fallback<br/>warning: checked by token scan only]
    B -- yes --> D[walk the AST:<br/>ABI calls, address-taken API,<br/>libc calls, 64-bit, float,<br/>type punning, entry points]
    D --> E{C64: int64 / float?}
    E -- yes --> X1[c64: error]
    E -- no --> F[estimate RAM:<br/>runtime modules + libc + code + data]
    F --> G{fits below $7800?}
    G -- yes --> OK1[c64: .prg]
    G -- "within ±1 KB" --> W[c64: warning, may not fit]
    G -- no --> H{fits with code in flash?}
    H -- yes --> CRT[c64: warning, EasyFlash .crt]
    H -- no --> X2[c64: error, bytes over]
    D --> AM[amiga: errors only for missing ABI<br/>or entry points]
```

*Figure 3. How `check` reaches a verdict per target. `build` uses the same
report and skips a target whose verdict is an error, unless `--force` is
given.*

The checker parses the *preprocessed* C, so macros, typedef aliases and
function pointers to the API are seen as the compiler sees them. This
replaced the regular-expression scan of the baseline (finding A12 in the
[assessment](assessment.md)). It records:

* every call of, or reference to, an ABI function, with the transitive
  closure of the runtime modules those calls need;
* the size of each global variable, laid out with each target's type sizes;
* the number of AST nodes in function bodies (a proxy for code size);
* constructs one target cannot compile: 64-bit integers and floating
  point under cc65, and type punning whose result depends on byte order.

The C64 fit is predicted from `c64_sizes.json`, a table measured from the
runtime's object files with `od65`. For each module it records the bytes in
RAM, the bytes of code that could move to flash, the number of functions
and the other modules it imports. Two constants for the cartridge's own code
(5.5 bytes per AST node) and the cc65 library (2800 bytes) were calibrated
on the corpus. CI fails when the table no longer matches the runtime
(`tools/c64_sizes.py --check`). [Evaluation](evaluation.md) reports how
accurate the prediction is.
