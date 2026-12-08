#!/usr/bin/env python3
"""Write the screenshot gallery page from the corpus matrix and the PNGs.

    python3 tools/gallery.py [--matrix docs/data/corpus.json]
                             [--screens docs/figures/screens] [--out docs/gallery.md]

The screenshots come from `tools/build_corpus.py --screenshots` (the
`screenshots` Compose service). A target that was not built shows the
checker's reason from the matrix instead of a picture.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
from evaluation_tables import CATEGORIES  # noqa: E402

NAMES = {"c64": "C64", "amiga": "Amiga"}

HEAD = """# Gallery

One screenshot per artefact of the corpus, taken by
`tools/build_corpus.py --screenshots` (`docker compose run --rm -T screenshots`)
in VICE (C64, Open ROMs) and FS-UAE (Amiga 500, AROS ROM). Each picture is
the screen after a fixed time with no input (15 million cycles, about 15 s,
on the C64; 25 s on the Amiga, 75 s for the recompiled
Sensational Soccer, which draws nothing for its first 60 s): the first screen of the game, usually its
title or attract mode. A C64 entry marked *.crt* runs as an
EasyFlash cartridge. Where a target was not built, the checker's reason is
given instead ([Evaluation](evaluation.md) explains each cause).

The pictures show colour clash and the C64's coarser palette as they are.
They show that a program starts and draws; they are not a test of
gameplay.
"""


def cell(row: dict, target: str, screens: Path, rel: str) -> str:
    if row[target] != "built":
        return f"*not built: {row.get(target + '_cause', 'unknown')}*"
    png = screens / f"{row['project']}-{target}.png"
    if not png.exists():
        return "*built; no screenshot*"
    label = " (.crt)" if target == "c64" and row.get("c64_kind") == "crt" else ""
    return f"![{row['project']} on the {NAMES[target]}]({rel}/{png.name}){label}"


def page(matrix: dict, screens: Path, rel: str) -> str:
    out = [HEAD]
    for cat, title in CATEGORIES:
        rows = [r for r in matrix["rows"] if r["category"] == cat]
        if not rows:
            continue
        out += [f"## {title}", "", "| project | Commodore 64 | Amiga |", "|---|---|---|"]
        for r in rows:
            out.append(f"| `{r['project']}` | {cell(r, 'c64', screens, rel)} | "
                       f"{cell(r, 'amiga', screens, rel)} |")
        out.append("")
    return "\n".join(out)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--matrix", default=str(ROOT / "docs" / "data" / "corpus.json"))
    ap.add_argument("--screens", default=str(ROOT / "docs" / "figures" / "screens"))
    ap.add_argument("--out", default=str(ROOT / "docs" / "gallery.md"))
    args = ap.parse_args()
    out, screens = Path(args.out), Path(args.screens)
    rel = Path(os.path.relpath(screens, out.parent)).as_posix()
    text = page(json.loads(Path(args.matrix).read_text(encoding="utf-8")), screens, rel)
    out.write_text(text, encoding="utf-8")
    print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
