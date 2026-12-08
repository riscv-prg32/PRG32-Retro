# Reproducibility

Every number and artefact in this documentation can be regenerated from the
repository with one command. Every artefact is byte-for-byte identical
across runs and across hosts.

```bash
docker compose build verify
docker compose run --rm verify
```

`verify` runs the unit tests, builds the whole corpus for both machines
and compares the SHA-256 of every artefact with
`reproducibility/golden.sha256`. Any missing, extra or different file fails
the run. `make verify` is the same through the `Makefile` facade.

## What is pinned

| Layer | Pin | Where |
|---|---|---|
| base image | `ubuntu:24.04` by digest | `docker/Dockerfile` |
| system packages | exact versions from `snapshot.ubuntu.com` at a fixed date; the build fails on any mismatch | `docker/apt-versions.txt` |
| cc65, m68k gcc, RISC-V gcc, VICE, FS-UAE | Ubuntu packages, pinned above | `docker/apt-versions.txt` |
| llvm-mos SDK | release tag and SHA-256 of the tarball | `docker/Dockerfile` |
| free ROMs | Open ROMs (C64) and AROS (Amiga) at fixed commits, checked by SHA-256 | `docker/roms.sha256` |
| Python packages | hashes, installed with `--require-hashes` | `requirements.lock` |
| corpus | each repository at a fixed commit, fetched at image build time | `corpus/corpus.lock` |
| time | `SOURCE_DATE_EPOCH=1764547200`, `PYTHONHASHSEED=0` | `compose.yaml` |

The image is built for `linux/amd64` everywhere. Apple Silicon runs it under
emulation, so its checksums are those of an x86-64 Linux host.

## Sources of non-determinism that were removed

* **Timestamps.** The `.d64`, `.adf` and `.crt` writers store no dates,
  and cc65 and the GNU tools write none without debug options.
* **Paths.** pcpp records absolute file names in `#line` markers, but they
  reach no artefact: neither cc65 nor gcc is run with debug information, and
  the Amiga image is taken from the ELF sections, not its symbol table.
* **Ordering.** Module lists, bank packing and the corpus list are sorted.
  Bank packing (first-fit decreasing) breaks ties by name.
* **Parallel builds.** `tools/build_corpus.py --jobs N` builds projects in
  parallel. Each build has its own work folder, and the runtime's sources
  are compiled with an explicit output path, never next to the source.

## The services

| Service | Runs |
|---|---|
| `test` | the unit tests with coverage |
| `corpus` | `tools/build_corpus.py`: every corpus project, both machines, into `artifacts/` with a `results.json` and `SHA256SUMS` |
| `screenshots` | the corpus in VICE and FS-UAE with the free ROMs, one PNG per artefact in `docs/figures/screens/`, and `docs/gallery.md` from them (`tools/gallery.py`) |
| `verify` | `test`, then `corpus`, then `tools/verify.py` against the golden checksums |
| `dev` | a shell in the image |

The measurement scripts run in the `dev` service:

```bash
docker compose run --rm dev python3 tools/fps.py --out artifacts/fps
docker compose run --rm dev python3 tools/c64_compilers.py --out docs/data
docker compose run --rm dev python3 tools/figures.py
```

## ROMs

No original Commodore or Amiga ROM is in the repository or the image. The
emulators run with free replacements: the MEGA65 Open ROMs for the C64 and
AROS for the Amiga. Some behaviour differs from the originals. In
particular, AROS needs more than 512 KB of chip RAM to boot
([Limitations](limitations.md)). If you own original ROMs, put them in
`roms-user/` (mounted read-only at `/roms-user`, ignored by git) to run the
artefacts against them by hand. `tools/screenshot.py` and `tools/fps.py`
take the ROM folder with `--roms`. The tests and the golden
checksums use only the free ROMs.

## Updating the golden checksums

Run `tools/verify.py --update` only after a deliberate change to the
toolchain pins, the runtime or the corpus lock, and only when two
consecutive `corpus` runs give identical `SHA256SUMS`. Say why in the
commit message. The record of the last run is in
[`reproducibility/README.md`](../reproducibility/README.md).
