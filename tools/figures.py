#!/usr/bin/env python3
"""Generate the documentation's figures as SVG (brief 8.2).

    python3 tools/figures.py [--out docs/figures]

Every figure is drawn from data in the repository: memory maps from the
linker configurations and the runtime's constants, plots from docs/data/
(fps.json, compilers.json, fit.json and corpus.json, written by tools/fps.py,
tools/c64_compilers.py and tools/evaluation_tables.py) and the ABI bars from
tools/abi_coverage.py. The SVGs carry no timestamps (svg.hashsalt and
metadata fixed), so a rerun with the same data gives the same bytes.
"""
from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "tools"))

import matplotlib  # noqa: E402

matplotlib.use("svg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.patches import Rectangle  # noqa: E402

plt.rcParams.update({"svg.hashsalt": "prg32retro", "svg.fonttype": "none", "font.size": 9,
                     "font.family": "DejaVu Sans"})
META = {"Date": None, "Creator": "tools/figures.py"}

# A restrained palette, readable in print and for colour-blind readers.
C = {"code": "#4C72B0", "data": "#55A868", "screen": "#C44E52", "rom": "#8172B2",
     "free": "#E5E5E5", "io": "#CCB974", "stack": "#64B5CD", "c64": "#4C72B0", "amiga": "#DD8452",
     "cc65": "#8C8C8C", "mos": "#4C72B0"}


def save(fig, out: Path, name: str):
    fig.savefig(out / name, metadata=META, bbox_inches="tight")
    plt.close(fig)
    print(out / name)


def memory_column(ax, x, regions, total, width=0.8, label_side="right"):
    """Draw address regions [(start, end, label, colour)] bottom-up."""
    for start, end, label, colour in regions:
        h = (end - start) / total
        y = start / total
        ax.add_patch(Rectangle((x, y), width, h, facecolor=colour, edgecolor="black", lw=0.6))
        if h > 0.025:
            ax.text(x + width / 2, y + h / 2, label, ha="center", va="center", fontsize=7.5,
                    color="white" if colour not in (C["free"], C["io"]) else "black")


def fig_c64_memory(out: Path):
    from prg32retro import target_c64
    regs = [
        (0x0000, 0x0400, "zero page, stack,\nKERNAL work area", C["io"]),
        (0x0400, 0x0801, "", C["free"]),
        (0x0801, 0x5000, "program: code, data,\nBSS (RAM build)", C["code"]),
        (0x5000, target_c64.HIMEM - target_c64.STACK, "", C["code"]),
        (target_c64.HIMEM - target_c64.STACK, target_c64.HIMEM, "C stack 2 KB", C["stack"]),
        (0x8000, 0x8400, "screen 0", C["screen"]),
        (0x8400, 0xA000, "HIBSS: cell tables", C["data"]),
        (0xA000, 0xC000, "bitmap 0 (VIC bank 2)", C["screen"]),
        (0xC000, 0xC400, "screen 1", C["screen"]),
        (0xC400, 0xD000, "HIBSS2: audio", C["data"]),
        (0xD000, 0xE000, "I/O (VIC, SID, CIA)", C["io"]),
        (0xE000, 0x10000, "bitmap 1 (VIC bank 3)", C["screen"]),
    ]
    fig, ax = plt.subplots(figsize=(6.2, 6.4))
    memory_column(ax, 0.1, regs, 0x10000, width=1.2)
    cart = [(0x8000, 0xA000, "EasyFlash ROML\n8 KB window,\nbanks 3..63\n(banked code)", C["rom"])]
    memory_column(ax, 1.6, cart, 0x10000, width=1.2)
    for a in (0x0000, 0x0801, 0x7800, 0x8000, 0xA000, 0xC000, 0xD000, 0xE000, 0x10000):
        ax.text(0.05, a / 0x10000, f"${a:04X}" if a < 0x10000 else "$FFFF", ha="right", va="center",
                fontsize=7.5, family="monospace")
    ax.text(0.7, 1.02, r"RAM (\$01 = \$35)", ha="center", fontsize=8.5)
    ax.text(2.2, 1.02, r"EasyFlash (\$01 = \$37)", ha="center", fontsize=8.5)
    ax.set_xlim(-0.5, 3.0)
    ax.set_ylim(0, 1.06)
    ax.axis("off")
    save(fig, out, "c64-memory.svg")


def fig_amiga_memory(out: Path):
    from prg32retro import target_amiga
    fig, ax = plt.subplots(figsize=(6.4, 3.2))
    rows = [("512 KB chip only", [("Kickstart\nwork", 90, C["io"]), ("program\n(code, data, bss)", 60, C["code"]),
                                   ("screens, copper,\naudio pool", target_amiga.CHIP_BYTES // 1024, C["screen"]),
                                   ("free", 512 - 90 - 60 - target_amiga.CHIP_BYTES // 1024, C["free"])]),
            ("512 KB chip\n+ fast RAM", [("Kickstart\nwork", 90, C["io"]),
                                          ("screens, copper,\naudio pool", target_amiga.CHIP_BYTES // 1024, C["screen"]),
                                          ("free chip", 512 - 90 - target_amiga.CHIP_BYTES // 1024, C["free"]),
                                          ("program in fast RAM", 160, C["code"])])]
    for i, (name, parts) in enumerate(rows):
        x = 0
        for label, kb, colour in parts:
            ax.add_patch(Rectangle((x, i), kb, 0.7, facecolor=colour, edgecolor="black", lw=0.6))
            ax.text(x + kb / 2, i + 0.35, label, ha="center", va="center", fontsize=7,
                    color="white" if colour not in (C["free"], C["io"]) else "black")
            x += kb
        ax.text(-8, i + 0.35, name, ha="right", va="center", fontsize=8)
    ax.axvline(512, color="black", lw=1, ls="--")
    ax.text(512, 1.85, "end of chip RAM (custom chips see only this)", ha="center", fontsize=7.5)
    ax.set_xlim(-110, 700)
    ax.set_ylim(-0.2, 2.0)
    ax.set_xlabel("KB (indicative)")
    ax.set_yticks([])
    for s in ("top", "right", "left"):
        ax.spines[s].set_visible(False)
    save(fig, out, "amiga-memory.svg")


def fig_layouts(out: Path):
    """D64, ADF and EasyFlash .crt layouts, and the HUNK file."""
    fig, axes = plt.subplots(4, 1, figsize=(7.2, 5.6))
    specs = [
        ("D64 (174848 B, 683 sectors)", [("tracks 1-17\nprogram", 17, C["code"]),
                                          ("18: BAM +\ndirectory", 1, C["io"]),
                                          ("tracks 19-35: program (continued)", 17, C["code"])]),
        ("ADF (901120 B, 1760 blocks)", [("boot-\nblock", 2, C["io"]), ("image + relocation table", 30, C["code"]),
                                          ("unused", 1728 / 20, C["free"])]),
        ("EasyFlash .crt (64 x 16 KB)", [("bank 0:\nboot", 1, C["io"]), ("banks 1-2:\nRAM image", 2, C["code"]),
                                          ("banks 3..n: banked code (ROML)", 5, C["rom"]),
                                          ("unused", 4, C["free"])]),
        ("AmigaDOS HUNK file", [("HUNK_HEADER", 2, C["io"]), ("HUNK_CODE: code + data", 6, C["code"]),
                                ("HUNK_RELOC32", 2, C["data"]), ("HUNK_END", 1, C["io"])]),
    ]
    for ax, (title, parts) in zip(axes, specs):
        x = 0
        for label, w, colour in parts:
            ax.add_patch(Rectangle((x, 0), w, 1, facecolor=colour, edgecolor="black", lw=0.6))
            ax.text(x + w / 2, 0.5, label, ha="center", va="center", fontsize=7,
                    color="white" if colour not in (C["free"], C["io"]) else "black")
            x += w
        ax.set_xlim(0, x)
        ax.set_ylim(0, 1)
        ax.set_title(title, fontsize=8.5, loc="left")
        ax.axis("off")
    fig.tight_layout()
    save(fig, out, "layouts.svg")


def fig_cells(out: Path):
    """The C64 cell colour model: three 8x8 cells and what each draw does."""
    fig, axes = plt.subplots(1, 3, figsize=(7.0, 2.6))
    cases = [("full-cell rectangle:\nsets the background", "full"),
             ("partial draw in the\nbackground colour: clears pixels", "clear"),
             ("partial draw in another colour:\nsets pixels, new foreground", "set")]
    for ax, (title, kind) in zip(axes, cases):
        for y in range(8):
            for x in range(8):
                on = (kind == "set" and 2 <= x <= 5 and 2 <= y <= 5) or (kind == "clear" and not (2 <= x <= 5 and 2 <= y <= 5))
                colour = "#3060C0" if kind == "full" else ("#E0C020" if on and kind == "set" else
                                                            ("#202020" if on else "#3060C0"))
                if kind == "clear":
                    colour = "#E0C020" if on else "#3060C0"
                ax.add_patch(Rectangle((x, 7 - y), 1, 1, facecolor=colour, edgecolor="#666", lw=0.3))
        ax.set_xlim(0, 8)
        ax.set_ylim(0, 8)
        ax.set_aspect("equal")
        ax.set_title(title, fontsize=7.5)
        ax.axis("off")
    save(fig, out, "c64-cells.svg")


def fig_fps(out: Path):
    data = json.loads((ROOT / "docs" / "data" / "fps.json").read_text())
    rows = {}
    for r in data:
        rows.setdefault(r["project"], {})[r["target"]] = r.get("fps")
    names = list(rows)
    fig, ax = plt.subplots(figsize=(7.2, 3.4))
    w = 0.38
    for j, (t, colour) in enumerate((("c64", C["c64"]), ("amiga", C["amiga"]))):
        vals = [rows[n].get(t) or 0 for n in names]
        ax.bar([i + (j - 0.5) * w for i in range(len(names))], vals, w, color=colour,
               label="C64 (PAL)" if t == "c64" else "Amiga 500 (PAL)")
    ax.axhline(25, color="black", lw=0.8, ls="--")
    ax.text(len(names) - 0.5, 25.5, "PAL ceiling of the 33 ms frame: 25 fps (2 vertical blanks)",
            ha="right", fontsize=7.5)
    ax.set_xticks(range(len(names)))
    ax.set_xticklabels(names, rotation=35, ha="right")
    ax.set_ylabel("frames per second")
    ax.set_ylim(0, 33)
    ax.legend(frameon=False, fontsize=8)
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    save(fig, out, "fps.svg")


def fig_compilers(out: Path):
    data = json.loads((ROOT / "docs" / "data" / "compilers.json").read_text())
    names = [r["project"] for r in data]
    sp = [r["cc65"]["cycles"] / r["llvm-mos -O2"]["cycles"] for r in data]
    size = [r["llvm-mos -Os"]["code"] / r["cc65"]["code"] for r in data]
    fig, (a1, a2) = plt.subplots(1, 2, figsize=(7.4, 3.2), sharey=True)
    a1.barh(names, sp, color=C["mos"])
    a1.axvline(1, color="black", lw=0.8)
    g = math.exp(sum(map(math.log, sp)) / len(sp))
    a1.axvline(g, color="black", lw=0.8, ls="--")
    a1.set_xlabel(f"speed-up of llvm-mos -O2 over cc65\n(geometric mean {g:.2f}x, dashed)")
    a2.barh(names, size, color=C["cc65"])
    a2.axvline(1, color="black", lw=0.8)
    gs = math.exp(sum(map(math.log, size)) / len(size))
    a2.set_xlabel(f"code size, llvm-mos -Os / cc65\n(geometric mean {gs:.2f})")
    for a in (a1, a2):
        for s in ("top", "right"):
            a.spines[s].set_visible(False)
    a1.invert_yaxis()
    save(fig, out, "compilers.svg")


def fig_abi(out: Path):
    import abi_coverage
    from prg32retro import abi_data
    cov = abi_coverage.coverage()
    groups = sorted({f[3] for f in abi_data.FUNCTIONS})
    status = ("native", "emulated", "fallback")
    colours = {"native": C["code"], "emulated": C["data"], "fallback": C["io"]}
    fig, ax = plt.subplots(figsize=(7.2, 3.0))
    counts = {s: [] for s in status}
    for g in groups:
        names = [f[0] for f in abi_data.FUNCTIONS if f[3] == g]
        for s in status:
            counts[s].append(sum(1 for n in names if cov["c64"].get(n, ("",))[0] == s))
    left = [0] * len(groups)
    for s in status:
        ax.barh(groups, counts[s], left=left, color=colours[s], label=s)
        left = [a + b for a, b in zip(left, counts[s])]
    ax.set_xlabel("ABI functions (C64; the Amiga and host columns are identical)")
    ax.legend(frameon=False, fontsize=8, ncol=3, loc="lower right")
    ax.invert_yaxis()
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    save(fig, out, "abi-coverage.svg")


def fig_fit(out: Path):
    """The C64 fit prediction against the link, every C64 build of the corpus."""
    data = json.loads((ROOT / "docs" / "data" / "fit.json").read_text())
    fig, ax = plt.subplots(figsize=(4.6, 4.2))
    for kind, colour, label in (("prg", C["c64"], ".prg (all in RAM)"),
                                ("crt", C["amiga"], ".crt (RAM part)")):
        rows = [r for r in data["rows"] if r["kind"] == kind]
        ax.scatter([r["used"] for r in rows], [r["predicted"] for r in rows], s=14,
                   color=colour, label=label, zorder=3)
    lo, hi = 16384, 30720
    ax.plot([lo, hi], [lo, hi], color="black", lw=0.8)
    ax.fill_between([lo, hi], [lo - 1024, hi - 1024], [lo + 1024, hi + 1024], color=C["free"],
                    zorder=1, label="±1 KB (the checker's margin)")
    ax.axhline(28671, color=C["screen"], lw=0.8, ls="--")
    ax.text(lo + 300, 28900, "RAM available: 28,671 B", fontsize=7.5, color=C["screen"])
    ax.set_xlim(lo, hi)
    ax.set_ylim(lo, hi)
    ax.set_xlabel("linked RAM use (bytes)")
    ax.set_ylabel("predicted before the build (bytes)")
    ax.legend(frameon=False, fontsize=7.5, loc="lower right")
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    save(fig, out, "fit.svg")


def fig_corpus(out: Path):
    """Outcome of every corpus project per category and target."""
    import evaluation_tables
    data = json.loads((ROOT / "docs" / "data" / "corpus.json").read_text())["rows"]
    cats = [(c, t) for c, t in evaluation_tables.CATEGORIES if any(r["category"] == c for r in data)]
    fig, axes = plt.subplots(1, 2, figsize=(7.6, 3.6), sharey=True, sharex=True)
    for ax, target in zip(axes, ("c64", "amiga")):
        parts = [("built (.prg on the C64)", C["data"],
                  lambda r: r[target] == "built" and r.get("c64_kind", "prg") == "prg"
                  if target == "c64" else r[target] == "built"),
                 ("built .crt", C["code"], lambda r: target == "c64" and r.get("c64_kind") == "crt"),
                 ("rejected by the checker", C["io"], lambda r: r[target] == "skipped"),
                 ("build failed", C["screen"], lambda r: r[target] == "failed")]
        left = [0] * len(cats)
        for label, colour, pred in parts:
            vals = [sum(1 for r in data if r["category"] == c and pred(r)) for c, _ in cats]
            if any(vals):
                ax.barh([t for _, t in cats], vals, left=left, color=colour, label=label)
            left = [a + b for a, b in zip(left, vals)]
        ax.set_title("Commodore 64" if target == "c64" else "Amiga", fontsize=9)
        ax.set_xlabel("projects")
        for s in ("top", "right"):
            ax.spines[s].set_visible(False)
    axes[0].invert_yaxis()
    handles, labels = axes[0].get_legend_handles_labels()
    fig.legend(handles, labels, frameon=False, fontsize=7.5, ncol=4, loc="upper center",
               bbox_to_anchor=(0.5, 0.0))
    fig.tight_layout()
    save(fig, out, "corpus.svg")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default=str(ROOT / "docs" / "figures"))
    out = Path(ap.parse_args().out)
    out.mkdir(parents=True, exist_ok=True)
    for f in (fig_c64_memory, fig_amiga_memory, fig_layouts, fig_cells, fig_fps, fig_compilers, fig_abi,
              fig_fit, fig_corpus):
        f(out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
