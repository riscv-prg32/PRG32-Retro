#!/usr/bin/env python3
"""Tables of docs/evaluation.md from a corpus run (tools/build_corpus.py).

    python3 tools/evaluation_tables.py [--results artifacts/results.json] [--out docs/data]

Writes:
  corpus.json, corpus.md  the corpus x target matrix, with the cause of every
                          target that was not built (from the checker's or the
                          build's own message);
  fit.json, fit.md        the C64 fit prediction against the linked size, for
                          every C64 build (brief 5.3).
"""
from __future__ import annotations

import argparse
import json
import re
import statistics
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

CATEGORIES = [
    ("game-c", "SDK games, C"),
    ("game-python", "SDK games, PRG32 Python"),
    ("game-asm", "SDK games, RISC-V assembly"),
    ("feature", "SDK feature demos, C"),
    ("feature-asm", "SDK feature demos, RISC-V assembly"),
    ("cartridge", "SDK cartridges"),
    ("blocks", "Construction Kit samples (Blocks)"),
    ("featured", "featured repositories, C"),
    ("featured-prg32", "featured repositories, .prg32 binaries"),
]

# The cause of a target that was not built, from the first matching message.
CAUSES = [
    (r"64-bit integers", "64-bit integers (cc65 has none)"),
    (r"floating point|no floating point", "floating point (cc65 has none)"),
    (r"cannot move to an\s+EasyFlash", "a function larger than an 8 KB flash bank"),
    (r"even as an EasyFlash", "RAM: data and drawing core exceed the C64 even with code in flash"),
    (r"HIBSS\d? needs", "runtime tables exceed the RAM between the screens"),
    (r"not part of the PRG32 ABI", "calls outside the PRG32 ABI"),
    (r"missing entry point", "no entry points"),
]


def cause(notes: list[str], target: str) -> str:
    text = " ".join(n for n in notes if n.startswith(target + ":"))
    for pattern, name in CAUSES:
        if re.search(pattern, text):
            return name
    return "build failed: " + (text[:120] if text else "no message")


def matrix(results: list[dict]) -> dict:
    rows = []
    for r in sorted(results, key=lambda r: ([c for c, _ in CATEGORIES].index(r["category"]), r["project"])):
        row = {"project": r["project"], "category": r["category"]}
        for t in ("c64", "amiga"):
            state = r["targets"].get(t, "failed")
            row[t] = state
            if state != "built":
                row[t + "_cause"] = cause(r["notes"], t)
        if "c64_ram" in r:
            row["c64_kind"] = "crt" if r["c64_ram"]["crt"] else "prg"
        rows.append(row)
    return {"rows": rows}


def corpus_md(m: dict) -> str:
    rows = m["rows"]
    out = ["| category | projects | C64 .prg | C64 .crt | C64 not built | Amiga |",
           "|---|---:|---:|---:|---:|---:|"]
    for cat, title in CATEGORIES:
        rs = [r for r in rows if r["category"] == cat]
        if not rs:
            continue
        out.append(f"| {title} | {len(rs)} | {sum(r.get('c64_kind') == 'prg' for r in rs)} | "
                   f"{sum(r.get('c64_kind') == 'crt' for r in rs)} | {sum(r['c64'] != 'built' for r in rs)} | "
                   f"{sum(r['amiga'] == 'built' for r in rs)} |")
    out.append(f"| **all** | **{len(rows)}** | **{sum(r.get('c64_kind') == 'prg' for r in rows)}** | "
               f"**{sum(r.get('c64_kind') == 'crt' for r in rows)}** | "
               f"**{sum(r['c64'] != 'built' for r in rows)}** | **{sum(r['amiga'] == 'built' for r in rows)}** |")
    out += ["", "| project | category | C64 | Amiga | cause |", "|---|---|---|---|---|"]
    for r in rows:
        c64 = r.get("c64_kind", r["c64"]) if r["c64"] == "built" else "**" + r["c64"] + "**"
        why = "; ".join(r[t + "_cause"] for t in ("c64", "amiga") if t + "_cause" in r)
        out.append(f"| {r['project']} | {r['category']} | {c64} | {r['amiga']} | {why} |")
    causes: dict[str, int] = {}
    for r in rows:
        for t in ("c64", "amiga"):
            if t + "_cause" in r:
                causes[f"{t}: {r[t + '_cause']}"] = causes.get(f"{t}: {r[t + '_cause']}", 0) + 1
    out += ["", "| cause of a target not built | cells |", "|---|---:|"]
    out += [f"| {c} | {n} |" for c, n in sorted(causes.items(), key=lambda kv: (-kv[1], kv[0]))]
    return "\n".join(out) + "\n"


def fit(results: list[dict]) -> dict:
    rows = []
    for r in sorted(results, key=lambda r: r["project"]):
        ram = r.get("c64_ram")
        if ram:
            rows.append({"project": r["project"], "category": r["category"],
                         "kind": "crt" if ram["crt"] else "prg", "used": ram["used"],
                         "predicted": ram["predicted"], "error": ram["predicted"] - ram["used"]})
    summary = {}
    for kind in ("prg", "crt", "all"):
        errs = [x["error"] for x in rows if kind == "all" or x["kind"] == kind]
        if errs:
            summary[kind] = {"n": len(errs), "mean": round(statistics.mean(errs)),
                             "mean_abs": round(statistics.mean(abs(e) for e in errs)),
                             "max_abs": max(abs(e) for e in errs),
                             "within_margin": sum(abs(e) <= 1024 for e in errs)}
    return {"rows": rows, "summary": summary}


def fit_md(f: dict) -> str:
    out = ["| build | n | mean error (B) | mean absolute error (B) | largest error (B) | within ±1 KB |",
           "|---|---:|---:|---:|---:|---:|"]
    for kind, s in f["summary"].items():
        out.append(f"| {kind} | {s['n']} | {s['mean']:+d} | {s['mean_abs']} | {s['max_abs']} | "
                   f"{s['within_margin']}/{s['n']} |")
    out += ["", "| project | build | linked (B) | predicted (B) | error (B) |", "|---|---|---:|---:|---:|"]
    out += [f"| {x['project']} | {x['kind']} | {x['used']} | {x['predicted']} | {x['error']:+d} |"
            for x in f["rows"]]
    return "\n".join(out) + "\n"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--results", default=str(ROOT / "artifacts" / "results.json"))
    ap.add_argument("--out", default=str(ROOT / "docs" / "data"))
    args = ap.parse_args(argv)
    results = json.loads(Path(args.results).read_text())
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    m, f = matrix(results), fit(results)
    (out / "corpus.json").write_text(json.dumps(m, indent=1) + "\n")
    (out / "corpus.md").write_text(corpus_md(m))
    (out / "fit.json").write_text(json.dumps(f, indent=1) + "\n")
    (out / "fit.md").write_text(fit_md(f))
    print(f"wrote {out}/corpus.md ({len(m['rows'])} projects) and {out}/fit.md ({len(f['rows'])} C64 builds)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
