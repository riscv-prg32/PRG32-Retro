# Reproducibility record

## Commands

```bash
docker compose build verify          # the pinned image (docker/Dockerfile)
docker compose run --rm verify       # unit tests + corpus + checksum comparison
```

`make verify` runs the same through the `Makefile` facade. The image is
`linux/amd64` on every host; Apple Silicon runs it under emulation.

## Recorded run

| Item | Value |
|---|---|
| Date | 2026-12-08 |
| Host | Apple Silicon (arm64, 16 cores, 8 GB given to Docker), image run as linux/amd64 |
| Image build | about 10 minutes (cold cache, emulated) |
| `test` service | 17 tests, all passed, none skipped |
| `corpus` service | 12 projects; 10 built for both machines, 2 (platformer, wing_commander) refused by the checker |
| Determinism | two consecutive `corpus` runs produced byte-identical `SHA256SUMS` |
| Golden | `golden.sha256`: 40 artefacts |
| Tools | `environment.txt` |

## Files

* `golden.sha256` — SHA-256 of every artefact the `corpus` service writes;
  `tools/verify.py` fails on any missing, extra or different file.
* `environment.txt` — image digest and tool versions (`PRG32-retro doctor`
  and each compiler/emulator's own version line).

Regenerate `golden.sha256` (`tools/verify.py --update`) only for a deliberate
change of the toolchain pins, the runtime or the corpus lock, and say why in
the commit message.
