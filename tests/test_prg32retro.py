"""PRG32-retro tests. Run from the project folder:

    python -m unittest discover -s tests -v

The pure-Python parts are tested everywhere. Tests that need cc65 or an m68k
gcc are skipped when `PRG32-retro doctor` would not find them.
"""
from __future__ import annotations

import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT))

from prg32retro import c89, checker, d64, project, target_amiga, toolchain  # noqa: E402

DATA = HERE / "data"
INCLUDE = ROOT / "prg32retro" / "runtime" / "include"


def _have(finder) -> bool:
    try:
        finder()
        return True
    except toolchain.ToolMissing:
        return False


HAVE_CC65 = _have(toolchain.find_cl65)
HAVE_M68K = _have(toolchain.find_m68k_gcc)


class TestC89(unittest.TestCase):
    def convert(self, widen=True):
        with tempfile.TemporaryDirectory() as tmp:
            return c89.to_c89(DATA / "demo" / "game.c", [INCLUDE, DATA / "demo"], Path(tmp), widen_int=widen)

    def test_for_declaration_is_hoisted(self):
        text = self.convert()
        self.assertNotRegex(text, r"for \((int|long) ")
        self.assertRegex(text, r"for \(; i < 2; \+\+i\)")

    def test_compound_literal_becomes_temporary(self):
        text = self.convert()
        self.assertIn("prg32retro_lit", text)
        self.assertNotIn("(thing_t){", text)

    def test_mixed_declaration_gets_its_own_block(self):
        body = self.convert().split("void demo_init(void)")[1].split("void demo_update")[0]
        # 'long big' follows statements, so it must open a new block
        before = body.split("long big")[0]
        self.assertGreaterEqual(before.count("{"), before.count("}") + 2)

    def test_int_widened_only_in_cartridge_code(self):
        text = self.convert()
        self.assertIn("static long total", text)
        self.assertIn("void prg32_gfx_rect(int x, int y, int w, int h", text)
        self.assertIn("static int total", self.convert(widen=False))

    def test_strings_stay_ascii_for_cc65(self):
        self.assertIn("#pragma charmap (65, 65)", self.convert())

    def test_relative_and_absolute_paths_give_same_result(self):
        cwd = os.getcwd()
        try:
            os.chdir(DATA / "demo")
            with tempfile.TemporaryDirectory() as tmp:
                rel = c89.to_c89(Path("game.c"), [INCLUDE, Path(".")], Path(tmp))
        finally:
            os.chdir(cwd)
        self.assertEqual(rel.split("*/", 1)[1], self.convert().split("*/", 1)[1])


class TestChecker(unittest.TestCase):
    def test_supported_game(self):
        report = checker.check([DATA / "demo" / "game.c"], "demo")
        self.assertTrue(report.ok("c64"))
        self.assertTrue(report.ok("amiga"))
        self.assertIn("prg32_gfx_rect", report.used_api)

    def test_unsupported_game(self):
        report = checker.check([DATA / "bad" / "game.c"], "bad")
        text = checker.format_report(report)
        self.assertFalse(report.ok("c64"))
        self.assertFalse(report.ok("amiga"))
        self.assertIn("prg32_tile_define", text)
        self.assertIn("64-bit", text)
        self.assertIn("floating point", text)


class TestProject(unittest.TestCase):
    def test_entry_prefix_found(self):
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(DATA / "demo" / "game.c", Path(tmp))
        self.assertEqual(proj.entry_prefix, "demo")

    def test_assembly_is_refused_clearly(self):
        with tempfile.TemporaryDirectory() as tmp:
            s = Path(tmp) / "game.S"
            s.write_text("ret\n", encoding="utf-8")
            with self.assertRaises(project.ProjectError) as ctx:
                project.load(s, Path(tmp))
        self.assertIn("assembly", str(ctx.exception))


class TestD64(unittest.TestCase):
    def test_round_trip_and_layout(self):
        payload = bytes(range(256)) * 90 + b"end"
        small = b"\x01\x08hello"
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "t.d64"
            d64.write_d64(path, "PRG32 TEST", [("GAME", payload), ("TINY", small)])
            image = path.read_bytes()
        self.assertEqual(len(image), 174848)
        self.assertEqual(d64.read_prg(image, "GAME"), payload)
        self.assertEqual(d64.read_prg(image, "TINY"), small)
        bam = image[0x16500:0x16600]
        self.assertEqual(bam[0:3], bytes((18, 1, 0x41)))
        self.assertEqual(bam[0x90:0x9A], b"PRG32 TEST")
        free = sum(bam[4 * t] for t in range(1, 36) if t != 18)
        used = (len(payload) + 253) // 254 + 1
        self.assertEqual(free, 664 - used)


class TestAmigaContainers(unittest.TestCase):
    def test_hunk_executable_layout(self):
        image = bytes(16)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "exe"
            target_amiga.write_hunk(path, image, 1000, [4, 8])
            data = path.read_bytes()
        words = struct.unpack(">%dI" % (len(data) // 4), data)
        self.assertEqual(words[0], 0x3F3)                      # HUNK_HEADER
        self.assertEqual(words[5] & 0x3FFFFFFF, (16 + 1000 + 3) // 4)
        self.assertTrue(words[5] & 0x40000000)                  # chip RAM
        self.assertEqual(words[6:8], (0x3E9, 4))                # HUNK_CODE, 4 longs
        self.assertEqual(words[12:15], (0x3EC, 2, 0))           # RELOC32: 2 in hunk 0
        self.assertEqual(words[15:17], (4, 8))
        self.assertEqual(words[-1], 0x3F2)                      # HUNK_END

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_adf_bootblock_checksum(self):
        image = bytes(1000)
        with tempfile.TemporaryDirectory() as tmp:
            gcc = toolchain.find_m68k_gcc().path
            adf = Path(tmp) / "t.adf"
            target_amiga.write_adf(adf, Path(tmp), gcc, image, 500, [0, 4])
            disk = adf.read_bytes()
        self.assertEqual(len(disk), 901120)
        self.assertEqual(disk[:4], b"DOS\0")
        total = 0
        for i in range(0, 1024, 4):
            total += struct.unpack(">I", disk[i:i + 4])[0]
            if total > 0xFFFFFFFF:
                total = (total & 0xFFFFFFFF) + 1
        self.assertEqual(total, 0xFFFFFFFF)
        self.assertEqual(struct.unpack(">3I", disk[1024 + 1000:1024 + 1012]), (2, 0, 4))


class TestBuilds(unittest.TestCase):
    def build(self, target):
        from prg32retro import target_c64
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(DATA / "demo" / "game.c", Path(tmp) / "w")
            mod = target_c64 if target == "c64" else target_amiga
            files = mod.build(proj, Path(tmp) / "w" / target, Path(tmp) / "out")
            return {f.name: f.stat().st_size for f in files}

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_c64_build(self):
        sizes = self.build("c64")
        self.assertGreater(sizes["demo-c64.prg"], 1000)
        self.assertIn(174848, sizes.values())

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_build(self):
        sizes = self.build("amiga")
        self.assertIn(901120, sizes.values())


class TestDoctor(unittest.TestCase):
    def test_report_runs(self):
        text, _ = toolchain.doctor()
        self.assertIn("Python", text)
        self.assertIn("C64", text)
        self.assertIn("Amiga", text)

    def test_missing_prefix_gives_install_hint(self):
        with self.assertRaises(toolchain.ToolMissing) as ctx:
            toolchain.find_m68k_gcc("no-such-prefix-")
        self.assertIn("Install", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()
