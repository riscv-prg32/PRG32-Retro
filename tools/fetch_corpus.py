#!/usr/bin/env python3
"""Fetch the pinned corpus repositories listed in corpus/corpus.lock.

    python3 tools/fetch_corpus.py DEST            # clone each repo at its pinned commit
    python3 tools/fetch_corpus.py DEST --local DIR  # copy from sibling checkouts instead

Each repository is fetched shallowly at exactly the pinned commit and its
licence file is checked to exist. Nothing is vendored into this repository.
"""
from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

LOCK = Path(__file__).resolve().parent.parent / "corpus" / "corpus.lock"


def load_lock(path: Path = LOCK) -> list[dict]:
    return json.loads(path.read_text(encoding="utf-8"))["repositories"]


def _git(*args: str, cwd: Path | None = None) -> str:
    out = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True)
    if out.returncode != 0:
        raise RuntimeError(f"git {' '.join(args)}: {out.stderr.strip()}")
    return out.stdout.strip()


def fetch(repo: dict, dest: Path) -> Path:
    target = dest / repo["name"]
    if target.exists() and (target / ".git").exists():
        if _git("rev-parse", "HEAD", cwd=target) == repo["commit"]:
            return target
        shutil.rmtree(target)
    target.mkdir(parents=True, exist_ok=True)
    _git("init", "-q", cwd=target)
    _git("remote", "add", "origin", repo["url"], cwd=target)
    _git("fetch", "-q", "--depth", "1", "origin", repo["commit"], cwd=target)
    _git("checkout", "-q", "FETCH_HEAD", cwd=target)
    got = _git("rev-parse", "HEAD", cwd=target)
    if got != repo["commit"]:
        raise RuntimeError(f"{repo['name']}: expected {repo['commit']}, got {got}")
    return target


def check_licence(path: Path, name: str) -> None:
    if not any(path.glob("LICENSE*")) and not any(path.glob("LICENCE*")):
        raise RuntimeError(f"{name}: no licence file; refusing to use it in the corpus")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("dest")
    ap.add_argument("--local", help="copy from checkouts in this folder (development only)")
    args = ap.parse_args(argv)
    dest = Path(args.dest)
    dest.mkdir(parents=True, exist_ok=True)
    for repo in load_lock():
        if args.local:
            src = Path(args.local) / repo["name"]
            target = dest / repo["name"]
            if not target.exists():
                target.symlink_to(src.resolve(), target_is_directory=True)
        else:
            target = fetch(repo, dest)
        check_licence(target, repo["name"])
        print(f"{repo['name']:40} {repo['commit'][:12]} {repo['licence']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
