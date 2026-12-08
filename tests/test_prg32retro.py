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


class TestC99Gaps(unittest.TestCase):
    """Brief 6.13: C99 forms cc65 lacks are rewritten, with C99 meaning kept."""

    SRC = DATA / "c99" / "game.c"

    def convert(self, widen=True):
        with tempfile.TemporaryDirectory() as tmp:
            return c89.to_c89(self.SRC, [INCLUDE, self.SRC.parent], Path(tmp), widen_int=widen)

    def test_designated_initializers_become_positional(self):
        text = self.convert()
        self.assertIn('hero = {"hero", {0, 7}, 0, 1}', text)
        self.assertIn("table[LEVELS] = {1, 0, 20}", text)
        self.assertIn("mobs[2] = {{0}, {0, {9}, 3}}", text)

    def test_bool_is_normalised(self):
        text = self.convert()
        self.assertNotIn("_Bool", text)
        self.assertIn("flag = 1;", text)               # flag = 42
        self.assertIn("flag = !(!(flag & 6))", text)   # flag &= 6
        self.assertIn("set(!(!(score + 2)))", text)    # bool parameter
        self.assertIn("return !(!v)", text)            # bool function

    def test_vla_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "vla.c"
            src.write_text("void f(int n) { char buf[n]; buf[0] = 0; }\n")
            with self.assertRaisesRegex(c89.Unsupported, "variable-length array"):
                c89.to_c89(src, [INCLUDE], Path(tmp))

    def test_union_through_second_member_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "u.c"
            src.write_text("union u { int a; char b; }; static union u x = { .b = 1 };\n")
            with self.assertRaisesRegex(c89.Unsupported, "union"):
                c89.to_c89(src, [INCLUDE], Path(tmp))

    def test_same_result_as_c99(self):
        """The C89 form, compiled as C89, computes what the C99 original does."""
        import shutil
        import subprocess
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not cc:
            self.skipTest("no host C compiler")
        main = ("#include <stdio.h>\nint shown;\nvoid prg32_gfx_clear(int c) { shown = c; }\n"
                "void c99_init(void); void c99_update(void); void c99_draw(void);\n"
                "int main(void) { int i; c99_init(); for (i = 0; i < 3; ++i) { c99_update(); c99_draw();"
                " printf(\"%d \", shown); } return 0; }\n")
        out = []
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            (t / "main.c").write_text(main)
            (t / "c89.c").write_text(self.convert(widen=False))
            for name, src, std in (("c99", self.SRC, "-std=c99"), ("c89", t / "c89.c", "-std=c89")):
                exe = t / name
                subprocess.run([cc, std, "-w", "-I", str(INCLUDE), "-o", str(exe), str(src),
                                str(t / "main.c")], check=True)
                out.append(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout)
        self.assertEqual(out[0], out[1])

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_cc65_compiles_it(self):
        import subprocess
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "c99.c"
            src.write_text(self.convert())
            subprocess.run([toolchain.find_cl65().path, "-t", "c64", "-c", "-I", str(INCLUDE),
                            "-o", str(Path(tmp) / "c99.o"), str(src)], check=True)


class TestChecker(unittest.TestCase):
    def test_c64_fit_estimate(self):
        report = checker.check([DATA / "demo" / "game.c"], "demo")
        est = report.c64_estimate
        self.assertLess(est["total"], est["budget"])
        self.assertEqual(est["total"], est["runtime"] + est["code"] + est["static"] + est["libc"])
        self.assertGreater(est["code"], 0)

    def test_c64_estimate_follows_module_needs(self):
        est = checker.c64_estimate({"prg32_score_submit": 1}, 0, 0)
        self.assertIn("prg32_score", est["modules"])
        self.assertIn("c64_store", est["modules"])       # needed by the score module
        big = checker.c64_estimate({"prg32_tile_define": 1, "prg32_audio_init": 1}, 1000, 0)
        self.assertGreater(big["total"], big["budget"])

    def test_c64_cart_estimate(self):
        """Brief 4.3: a tile game too big for RAM is predicted to fit as an EasyFlash .crt."""
        api = {"prg32_tile_define": 1, "prg32_playfield_draw_dual": 1, "prg32_gfx_clear": 1}
        est = checker.c64_estimate(api, 900, 100, functions=10)
        self.assertGreater(est["total"], est["budget"])
        self.assertLess(est["cart_total"], est["budget"] - checker.C64_FIT_MARGIN)
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "game.c"
            src.write_text('#include "prg32.h"\nstatic const uint8_t t[8];\n'
                           "void g_init(void) { prg32_tile_define(1, t, 0, 0xffff); "
                           "prg32_buzzer_tone(440, 10, 512); }\n"
                           "void g_update(void) {}\nvoid g_draw(void) { prg32_playfield_draw_dual(); }\n")
            report = checker.check([src], "g")
        self.assertTrue(report.ok("c64"), checker.format_report(report))
        self.assertTrue(report.c64_cart)

    def test_c64_too_big_is_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "game.c"
            src.write_text('#include "prg32.h"\nstatic unsigned char big[12000];\n'
                           "void g_init(void) { big[0] = 1; }\nvoid g_update(void) {}\n"
                           "void g_draw(void) { prg32_gfx_clear(big[0]); }\n")
            report = checker.check([src], "g")
        self.assertFalse(report.ok("c64"))
        self.assertTrue(report.ok("amiga"))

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
        self.assertIn("prg32_warp_drive", text)
        self.assertIn("64-bit", text)
        self.assertIn("floating point", text)
        # 64-bit and float are C64 limits only: the Amiga links softfp.c
        self.assertFalse(any("64-bit" in f.message for f in report.findings["amiga"]))

    def test_ast_sees_macros_pointers_and_hazards(self):
        """Brief 6.12 (macros, aliases, function pointers), 6.2 (byte order), 6.3 (sizeof int)."""
        report = checker.check([DATA / "ast" / "game.c"], "ast")
        self.assertIn("prg32_gfx_clear", report.used_api)        # through a macro
        self.assertIn("prg32_gfx_rect", report.used_api)         # as a function pointer
        self.assertNotIn("prg32_audio_play_mod", report.used_api)  # comment
        self.assertNotIn("prg32_save_write", report.used_api)      # string
        amiga = " ".join(f.message for f in report.findings["amiga"])
        c64 = " ".join(f.message for f in report.findings["c64"])
        self.assertIn("big-endian", amiga)
        self.assertIn("union", amiga)
        self.assertIn("sizeof(int)", c64)
        self.assertTrue(report.ok("c64") and report.ok("amiga"))
        self.assertGreaterEqual(report.static_bytes["c64"], 4096)

    def test_corpus_style_types_are_accepted(self):
        """The regex checker refused every prg32_*_t type (platformer)."""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "game.c"
            src.write_text('#include "prg32.h"\nstatic prg32_platform_actor_t hero;\n'
                           "void g_init(void) { (void)hero; }\nvoid g_update(void) {}\n"
                           "void g_draw(void) {}\n")
            report = checker.check([src], "g")
            self.assertTrue(report.ok("c64"), checker.format_report(report))

    def test_static_data_in_own_header_counts(self):
        """moddemo keeps its 13.5 KB song in moddemo_song.h: the fit check saw 9 bytes."""
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "song.h").write_text("static const unsigned char song[5000] = {1, 2};\n")
            src = Path(tmp) / "game.c"
            src.write_text('#include "prg32.h"\n#include "song.h"\n'
                           "void g_init(void) { (void)song; }\nvoid g_update(void) {}\n"
                           "void g_draw(void) {}\n")
            report = checker.check([src], "g")
            self.assertGreaterEqual(report.static_bytes["c64"], 5000)
            # the runtime's own headers are not the game's data
            self.assertLess(report.static_bytes["c64"], 5100)

    def test_cart_estimate_keeps_strings_and_largest_function(self):
        """drumfight: string literals stay in RAM when the code moves to flash;
        tetris_graphics (recompiled): a function larger than a bank cannot move."""
        def est(body):
            with tempfile.TemporaryDirectory() as tmp:
                src = Path(tmp) / "game.c"
                src.write_text('#include "prg32.h"\n' + body +
                               "void g_init(void) {}\nvoid g_update(void) {}\n"
                               "void g_draw(void) {}\n")
                return checker.check([src], "g").c64_estimate
        plain = est('void f(void) { prg32_gfx_text8(0, 0, "", 1, 0); }\n')
        text = est('void f(void) { prg32_gfx_text8(0, 0, "' + "x" * 300 + '\\n", 1, 0); }\n')
        self.assertEqual(text["cart_total"] - plain["cart_total"], 301)
        self.assertEqual(text["total"], plain["total"])
        self.assertEqual(plain["largest"][1], "f")


class TestEasyFlash(unittest.TestCase):
    """The EasyFlash builder's pieces (prg32retro/c64_cart.py)."""

    ASM = """\t.import\t\t_prg32_gfx_clear
\t.export\t\t_g_draw

.segment\t"RODATA"
S0001:\t.byte\t$41,$00

; ---------------------------------------------------------------
; static void __near__ helper (void)
; ---------------------------------------------------------------

.segment\t"CODE"

.proc\t_helper: near

.segment\t"CODE"

\tlda     #$00
\tjmp     _prg32_gfx_clear

.endproc

.segment\t"CODE"

.proc\t_g_draw: near

.segment\t"BSS"
L0002:\t.res\t1,$00
.segment\t"CODE"

\tjsr     _helper
\tjsr     pushax
\trts

.endproc
"""

    def test_bank_module(self):
        from prg32retro import c64_cart as cc
        self.assertEqual(cc.procs(self.ASM), ["_helper", "_g_draw"])
        out, segs, offs = cc.bank_module(self.ASM, "7", {"_helper", "_g_draw"})
        self.assertEqual(segs, ["B7_0", "B7_1"])
        self.assertEqual(offs, {"_prg32_gfx_clear"})                 # RAM code, called from flash
        self.assertIn("jmp     _prg32_gfx_clear__off", out)
        self.assertIn("jsr     _helper\n", out)                       # through the stub
        self.assertIn("jsr     pushax", out)                          # cc65 helpers stay direct
        self.assertIn(".proc\t_g_draw__b: near", out)
        self.assertIn("_g_draw:\n\tsta\trt_far_a", out)
        self.assertIn("lda\t#<.bank(_g_draw__b)", out)
        self.assertEqual(out.count('.segment\t"B7_1"'), 2)           # before the proc, after BSS
        self.assertIn('.segment\t"BSS"', out)
        self.assertIn('.segment\t"RODATA"', out)

    def test_bank_module_labelled_call(self):
        """cc65 writes a branch target on the call's line ("L09F8: jsr _f").
        Such a call from flash must still go through _f__off, or the RAM code
        runs with the cartridge over $8000-$9FFF (blackjack-c64.crt crashed)."""
        from prg32retro import c64_cart as cc
        asm = self.ASM.replace("\tjsr     _helper\n", "L0009:\tjsr     _rt_rect\n@a:\tjmp     _rt_rect\n")
        out, _, offs = cc.bank_module(asm, "7", {"_helper", "_g_draw"})
        self.assertEqual(offs, {"_prg32_gfx_clear", "_rt_rect"})
        self.assertIn("L0009:\tjsr     _rt_rect__off\n", out)
        self.assertIn("@a:\tjmp     _rt_rect__off\n", out)

    def test_pack(self):
        from prg32retro import c64_cart as cc
        where = cc.pack({"a": 5000, "b": 4000, "c": 3000, "d": 100})
        self.assertEqual(where["a"], cc.FIRST_CODE_BANK)
        self.assertEqual(where["c"], cc.FIRST_CODE_BANK)              # 5000 + 3000 fit one bank
        self.assertEqual(where["b"], cc.FIRST_CODE_BANK + 1)
        with self.assertRaises(cc.CartError):
            cc.pack({"huge": 9000})

    def test_crt_layout(self):
        from prg32retro import c64_cart as cc
        prg = b"\x01\x08\x0b\x08\x0a\x00\x9e2061\x00\x00\x00" + bytes(20000)
        self.assertEqual(cc.sys_address(prg), 2061)
        with tempfile.TemporaryDirectory() as tmp:
            crt = Path(tmp) / "t.crt"
            cc.write_crt(crt, "my game", b"\x11" * 8192, b"\x22" * 8192, prg, {3: b"\x33" * 10})
            data = crt.read_bytes()
        self.assertEqual(data[:16], b"C64 CARTRIDGE   ")
        self.assertEqual(struct.unpack(">IHHBB", data[16:26]), (0x40, 0x0100, 32, 1, 0))
        self.assertEqual(data[32:39], b"MY GAME")
        chips = []
        off = 0x40
        while off < len(data):
            self.assertEqual(data[off:off + 4], b"CHIP")
            size, kind, bank, addr, n = struct.unpack(">IHHHH", data[off + 4:off + 16])
            chips.append((bank, addr, data[off + 16]))
            off += size
        self.assertEqual(chips, [(0, 0x8000, 0x11), (0, 0xA000, 0x22), (1, 0x8000, 0x0b),
                                 (1, 0xA000, 0), (2, 0x8000, 0), (2, 0xA000, 0xFF), (3, 0x8000, 0x33)])
        with self.assertRaises(cc.CartError):
            cc.sys_address(b"\x00\xc0" + bytes(40))


class TestSoftFloat(unittest.TestCase):
    """runtime/amiga/softfp.c against the host's IEEE arithmetic (RISC-V semantics)."""

    def test_against_host(self):
        import shutil
        import subprocess
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not cc:
            self.skipTest("no host C compiler")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "softfp_test"
            subprocess.run([cc, "-O1", "-ffp-contract=off", "-fno-builtin", "-w", "-o", str(exe),
                            str(HERE / "c" / "softfp_test.c"), "-lm"], check=True)
            run = subprocess.run([str(exe), "200000"], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout)


class TestProject(unittest.TestCase):
    def test_entry_prefix_found(self):
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(DATA / "demo" / "game.c", Path(tmp))
        self.assertEqual(proj.entry_prefix, "demo")

    def test_assembly_without_entry_points_is_refused_clearly(self):
        with tempfile.TemporaryDirectory() as tmp:
            s = Path(tmp) / "game.S"
            s.write_text("ret\n", encoding="utf-8")
            with self.assertRaises(project.ProjectError) as ctx:
                project.load(s, Path(tmp))
        self.assertIn("entry points", str(ctx.exception))

    @unittest.skipUnless(os.environ.get("PRG32_SDK") and
                         (Path(os.environ.get("PRG32_SDK", "")) / "prg32").is_dir(), "no PRG32 SDK")
    def test_blocks_project(self):
        kit = Path(os.environ["PRG32_SDK"]).parent / "PRG32-Construction-Kit" / "examples" / "hello_blocks.json"
        if not kit.exists():
            self.skipTest("no PRG32-Construction-Kit checkout")
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(kit, Path(tmp))
            self.assertEqual((proj.kind, proj.name), ("blocks", "hello_blocks"))
            report = checker.check(proj.sources, proj.entry_prefix)
            self.assertTrue(report.ok("c64") and report.ok("amiga"), checker.format_report(report))

    def test_assembly_is_lifted(self):
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(HERE / "carts" / "rvsem" / "sem.S", Path(tmp))
        self.assertEqual((proj.kind, proj.entry_prefix), ("asm", "rvgame"))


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
        self.assertEqual(words[5] & 0xC0000000, 0)              # MEMF_ANY: fast RAM if any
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


class TestDefects(unittest.TestCase):
    """Brief section 6, items 1 and 5."""

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_char_is_unsigned(self):
        import subprocess
        gcc = toolchain.find_m68k_gcc().path
        probe = "typedef char char_is_unsigned[((char)-1) > 0 ? 1 : -1];\n"
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "probe.c"
            src.write_text(probe)
            ok = subprocess.run([gcc, *target_amiga.CFLAGS, "-c", "-o", str(Path(tmp) / "a.o"), str(src)],
                                capture_output=True, text=True)
            self.assertEqual(ok.returncode, 0, ok.stderr)
            flags = [f for f in target_amiga.CFLAGS if f != "-funsigned-char"]
            bad = subprocess.run([gcc, *flags, "-c", "-o", str(Path(tmp) / "b.o"), str(src)],
                                 capture_output=True, text=True)
            self.assertNotEqual(bad.returncode, 0, "m68k char is signed without the flag")

    def test_c64_keeps_the_interrupt_flag(self):
        """Every SEI in the C64 runtime's C code is bracketed by PHP/PLP; only the
        KERNAL switch for disk access (c64_store.c) sets the flag explicitly."""
        import re
        c64 = ROOT / "prg32retro" / "runtime" / "c64"
        for src in sorted(c64.glob("*.c")):
            text = src.read_text(encoding="utf-8")
            for m in re.finditer(r"\n[^\n/*]*\b(\w+)\s*\([^;{/]*\)\s*\{(.*?)\n\}", text, re.S):
                name, body = m.group(1), m.group(2)
                if '"sei"' not in body or src.name == "c64_store.c":
                    continue
                self.assertNotIn('"cli"', body, f"{src.name}:{name} forces interrupts on")
                self.assertEqual(body.count('"php"'), body.count('"plp"'), f"{src.name}:{name}")
                self.assertGreaterEqual(body.count('"php"'), body.count('"sei"'), f"{src.name}:{name}")


class TestHostCompat(unittest.TestCase):
    """Firmware behaviour in the shared runtime, on the host target: the sprite
    colour key (assessment A1) and the blocking buzzer (brief 6.4, A4)."""

    def frame(self, buzzer_blocking):
        import shutil
        from prg32retro import target_host
        if not (shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")):
            self.skipTest("no host C compiler")
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            proj = project.load(HERE / "carts" / "compat", t / "w")
            exe = target_host.build(proj, t / "w" / "host", t / "bin", buzzer_blocking=buzzer_blocking)[0]
            run = target_host.run(exe, t / "run", frames=3, dump="2")
            self.assertEqual(run.returncode, 0, run.stderr)
            data = (t / "run" / "frame_00002.ppm").read_bytes()
        header_end = data.index(b"255\n") + 4
        pixels = data[header_end:]
        return lambda x, y: tuple(pixels[(y * 320 + x) * 3:(y * 320 + x) * 3 + 3])

    def test_white_is_transparent_black_is_drawn(self):
        px = self.frame(True)
        self.assertEqual(px(208, 103), (0, 0, 255))      # white sprite pixel: background shows
        self.assertEqual(px(208, 112), (0, 0, 0))        # black sprite pixel: drawn

    def test_buzzer_blocks_by_default_and_not_when_async(self):
        self.assertEqual(self.frame(True)(10, 10), (0, 255, 0))
        self.assertEqual(self.frame(False)(10, 10), (255, 0, 0))


class TestInEmulator(unittest.TestCase):
    """In VICE with the free Open ROMs: the clock on PAL and NTSC (6.9), disk boot (6.15)."""

    ROMS = Path(os.environ.get("PRG32_OPEN_ROMS", "/opt/roms")) / "c64"

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_clock_pal_and_ntsc(self):
        import shutil
        if not shutil.which("x64sc") or not (self.ROMS / "kernal_generic.rom").exists():
            self.skipTest("needs VICE and the Open ROMs (the pinned image has both)")
        sys.path.insert(0, str(ROOT / "tools"))
        import clock_check
        from prg32retro import target_c64
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(HERE / "carts" / "clock", Path(tmp) / "w")
            prg = target_c64.build(proj, Path(tmp) / "w" / "c64", Path(tmp) / "out")[0]
            for video in ("pal", "ntsc"):
                ok, text = clock_check.check(prg, self.ROMS, video)
                self.assertTrue(ok, text)

    def colours(self, png):
        from PIL import Image
        img = Image.open(png).convert("RGB")
        counts = {}
        for r, g, b in img.getdata():
            if r > 200 and g > 200 and b < 140:
                k = "yellow"
            elif g > 150 and r < 160 and b < 120:
                k = "green"
            elif r > 150 and g < 160 and b < 180:
                k = "red"
            else:
                continue
            counts[k] = counts.get(k, 0) + 1
        return counts

    def assert_retro_probe(self, png, sprite_px):
        c = self.colours(png)
        self.assertGreater(c.get("green", 0), 4000, c)            # A6, A19: recoloured, still there
        self.assertGreaterEqual(c.get("yellow", 0), sprite_px, c)  # A7: the rewritten sprite
        self.assertLess(c.get("red", 0), 50, c)                   # nothing left of the old colour

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_c64_recolour_persistence_and_sprite_cache(self):
        """Assessment A6, A7, A19 on the C64; also the sprite at an odd address,
        which cc65 does not align (a plain RGB565 array must not look tagged)."""
        import shutil
        import subprocess
        if not shutil.which("x64sc") or not (self.ROMS / "kernal_generic.rom").exists():
            self.skipTest("needs VICE and the Open ROMs (the pinned image has both)")
        from prg32retro import target_c64
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(HERE / "carts" / "retro", Path(tmp) / "w")
            prg = target_c64.build(proj, Path(tmp) / "w" / "c64", Path(tmp) / "out")[0]
            png = Path(tmp) / "c64.png"
            subprocess.run([sys.executable, str(ROOT / "tools" / "screenshot.py"), str(prg), str(png),
                            "--roms", str(self.ROMS), "--cycles", "40000000"], check=True,
                           stdout=subprocess.DEVNULL)
            self.assert_retro_probe(png, 256)

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_c64_easyflash_cartridge(self):
        """Brief 4.3: the same probe as an EasyFlash .crt, every function of the
        cartridge, prg32_common.c and the sprite modules running from flash."""
        import shutil
        import subprocess
        if not shutil.which("x64sc") or not (self.ROMS / "kernal_generic.rom").exists():
            self.skipTest("needs VICE and the Open ROMs (the pinned image has both)")
        from prg32retro import target_c64
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(HERE / "carts" / "retro", Path(tmp) / "w")
            crt = target_c64.build(proj, Path(tmp) / "w" / "c64", Path(tmp) / "out", cart="easyflash")[0]
            self.assertEqual(crt.suffix, ".crt")
            png = Path(tmp) / "c64.png"
            subprocess.run([sys.executable, str(ROOT / "tools" / "screenshot.py"), str(crt), str(png),
                            "--roms", str(self.ROMS), "--cycles", "40000000"], check=True,
                           stdout=subprocess.DEVNULL)
            self.assert_retro_probe(png, 256)

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_recolour_persistence_and_sprite_cache(self):
        """Assessment A6, A7, A19 on the Amiga (A500, AROS ROM), in three memory
        layouts (brief 4.3): the A500's 512 KB chip + 512 KB slow RAM, 1 MB of
        chip RAM alone, and 1 MB chip + 2 MB fast RAM, where the program loads
        into fast RAM and only the screens, copper list and audio are in chip."""
        import shutil
        import subprocess
        roms = self.ROMS.parent / "amiga"
        if not shutil.which("fs-uae") or not (roms / "aros-amiga-m68k-rom.bin").exists():
            self.skipTest("needs FS-UAE and the AROS ROM (the pinned image has both)")
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(HERE / "carts" / "retro", Path(tmp) / "w")
            adf = [f for f in target_amiga.build(proj, Path(tmp) / "w" / "amiga", Path(tmp) / "out")
                   if f.suffix == ".adf"][0]
            for name, opts in (("a500", []),
                               ("chip", ["--chip_memory=1024", "--slow_memory=0"]),
                               ("fast", ["--chip_memory=1024", "--slow_memory=0", "--fast_memory=2048"])):
                with self.subTest(memory=name):
                    png = Path(tmp) / f"amiga-{name}.png"
                    subprocess.run([sys.executable, str(ROOT / "tools" / "screenshot.py"), str(adf), str(png),
                                    "--roms", str(roms), "--seconds", "30", *[f"--uae={o}" for o in opts]],
                                   check=True, stdout=subprocess.DEVNULL)
                    self.assert_retro_probe(png, 256)

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_no_word_store_at_odd_address(self):
        """Galleria2007 and Drumfight stopped on an A500 with an address error:
        gcc merged p->b = 0; p->c = 0; into clr.w 1(a0). The 68000 build flags
        must keep byte stores bytes."""
        import subprocess
        from prg32retro import target_amiga
        gcc = toolchain.find_m68k_gcc().path
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "t.c"
            src.write_text("struct s { char a, b, c; };\n"
                           "void f(struct s *p) { p->b = 0; p->c = 0; }\n"
                           "void g(struct s *p, short v) { p->b = (char)(v >> 8); p->c = (char)v; }\n")
            asm = subprocess.run([str(gcc), *target_amiga.CFLAGS, "-S", "-o", "-", str(src)],
                                 capture_output=True, text=True, check=True).stdout
        self.assertNotRegex(asm, r"(clr|move)\.[wl]\s[^\n]*\b1\(%a\d\)")

    def test_amiga_512k_budget(self):
        """Brief 4.3: the 512 KB chip-only estimate."""
        self.assertTrue(target_amiga.fits_512k(60000, 30000))
        self.assertFalse(target_amiga.fits_512k(300000, 0))

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_program_loads_into_fast_ram(self):
        """Brief 4.3: with fast RAM present the program (bootblock and AmigaDOS
        LoadSeg alike) is placed there; without it, in chip RAM."""
        import shutil
        import subprocess
        roms = self.ROMS.parent / "amiga"
        if not shutil.which("fs-uae") or not (roms / "aros-amiga-m68k-rom.bin").exists():
            self.skipTest("needs FS-UAE and the AROS ROM (the pinned image has both)")
        with tempfile.TemporaryDirectory() as tmp:
            adf = [f for f in self.amiga_build("where", tmp) if f.suffix == ".adf"][0]
            for fast, colour in ((True, "green"), (False, "red")):
                png = Path(tmp) / f"where-{fast}.png"
                opts = ["--chip_memory=1024", "--slow_memory=0"] + (["--fast_memory=2048"] if fast else [])
                subprocess.run([sys.executable, str(ROOT / "tools" / "screenshot.py"), str(adf), str(png),
                                "--roms", str(roms), "--seconds", "25", *[f"--uae={o}" for o in opts]],
                               check=True, stdout=subprocess.DEVNULL)
                c = self.colours(png)
                self.assertGreater(c.get(colour, 0), 20000, (fast, c))

    def uae_session(self, media, actions, boot_seconds=20):
        """Run FS-UAE (A500, AROS ROM) under Xvfb on media (--floppy_drive_0=... or
        --hard_drive_0=...), call actions(xdotool) and return a screenshot path."""
        import shutil
        import subprocess
        import time
        roms = self.ROMS.parent / "amiga"
        if not (shutil.which("fs-uae") and shutil.which("xdotool") and shutil.which("Xvfb")
                and (roms / "aros-amiga-m68k-rom.bin").exists()):
            self.skipTest("needs FS-UAE, Xvfb, xdotool and the AROS ROM (the pinned image has them)")
        sys.path.insert(0, str(ROOT / "tools"))
        import screenshot
        from PIL import ImageGrab
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp, True)
        home = tmp / "home"
        home.mkdir()
        with screenshot._display() as disp:
            env = dict(os.environ, HOME=str(home), DISPLAY=disp)
            uae = subprocess.Popen(
                ["fs-uae", "--amiga_model=A500", media, "--floppy_drive_speed=0", "--audio_driver=null",
                 "--fullscreen=0", "--window_width=1024", "--window_height=768", f"--base_dir={home}",
                 f"--kickstart_file={roms / 'aros-amiga-m68k-rom.bin'}",
                 f"--kickstart_ext_file={roms / 'aros-amiga-m68k-ext.bin'}"],
                env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                time.sleep(boot_seconds)
                win = subprocess.run(["xdotool", "search", "--class", "fs-uae"], env=env,
                                     capture_output=True, text=True).stdout.split()
                self.assertTrue(win, "no FS-UAE window")
                subprocess.run(["xdotool", "windowfocus", win[0]], env=env)
                actions(lambda *a: subprocess.run(["xdotool", *a], env=env))
                png = tmp / "shot.png"
                ImageGrab.grab(xdisplay=disp).save(png)
            finally:
                uae.terminate()
                uae.wait(timeout=10)
        return png

    def amiga_build(self, cart, tmp):
        proj = project.load(HERE / "carts" / cart, Path(tmp) / "w")
        return target_amiga.build(proj, Path(tmp) / "w" / "amiga", Path(tmp) / "out")

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_keyboard_keeps_working(self):
        """Assessment A10: 20 keys typed into FS-UAE all reach prg32_read_key; a
        keyboard that is never acknowledged would stop after the first."""
        import time

        def typing(xdo):
            for _ in range(20):
                xdo("key", "--delay", "60", "x")
                time.sleep(0.15)
            time.sleep(3)

        with tempfile.TemporaryDirectory() as tmp:
            adf = [f for f in self.amiga_build("keys", tmp) if f.suffix == ".adf"][0]
            png = self.uae_session(f"--floppy_drive_0={adf}", typing)
            import clock_check
            self.assertEqual(clock_check.decode(png)[:1], [20])

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_ctrl_esc_returns_to_amigados(self):
        """Assessment A11: launched from AmigaDOS (a host folder mounted as DH0,
        whose startup-sequence runs two programs), CTRL+ESC ends the first one
        and DOS goes on to the second."""
        import shutil
        import time

        def ctrl_esc(xdo):
            time.sleep(10)
            xdo("keydown", "Control_L")
            time.sleep(0.3)
            xdo("keydown", "Escape")
            time.sleep(1)
            xdo("keyup", "Escape")
            xdo("keyup", "Control_L")
            time.sleep(15)

        with tempfile.TemporaryDirectory() as tmp:
            red = [f for f in self.amiga_build("red", Path(tmp) / "r") if not f.suffix][0]
            keys = [f for f in self.amiga_build("keys", Path(tmp) / "k") if not f.suffix][0]
            hd = Path(tmp) / "hd"
            (hd / "s").mkdir(parents=True)
            shutil.copy(red, hd / "red")
            shutil.copy(keys, hd / "keys")
            (hd / "s" / "startup-sequence").write_text("red\nkeys\n")
            png = self.uae_session(f"--hard_drive_0={hd}", ctrl_esc)
            import clock_check
            self.assertEqual(clock_check.decode(png)[:1], [0], "still in the first program")

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_d64_boots_from_disk(self):
        """Brief 6.15: the .d64 loads and runs with the free ROMs, no 1541 ROM."""
        import shutil
        import subprocess
        if not shutil.which("x64sc") or not (self.ROMS / "kernal_generic.rom").exists():
            self.skipTest("needs VICE and the Open ROMs (the pinned image has both)")
        sys.path.insert(0, str(ROOT / "tools"))
        import clock_check
        from prg32retro import target_c64
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(HERE / "carts" / "clock", Path(tmp) / "w")
            d64 = [f for f in target_c64.build(proj, Path(tmp) / "w" / "c64", Path(tmp) / "out")
                   if f.suffix == ".d64"][0]
            png = Path(tmp) / "boot.png"
            subprocess.run([sys.executable, str(ROOT / "tools" / "screenshot.py"), str(d64), str(png),
                            "--roms", str(self.ROMS), "--cycles", "60000000"], check=True,
                           stdout=subprocess.DEVNULL)
            values = clock_check.decode(png)
        self.assertGreaterEqual(len(values), 2, "the probe is not on screen: the disk did not boot")
        self.assertGreater(values[1], 0)


class TestBuilds(unittest.TestCase):
    def build(self, target, contents=False):
        from prg32retro import target_c64
        with tempfile.TemporaryDirectory() as tmp:
            proj = project.load(DATA / "demo" / "game.c", Path(tmp) / "w")
            mod = target_c64 if target == "c64" else target_amiga
            files = mod.build(proj, Path(tmp) / "w" / target, Path(tmp) / "out")
            if contents:
                return {f.name: f.read_bytes() for f in files}
            return {f.name: f.stat().st_size for f in files}

    def assert_reproducible(self, target):
        """Brief 6.16: another work folder, another time, the same bytes."""
        first = self.build(target, contents=True)
        os.environ["SOURCE_DATE_EPOCH"], old = "86400", os.environ.get("SOURCE_DATE_EPOCH")
        try:
            second = self.build(target, contents=True)
        finally:
            if old is None:
                del os.environ["SOURCE_DATE_EPOCH"]
            else:
                os.environ["SOURCE_DATE_EPOCH"] = old
        self.assertEqual(sorted(first), sorted(second))
        for name in first:
            self.assertEqual(first[name], second[name], name)

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_c64_reproducible(self):
        self.assert_reproducible("c64")

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_reproducible(self):
        self.assert_reproducible("amiga")

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_c64_overrun_leaves_no_program(self):
        from prg32retro import target_c64
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "big" / "game.c"
            src.parent.mkdir()
            src.write_text('#include "prg32.h"\nstatic unsigned char big[12000];\n'
                           "void big_init(void) { big[0] = 1; }\nvoid big_update(void) {}\n"
                           "void big_draw(void) { prg32_gfx_clear(big[0]); }\n")
            proj = project.load(src, Path(tmp) / "w")
            out = Path(tmp) / "out"
            with self.assertRaisesRegex(target_c64.BuildError, "does not fit|bytes too many"):
                target_c64.build(proj, Path(tmp) / "w" / "c64", out)
            self.assertEqual(list(out.glob("*")), [])

    @unittest.skipUnless(HAVE_CC65, "no cc65")
    def test_c64_build(self):
        sizes = self.build("c64")
        self.assertGreater(sizes["demo-c64.prg"], 1000)
        self.assertIn(174848, sizes.values())

    @unittest.skipUnless(HAVE_M68K, "no m68k gcc")
    def test_amiga_build(self):
        sizes = self.build("amiga")
        self.assertIn(901120, sizes.values())


class TestCLI(unittest.TestCase):
    """The command line in-process, so coverage sees it."""

    def main(self, *argv):
        import contextlib
        import io
        from prg32retro import cli
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            code = cli.main(list(argv))
        return code, out.getvalue()

    def test_check_ok_and_refused(self):
        code, text = self.main("check", str(DATA / "demo" / "game.c"))
        self.assertEqual(code, 0, text)
        self.assertIn("c64", text)
        code, text = self.main("check", str(DATA / "bad" / "game.c"))
        self.assertEqual(code, 1, text)
        self.assertIn("prg32_warp_drive", text)

    def test_check_assembly(self):
        code, text = self.main("check", str(HERE / "carts" / "rvsem" / "sem.S"))
        self.assertIn(code, (0, 1), text)

    def test_missing_project(self):
        code, text = self.main("check", str(DATA / "no-such-game.c"))
        self.assertEqual(code, 2, text)

    def test_host_build_and_run(self):
        import shutil
        if not (shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")):
            self.skipTest("no host C compiler")
        with tempfile.TemporaryDirectory() as tmp:
            code, text = self.main("build", str(DATA / "demo" / "game.c"), "--target", "host",
                                   "--out", tmp, "--keep-work", str(Path(tmp) / "w"))
            self.assertEqual(code, 0, text)
            code, text = self.main("run", str(DATA / "demo" / "game.c"), "--out", str(Path(tmp) / "run"),
                                   "--frames", "5", "--dump", "4")
            self.assertEqual(code, 0, text)
            self.assertTrue((Path(tmp) / "run" / "frame_00004.ppm").exists())

    @unittest.skipUnless(HAVE_CC65 and HAVE_M68K, "needs cc65 and an m68k gcc")
    def test_build_all_targets(self):
        with tempfile.TemporaryDirectory() as tmp:
            code, text = self.main("build", str(DATA / "demo" / "game.c"), "--target", "all", "--out", tmp)
            self.assertEqual(code, 0, text)
            names = {p.name for p in Path(tmp).iterdir()}
            self.assertTrue({"demo-c64.prg", "demo-amiga.adf"} <= names, names)
            code, text = self.main("build", str(DATA / "bad" / "game.c"), "--target", "c64", "--out", tmp)
            self.assertNotEqual(code, 0, text)

    def test_doctor(self):
        code, text = self.main("doctor")
        self.assertIn(code, (0, 1))
        self.assertIn("cl65", text)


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
