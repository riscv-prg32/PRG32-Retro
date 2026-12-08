#!/usr/bin/env python3
"""Build every example game of a PRG32 checkout for the C64 and the Amiga.

    python3 tools/build_examples.py /path/to/prg32 [out-dir]
"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent


def run(args, name):
    out = subprocess.run([sys.executable, "-m", "prg32retro", "build", *args],
                         cwd=HERE, capture_output=True, text=True)
    results = [line.split(" (")[0] for line in (out.stdout + out.stderr).splitlines()
               if line.startswith(("c64:", "amiga:")) and
               any(w in line for w in ("built", "skipped", "build failed"))]
    print(f"{name:16} " + "  ".join(r.replace(str(Path(args[args.index('--out') + 1])) + "/", "")
                                    for r in results))
    return out.returncode == 0


def main() -> int:
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    sdk = Path(sys.argv[1]).resolve()
    out = Path(sys.argv[2] if len(sys.argv) > 2 else "dist").resolve()
    ok = True
    for game in sorted((sdk / "examples" / "games").glob("*/c")):
        ok &= run([str(game), "--out", str(out)], game.parent.name)
    for py in sorted((sdk / "examples" / "games").glob("*/python/game.py")):
        name = py.parent.parent.name + "_py"
        ok &= run([str(py), "--sdk", str(sdk), "--name", name, "--out", str(out)], name)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
