# Translation

Every PRG32 language ends up as C before it meets a retro compiler. This
chapter covers what each front end does and the C rewrites the targets need.
It also covers what cannot be translated, and why.

| Input | Front end | Output |
|---|---|---|
| C99 (`*.c`, `*.h`) | `project.py` finds the sources and the entry prefix | the sources themselves |
| PRG32 Python (`*.py`) | the SDK's `prg32 python to-c` | one `.c` file |
| Blocks / game IR (`*.json`) | the SDK's `generator.ir_to_c` | one `.c` file |
| RISC-V assembly (`*.S`) | `rv/asm.py`, then `rv/recomp.py` | `rvgame.c` |
| binary cartridge (`*.prg32`) | `rv/prg32file.py`, then `rv/recomp.py` | `rvgame.c`, plus its `AUD0` audio block |

## Finding a project

`project.load` accepts a folder, a file or a `.prg32`. In a folder it reads
every `.c` under `src/` (or the folder itself). It finds the entry prefix
from the `<prefix>_init`, `<prefix>_update` and `<prefix>_draw` definitions,
the same convention the SDK's builder uses. A `.c` file that another source
`#include`s is not compiled on its own: some corpus games (blackjack)
include a helper `.c` and would otherwise link its functions twice. If
the prefix is ambiguous, `--entry-prefix` chooses it.

## PRG32 Python and Blocks

Both are translated by the pinned SDK itself, so PRG32-retro never
re-implements their semantics. The SDK is passed with `--sdk` or the
`PRG32_SDK` environment variable. The Docker image pins it at the commit in
`corpus/corpus.lock`. The resulting C is ordinary cartridge C and goes
through the same checker and targets as hand-written C.

## C99 → C89 for cc65

cc65 2.19 implements C89 with a few extensions, while the PRG32 corpus is
written in C99. `c89.py` preprocesses each source with pcpp against
cc65-sized standard headers and parses it with pycparser. It then rewrites
the tree and prints one self-contained translation unit:

| C99 construct | Rewrite |
|---|---|
| `for (int i = 0; …)` | `{ int i = 0; for (; …) }` |
| declaration after a statement | a nested block from that declaration to the end of the enclosing one |
| designated initializers `{ .x = 1, [3] = 2 }` | positional initializers, with zeros in the gaps, for nested structures and arrays too |
| compound literals `(T){…}` | a temporary declared in a new block |
| `_Bool` / `bool` | `unsigned char`, with every store normalised with `!!` (declarations, assignments, returns, arguments) |
| `int` and `unsigned` in the cartridge's code | `long` and `unsigned long` (see below) |
| a cartridge-defined `memset`, `abs`, … | renamed `cart_memset`, … with its uses, so it does not clash with cc65's library |
| `__attribute__((…))`, `__extension__`, `restrict`, `__inline` | removed, or replaced by their C89 meaning |

### 32-bit `int`

On RISC-V, `int` is 32 bits, while cc65 makes it 16 bits. A cartridge that
counts a score past 32767, or multiplies two coordinates, gets a different
result under cc65. With `--c64-int 32`, the default, `c89.py` widens every
`int`, `signed` and `unsigned` (with or without `int`) in the cartridge's
own code to `long` or `unsigned long`, so the arithmetic is the RISC-V arithmetic. "The cartridge's own
code" means every file except the PRG32 runtime headers and the C library
headers. Its own headers and any `.c` file it includes are widened with
it, so a prototype and the pointer passed to it keep matching. `--c64-int 16`
skips the widening: faster, because the 6510 has no 32-bit arithmetic, but
it can overflow. The checker warns about constants above 65535 without an `L`
suffix in both modes.

### What is refused

64-bit integers (`long long`, `int64_t`) and floating point do not exist in
cc65. The checker reports them as C64 errors with their line numbers
before any build, and the Amiga build is unaffected (gcc has both, and
`softfp.c` supplies the soft-float library on the 68000). Variable-length
arrays have no C89 form and are refused with their line number.

## The Amiga needs no rewrite

m68k gcc compiles C99 directly, with 32-bit `int` as on RISC-V. Two flags
keep the semantics of the console: `-funsigned-char` (plain `char` is
unsigned on RISC-V) and `-fwrapv` (signed overflow wraps around). Two more
keep the code legal on a 68000, which raises an address error on a word or
long access at an odd address, where a 68020 does not. They are
`-mstrict-align` and `-fno-store-merging`. Without the second, gcc 13 merges
`p->b = 0; p->c = 0;` on a structure of chars into `clr.w 1(a0)`. This
stopped six corpus games on an A500, while they ran on an A1200. Byte order is the one real
difference. The 68000 is big-endian, so the checker flags unions and
pointer casts that reinterpret bytes (finding 6.2 of the
[assessment](assessment.md)). The runtime converts RGB565 sprite data,
`AUD0` blocks and save files at the boundary.

## RISC-V assembly and `.prg32` binaries

Neither a 1 MHz 6510 nor a 7 MHz 68000 can interpret RV32 instructions at a
playable frame rate. RISC-V code is therefore *statically recompiled* to C.

```mermaid
flowchart LR
    S[.S source] -->|pcpp| A[rv/asm.py<br/>GNU-as subset] --> I[RV32 image<br/>at 0x40800000]
    P[.prg32] -->|rv/prg32file.py<br/>header v2, CRC, relocs| I
    I --> D[rv/decode.py<br/>RV32IMAC, C expanded]
    D --> R[rv/recomp.py<br/>recursive traversal,<br/>labels, dispatch]
    R --> T[rv/thunks.py<br/>ABI table → runtime calls]
    T --> C[rvgame.c]
```

*Figure 1. The RISC-V path. An assembly source and the `.prg32` built from it
become the same image and are recompiled by the same code.*

**Assembler.** `rv/asm.py` implements the subset of GNU as that PRG32
cartridges use: every RV32I and M instruction, the pseudo-instructions of
the RISC-V assembly manual, `%hi`/`%lo`/`%pcrel_*`, numeric local labels
and the usual directives. It lays out text, rodata, data and bss from
`0x40800000` as the upstream builder does. Calls to undefined `prg32_*`
functions get the same ABI stubs the upstream portable builder emits. Its
encodings are tested against GNU as (`tests/test_rv.py`).

**Decoder.** `rv/decode.py` decodes RV32IMAC plus Zicsr and Zifencei.
Compressed instructions are expanded to their base form, so the code
generator sees a single instruction set.

**Recompiler.** `rv/recomp.py` discovers code by recursive traversal from
the three entry points, because a payload mixes code and data. Address
constants built with `auipc`/`lui`+`addi` that land in the image are
explored speculatively as possible function pointers. The generated C keeps
the machine state explicit:

* `x1`…`x31` as 32-bit variables; `x0` reads as zero;
* `rv_mem`, the cartridge's memory, little-endian as on the core, followed by
  the stack;
* a label for every branch target. Computed jumps (returns, function
  pointers) go through a dispatch over every address that can be such a
  target; an unknown target stops the cartridge with a message.

Arithmetic follows the RISC-V specification, not C: 32-bit wrap-around,
shift amounts masked to five bits, division by zero giving all ones, and
`INT32_MIN / -1` giving `INT32_MIN`. `mulh*` is computed from 16-bit pieces,
because cc65 has no 64-bit type. Self-modifying code and `fence.i` are
refused.

**Thunks.** A recompiled cartridge calls the ABI through
`__prg32_abi->fn[i]`. `rv/thunks.py` generates one C thunk per imported
function. The thunk reads `a0`…`a7`, converts them to the runtime's
argument types and writes the result back:

* integers are cast and sign-extended;
* byte buffers point into `rv_mem`;
* 16-bit arrays (sprites, palettes) point into `rv_mem` on little-endian
  targets and into a halfword-swapped shadow (`rv_sw16`) on the 68000;
* structures are copied field by field between the RV32 ILP32 layout and
  the target's own layout. The ILP32 layout is computed from the runtime
  headers with pycparser. Pointer members are translated both ways, so a
  pointer the runtime keeps (an animation's frames) stays valid.

**Oracle.** `tools/rv_oracle.py` is a differential test. For each C game,
the upstream SDK builds a `.prg32` with a RISC-V gcc, and PRG32-retro builds
two host programs: one from the C source and one from the `.prg32` through
the recompiler. Both run with the same scripted input, and the CRC32 of
framebuffer and palette must agree on every frame. The decoder and the
assembler are also tested against the encodings of GNU as.

A recompiled cartridge is larger than its C original, because every
register is a variable and every memory access is a byte-order-explicit
load or store. On the C64 the featured `.prg32` cartridges therefore end up
as EasyFlash builds or exceed even that ([Limitations](limitations.md)).
