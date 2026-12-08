#!/usr/bin/env python3
"""Build the evaluation corpus for both machines and write SHA256SUMS.

    python3 tools/build_corpus.py --out artifacts [--corpus DIR] [--screenshots DIR]

The corpus root defaults to $PRG32_CORPUS (the pinned checkouts fetched by
tools/fetch_corpus.py). Every project is built with `PRG32-retro build`; the
outcome of each (built, skipped by the checker, failed) is written to
OUT/results.json and the artefacts' SHA-256 to OUT/SHA256SUMS, sorted, so
two runs can be compared byte for byte.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))


def projects(corpus: Path):
    """(name, path, extra args) for every corpus project PRG32-retro accepts today."""
    sdk = corpus / "PRG32"
    for game in sorted((sdk / "examples" / "games").glob("*/c")):
        yield game.parent.name, game, []
    for py in sorted((sdk / "examples" / "games").glob("*/python/game.py")):
        yield py.parent.parent.name + "_py", py, ["--sdk", str(sdk)]


# Entry prefixes the projects' own build scripts pass (several cartridges
# define more than one <prefix>_init/_update/_draw triple).
ENTRY_PREFIX = {"Galleria2007": "galleria2007"}
FEATURED = ("Azzurra-s-Pro-Tennis-Challenge", "Drumfight-napoli97", "EntomoTheParallelogramForce-napoli2010",
            "Galleria2007", "Outbun-napoli97", "SensationalSoccer", "TheTrerroteConnection",
            "YouHaveGotPizza-DeluxeEdition", "spiriti-napoli97")


def corpus_projects(corpus: Path):
    """(category, name, path, extra args) for the whole corpus of brief 5.1:
    the SDK's games in every language variant, its feature examples and
    cartridges, the featured games from source and as published .prg32
    binaries, and the Construction Kit's Blocks examples."""
    sdk = corpus / "PRG32"
    games = sdk / "examples" / "games"
    for name, path, extra in projects(corpus):
        yield ("game-c" if not name.endswith("_py") else "game-python"), name, path, extra
    for variant in ("ascii", "graphics"):
        for s in sorted(games.glob(f"*/{variant}/game.S")):
            yield "game-asm", f"{s.parent.parent.name}_{variant}", s, []
    for feat in sorted(p for p in (sdk / "examples" / "features").iterdir() if p.is_dir()):
        if (feat / "c").is_dir():
            yield "feature", feat.name, feat / "c", []
        for s in sorted(feat.glob("*.S")):
            yield "feature-asm", f"{feat.name}_{s.stem}", s, []
    for cart in sorted(p for p in (sdk / "cartridges").iterdir() if p.is_dir()):
        src = cart / "src" if (cart / "src").is_dir() else cart
        if any(src.glob("*.c")):
            yield "cartridge", cart.name, src, []
    for repo in FEATURED:
        root = corpus / repo
        if not root.is_dir():
            continue
        src = root / "src" if (root / "src").is_dir() else root
        if any(src.glob("*.c")):
            extra = ["--entry-prefix", ENTRY_PREFIX[repo]] if repo in ENTRY_PREFIX else []
            yield "featured", repo.lower(), src, extra
        bins = sorted(root.rglob("*-qemu.prg32"))
        bins = [b for b in bins if "-en-" in b.name] or bins
        if bins:
            yield "featured-prg32", repo.lower() + "_prg32", bins[0], []
    kit = corpus / "PRG32-Construction-Kit" / "examples"
    from prg32retro.project import _is_blocks
    for j in sorted(kit.rglob("*.json")):
        if _is_blocks(j):
            yield "blocks", "blk_" + j.name.split(".")[0], j, ["--sdk", str(sdk)]


def build(name: str, path: Path, extra: list[str], out: Path) -> dict:
    cmd = [sys.executable, "-m", "prg32retro", "build", str(path), "--name", name,
           "--out", str(out), *extra]
    run = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True,
                         env=dict(os.environ, PYTHONPATH=str(ROOT)))
    result = {"project": name, "exit": run.returncode, "targets": {}, "notes": []}
    for line in (run.stdout + run.stderr).splitlines():
        for t in ("c64", "amiga"):
            if line.startswith(t + ":"):
                if " built " in line:
                    result["targets"][t] = "built"
                    m = re.search(r"\((\d+) bytes\) of \$8000; predicted about (\d+)", line)
                    if t == "c64" and m:      # the fit prediction against the link
                        result["c64_ram"] = {"used": int(m[1]), "predicted": int(m[2]),
                                             "crt": ".crt" in line}
                elif "skipped" in line:
                    result["targets"][t] = "skipped"
                elif "build failed" in line:
                    result["targets"][t] = "failed"
                if " error: " in line or "build failed" in line or "skipped" in line:
                    result["notes"].append(line[:300])
    if not result["targets"]:              # the project itself could not be loaded
        result["targets"] = {"c64": "failed", "amiga": "failed"}
        result["notes"] = [l[:300] for l in (run.stderr or run.stdout).strip().splitlines()[-3:]]
    return result


def sha256sums(out: Path) -> str:
    lines = []
    for f in sorted(p for p in out.rglob("*") if p.is_file()
                    and p.name not in ("SHA256SUMS", "results.json")):
        lines.append(f"{hashlib.sha256(f.read_bytes()).hexdigest()}  {f.relative_to(out).as_posix()}")
    return "\n".join(lines) + "\n"



# Artefacts whose first screen comes later than the screenshot's default
# time. The recompiled Sensational Soccer sets up its pitch for about 60 s on
# an A500 before it draws anything (measured in FS-UAE).
SLOW_START = {"sensationalsoccer_prg32-amiga.adf": ["--seconds", "75"]}

def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", default="artifacts")
    ap.add_argument("--corpus", default=os.environ.get("PRG32_CORPUS", "corpus-checkout"))
    ap.add_argument("--screenshots", help="also capture emulator screenshots into this folder")
    ap.add_argument("--scope", choices=["all", "games"], default="all",
                    help="the whole corpus of brief 5.1 (default) or the SDK's C and Python games")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    args = ap.parse_args(argv)
    out, corpus = Path(args.out).resolve(), Path(args.corpus).resolve()
    out.mkdir(parents=True, exist_ok=True)
    todo = (list(corpus_projects(corpus)) if args.scope == "all"
            else [("game-c", n, p, e) for n, p, e in projects(corpus)])
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        results = list(pool.map(lambda t: dict(build(t[1], t[2], t[3], out), category=t[0]), todo))
    for r in results:
        print(f"{r['category']:15} {r['project']:40} "
              + "  ".join(f"{t}={s}" for t, s in sorted(r["targets"].items())))
    (out / "results.json").write_text(json.dumps(results, indent=1, sort_keys=True) + "\n")
    (out / "SHA256SUMS").write_text(sha256sums(out))
    if args.screenshots:
        shots = Path(args.screenshots)
        shots.mkdir(parents=True, exist_ok=True)
        roms = os.environ.get("PRG32_RETRO_ROMS")
        for img in (sorted(out.glob("*-c64.prg")) + sorted(out.glob("*-c64.crt"))
                    + sorted(out.glob("*-amiga.adf"))):
            sub = "amiga" if img.suffix == ".adf" else "c64"
            cmd = [sys.executable, str(ROOT / "tools" / "screenshot.py"), str(img),
                   str(shots / (img.stem + ".png"))]
            if roms:
                cmd += ["--roms", str(Path(roms) / sub)]
            if img.name in SLOW_START:
                cmd += SLOW_START[img.name]
            subprocess.run(cmd, cwd=ROOT)
    # Every target of every project must be built or rejected by the checker.
    return 1 if any(s == "failed" for r in results for s in r["targets"].values()) else 0


if __name__ == "__main__":
    sys.exit(main())
