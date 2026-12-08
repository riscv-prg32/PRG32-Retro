"""Measure a PRG32 project against the C64 and Amiga runtime profiles."""
from __future__ import annotations

import re
from dataclasses import dataclass, field
from pathlib import Path

RUNTIME = Path(__file__).resolve().parent / "runtime"

TARGETS = ("c64", "amiga")


@dataclass
class Finding:
    level: str      # "error" | "warning"
    message: str


@dataclass
class Report:
    used_api: dict[str, int] = field(default_factory=dict)
    findings: dict[str, list[Finding]] = field(default_factory=lambda: {t: [] for t in TARGETS + ("host",)})

    def ok(self, target: str) -> bool:
        return not any(f.level == "error" for f in self.findings[target])

    def add(self, targets, level, message):
        for t in targets:
            self.findings[t].append(Finding(level, message))


def supported_api() -> set[str]:
    header = (RUNTIME / "include" / "prg32.h").read_text(encoding="utf-8")
    return set(re.findall(r"\b(prg32_\w+)\s*\(", header))


def _strip(text: str) -> str:
    """Remove comments, string and character literals (keep line structure)."""
    out = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    out = re.sub(r"//[^\n]*", "", out)
    out = re.sub(r'"(?:\\.|[^"\\])*"', '""', out)
    out = re.sub(r"'(?:\\.|[^'\\])+'", "0", out)
    return out


def check(sources: list[Path], entry_prefix: str) -> Report:
    report = Report()
    api = supported_api()
    defined: set[str] = set()
    code = {}
    for s in sources:
        code[s] = _strip(s.read_text(encoding="utf-8", errors="replace"))
        defined |= set(re.findall(r"\b([A-Za-z_]\w*)\s*\([^;{)]*\)\s*\{", code[s]))
    for s, text in code.items():
        for name in re.findall(r"\b(prg32_\w+)\s*\(", text):
            if name in defined:
                continue
            report.used_api[name] = report.used_api.get(name, 0) + 1
        for t in sorted(set(re.findall(r"\b(prg32_\w+_t)\b", text))):
            report.add(TARGETS, "error", f"{s.name}: type {t} belongs to an API these runtimes do not implement yet")
        if re.search(r"\b(u?int64_t|long\s+long)\b", text):
            report.add(["c64"], "error", f"{s.name}: 64-bit integers (cc65 has none)")
        if re.search(r"\b(float|double)\b", text):
            report.add(TARGETS, "error", f"{s.name}: floating point is not supported by these runtimes")
        if re.search(r"\b__attribute__\b|\basm\s*\(|__asm__", text):
            report.add(TARGETS, "warning", f"{s.name}: compiler extensions (__attribute__/asm) may not port")
        big = sorted({int(n, 0) for n in re.findall(r"(?<![\w.])(0[xX][0-9a-fA-F]+|\d+)(?![\w.])", text)
                      if 32767 < int(n, 0) <= 0xFFFFFFFF})
        big = [b for b in big if b > 0xFFFF]
        if big:
            report.add(["c64"], "warning",
                       f"{s.name}: constants above 65535 ({', '.join(str(b) for b in big[:4])}): "
                       "int is 16 bits on the C64, check that they are held in long/uint32_t")
        if re.search(r"\bint\b[^;]*\[\s*\d{4,}\s*\]", text):
            report.add(["c64"], "warning", f"{s.name}: large arrays; the C64 build has about 30 KB for code and data")
    for name in sorted(report.used_api):
        if name not in api:
            report.add(TARGETS, "error", f"calls {name}(), which these runtimes do not implement yet")
    for kind in ("init", "update", "draw"):
        if f"{entry_prefix}_{kind}" not in defined:
            report.add(TARGETS, "error", f"missing entry point {entry_prefix}_{kind}()")
    return report


def format_report(report: Report, targets=TARGETS) -> str:
    lines = ["PRG32 API used: " + (", ".join(f"{k}" for k in sorted(report.used_api)) or "none")]
    for t in targets:
        f = report.findings[t]
        verdict = "OK" if report.ok(t) and not f else ("OK with warnings" if report.ok(t) else "NOT SUPPORTED")
        lines.append(f"{t:6} {verdict}")
        for x in f:
            lines.append(f"         {x.level}: {x.message}")
    return "\n".join(lines)
