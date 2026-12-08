#!/usr/bin/env python3
"""Compare built artefacts against the committed golden checksums.

    python3 tools/verify.py --artifacts artifacts --golden reproducibility/golden.sha256
    python3 tools/verify.py --artifacts artifacts --golden reproducibility/golden.sha256 --update

Exits non-zero when an artefact is missing, extra, or differs. --update
rewrites the golden file; do that only for a deliberate change of the
toolchain, runtime or corpus pin, and say why in the commit message
(AGENTS.md, "Regenerating golden files").
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path


def parse(text: str) -> dict[str, str]:
    out = {}
    for line in text.splitlines():
        if line.strip() and not line.startswith("#"):
            digest, name = line.split(None, 1)
            out[name.strip()] = digest
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--artifacts", required=True)
    ap.add_argument("--golden", required=True)
    ap.add_argument("--update", action="store_true")
    args = ap.parse_args(argv)
    sums = Path(args.artifacts) / "SHA256SUMS"
    if not sums.exists():
        print(f"{sums} missing: run the corpus service first", file=sys.stderr)
        return 2
    golden = Path(args.golden)
    if args.update:
        golden.parent.mkdir(parents=True, exist_ok=True)
        golden.write_text(sums.read_text())
        print(f"wrote {golden}")
        return 0
    if not golden.exists():
        print(f"{golden} missing: create it with --update", file=sys.stderr)
        return 2
    want, got = parse(golden.read_text()), parse(sums.read_text())
    bad = [f"missing  {n}" for n in sorted(set(want) - set(got))]
    bad += [f"extra    {n}" for n in sorted(set(got) - set(want))]
    bad += [f"differs  {n}" for n in sorted(set(want) & set(got)) if want[n] != got[n]]
    for line in bad:
        print(line)
    print(f"{len(want)} golden artefacts, {len(bad)} differences")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
