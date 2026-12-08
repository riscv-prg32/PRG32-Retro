# PRG32-retro agent instructions

PRG32-retro translates PRG32 cartridges to the Commodore 64 and the Amiga.
It is an academic software artefact. Its claims are backed by tests and by
reproducible measurements, so a change is finished only when its evidence
is too.

## Ground rules

* **No original ROMs.** Never add a Commodore KERNAL/BASIC/character ROM or an
  Amiga Kickstart to the repository, the image or a test fixture. The free
  replacements (Open ROMs, AROS) are downloaded at image build time and
  pinned in `docker/roms.sha256`. A user's own ROMs go in `roms-user/`
  (ignored by git).
* **Fetch the corpus, don't vendor it.** External cartridges are listed in
  `corpus/corpus.lock` and cloned by `tools/fetch_corpus.py`. Copying a
  single MIT-licensed header is acceptable when the build needs it. Keep
  its notice and say where it came from (see
  `runtime/include/prg32_save_data.h`).
* **Keep the CLI backward compatible.** New options get defaults that
  preserve the old behaviour, or a behaviour the old one could not reach
  (`--c64-cart auto` builds a `.crt` only where a `.prg` would fail).
* **Never push to `main` or to upstream PRG32.** Work on a branch, and open a
  pull request only when asked.
* **Small conventional commits** (`feat(c64): …`, `fix(checker): …`,
  `docs: …`, `test: …`), each with the reason in its body.

## Where things are

| Path | What |
|---|---|
| `prg32retro/` | the package: CLI, checker, front ends, targets ([Architecture](docs/architecture.md)) |
| `prg32retro/runtime/common/` | the ABI in portable C89, on top of `rt.h` |
| `prg32retro/runtime/{c64,amiga,host}/` | the machine primitives |
| `prg32retro/rv/` | RISC-V assembler, decoder, `.prg32` reader, recompiler |
| `tests/` | unit and integration tests; `tests/carts/` are probe cartridges |
| `tools/` | corpus build, oracles, measurements, figures, generators |
| `docs/` | the documentation; `docs/figures/` and `docs/data/` are generated |
| `reproducibility/` | golden checksums and the record of the last verified run |

## Before you change something

* **Runtime C** must stay C89 that cc65, m68k gcc and the host compiler
  all accept. Mark each ABI definition with `@abi native|emulated|fallback`.
  `tools/abi_coverage.py --check` fails CI otherwise.
* **C64 runtime size.** After any change to a C64 runtime module, run
  `tools/c64_sizes.py` in the image and commit `prg32retro/c64_sizes.json`.
  CI fails when the table is stale (`--check`), because the fit prediction
  depends on it.
* **Amiga chip RAM.** Keep `CHIP_BYTES` in `target_amiga.py` in step with
  `rt_chip_bytes` in `runtime/amiga/amiga.c`.
* **Generated files.** Don't edit `abi_data.py`, `c64_tables.c`,
  `c64_sizes.json`, `docs/abi-coverage.md`, `docs/figures/*.svg` or
  `docs/data/*` by hand. Rerun their generator.

## Checking your work

```bash
docker compose run --rm -T test       # unit tests with coverage (≥ 85%)
docker compose run --rm -T corpus     # every corpus project, both machines
docker compose run --rm -T verify     # tests + corpus + golden checksums
```

`make unit` runs the pure-Python tests on the host without Docker. Tests
that need cc65, m68k gcc, VICE or FS-UAE skip themselves when the tool is
missing. Run the full suite in the image before you claim a change works.

A fix to a defect gets a test that fails without the fix. A change to what
the corpus builds updates the evaluation tables
([Evaluation](docs/evaluation.md)). If artefacts change on purpose,
regenerate `reproducibility/golden.sha256` with `tools/verify.py --update`.
Do this only after two consecutive `corpus` runs give identical checksums,
and give the reason in the commit message.

## Writing

The documentation is written for readers who know C but not necessarily the
6502 or the 68000. Prefer short sentences, measured numbers with their
source, and an explicit "inherent" or "implementation" for every
limitation. Don't describe a feature as supported until a test or a corpus
result shows it.
