"""Tests of the RISC-V front ends: decoder, assembler, .prg32 reader, recompiler.

The differential oracle over the corpus (tools/rv_oracle.py) needs the PRG32
SDK and a RISC-V gcc and runs in the Docker image; these tests need only a
host C compiler for the end-to-end cases.
"""
from __future__ import annotations

import shutil
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT))

from prg32retro import project as projmod, target_host  # noqa: E402
from prg32retro.rv import asm, decode, prg32file, recomp, thunks  # noqa: E402

SEM = HERE / "carts" / "rvsem" / "sem.S"
SEM_EXPECTED = [
    "ffffffff ffffffff 7 7",            # division by zero
    "80000000 0 fffffffd ffffffff",     # INT_MIN / -1, rounding toward zero
    "2 c0000000 40000000 ffffffff",     # shift amounts masked to 5 bits, sra
    "ffffffff 2 ffffffff b00ea4e",      # mulh, mulhu, mulhsu
    "ffffff80 80 ffff80ff 33",          # sign/zero extension, little-endian stores
    "1 0 80000000 1",                   # slt/sltu, wrap-around, sltiu
]
HAVE_CC = bool(shutil.which("cc") or shutil.which("gcc") or shutil.which("clang"))


def pack_prg32(img: recomp.Image, name: str = "sem") -> bytes:
    """A portable PRG2 cartridge around an image (header v2, 100 bytes)."""
    payload = img.data
    head = struct.pack("<4sHHHHIIIIIII32s", b"PRG2", 1, 1, 100, 0, img.base, len(payload),
                       img.mem_size, img.entries["init"] - img.base, img.entries["update"] - img.base,
                       img.entries["draw"] - img.base, zlib.crc32(payload) & 0xFFFFFFFF,
                       name.encode().ljust(32, b"\0"))
    head += struct.pack("<IIIIIII", 0xFE1F7DA3, 0, 0, 0, 0, 0, 1)
    return head + payload


class TestDecoder(unittest.TestCase):
    def d(self, word, size=4):
        return decode.decode_at(word.to_bytes(size, "little"), 0, 0x40800000)

    def test_base_instructions(self):
        i = self.d(0x41F5D793)                 # srai a5, a1, 31
        self.assertEqual((i.op, i.rd, i.rs1, i.imm), ("srai", 15, 11, 31))
        i = self.d(0x02A6F833)                 # remu a6, a3, a0
        self.assertEqual((i.op, i.rd, i.rs1, i.rs2), ("remu", 16, 13, 10))
        i = self.d(0xFEA793E3)                 # bne a5, a0, -26
        self.assertEqual((i.op, i.rs1, i.rs2, i.imm), ("bne", 15, 10, -26))
        i = self.d(0xFFFFF097)                 # auipc ra, 0xfffff
        self.assertEqual((i.op, i.rd, i.imm), ("auipc", 1, -4096))

    def test_compressed_expand_to_base(self):
        i = self.d(0x1141, 2)                  # c.addi sp, -16
        self.assertEqual((i.op, i.rd, i.rs1, i.imm, i.size), ("addi", 2, 2, -16, 2))
        i = self.d(0xC606, 2)                  # c.swsp ra, 12(sp)
        self.assertEqual((i.op, i.rs1, i.rs2, i.imm), ("sw", 2, 1, 12))
        i = self.d(0x8302, 2)                  # c.jr t1
        self.assertEqual((i.op, i.rd, i.rs1), ("jalr", 0, 6))
        i = self.d(0x40B2, 2)                  # c.lwsp ra, 12(sp)
        self.assertEqual((i.op, i.rd, i.rs1, i.imm), ("lw", 1, 2, 12))
        i = self.d(0xFAE5, 2)                  # c.bnez a3, -8
        self.assertEqual((i.op, i.rs1, i.rs2, i.imm), ("bne", 13, 0, -16))

    def test_illegal(self):
        with self.assertRaises(decode.DecodeError):
            self.d(0x0000, 2)
        with self.assertRaises(decode.DecodeError):
            self.d(0xFFFFFFFF)


class TestAssembler(unittest.TestCase):
    def test_encodings_decode_back(self):
        src = (".section .text\n.global t_init\n.global t_update\n.global t_draw\n"
               "t_init:\n li a0, 0x12345\n la a1, val\n lw a2, 4(a1)\n bgt a0, a2, 1f\n"
               " neg a3, a0\n1: call prg32_gfx_clear\n ret\nt_update: ret\nt_draw: ret\n"
               ".section .data\nval: .word 1, 2\n")
        img = asm.Assembler(src, "t.S").assemble()
        ops = []
        a = img.entries["init"]
        for _ in range(9):
            ins = decode.decode_at(img.data, a - img.base, a)
            ops.append(ins.op)
            a += ins.size
        self.assertEqual(ops, ["lui", "addi", "auipc", "addi", "lw", "blt", "sub", "auipc", "jalr"])

    def test_imports_become_abi_stubs(self):
        img = asm.assemble_file(SEM)
        _, prog = recomp.recompile(img)
        self.assertEqual(sorted(prog.imports.values()), [181])     # prg32_debug

    def test_self_modifying_code_is_refused(self):
        src = ".text\nf_init:\n la t0, f_init\n sw zero, 0(t0)\n ret\nf_update: ret\nf_draw: ret\n"
        with self.assertRaises(asm.AsmError) as cm:
            asm.Assembler(src, "f.S").assemble()
        self.assertIn("self-modifying", str(cm.exception))

    def test_unknown_call_is_refused(self):
        src = ".text\ng_init:\n call memset\n ret\ng_update: ret\ng_draw: ret\n"
        with self.assertRaises(asm.AsmError):
            asm.Assembler(src, "g.S").assemble()


class TestPrg32Reader(unittest.TestCase):
    def test_round_trip_and_damage(self):
        img = asm.assemble_file(SEM)
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "sem.prg32"
            p.write_bytes(pack_prg32(img))
            cart = prg32file.read(p)
            self.assertEqual(cart.image.entries, img.entries)
            self.assertEqual(cart.image.data, img.data)
            bad = bytearray(p.read_bytes())
            bad[-1] ^= 0xFF
            p.write_bytes(bytes(bad))
            with self.assertRaises(prg32file.CartridgeError):
                prg32file.read(p)


class TestMarshalling(unittest.TestCase):
    def test_actor_layout_matches_the_abi_offsets(self):
        size, _, fields = thunks._layout_of("prg32_platform_actor_t")
        offs = {f.name: f.offset for f in fields}
        self.assertEqual(size, 24)
        self.assertEqual([offs[k] for k in ("x", "y", "vx", "vy", "w", "h", "state", "layer")],
                         [0, 4, 8, 12, 16, 18, 20, 22])

    def test_every_abi_function_has_a_thunk(self):
        from prg32retro import abi_data
        code = thunks.imports_code(range(len(abi_data.NAMES)))
        for i in range(len(abi_data.NAMES)):
            self.assertIn(f"static void rv_imp_{i}(void)", code)


@unittest.skipUnless(HAVE_CC, "no host C compiler")
class TestRecompiledSemantics(unittest.TestCase):
    """The semantics cartridge, lifted from .S and recompiled from .prg32, on the host."""

    def run_cart(self, path: Path, tmp: Path) -> list[str]:
        proj = projmod.load(path, tmp / "load")
        exe = target_host.build(proj, tmp / "build", tmp / "dist")[0]
        res = target_host.run(exe, tmp / "out", frames=2)
        self.assertEqual(res.returncode, 0, res.stderr)
        return (tmp / "out" / "debug.log").read_text().split("\n")[:len(SEM_EXPECTED)]

    def test_lifted_assembly(self):
        with tempfile.TemporaryDirectory() as t:
            self.assertEqual(self.run_cart(SEM, Path(t)), SEM_EXPECTED)

    def test_recompiled_binary(self):
        with tempfile.TemporaryDirectory() as t:
            p = Path(t) / "sem.prg32"
            p.write_bytes(pack_prg32(asm.assemble_file(SEM)))
            self.assertEqual(self.run_cart(p, Path(t)), SEM_EXPECTED)

    def test_all_thunks_compile(self):
        """Every import thunk compiles against the runtime headers (host compiler)."""
        import subprocess
        from prg32retro import abi_data, runtime_build as rb
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        img = asm.assemble_file(SEM)
        prog = recomp.Program(img)
        prog.discover()
        prog.imports.update({0x40900000 + 20 * i: i for i in range(len(abi_data.NAMES))})
        text = recomp.emit_c(prog, "all")
        with tempfile.TemporaryDirectory() as t:
            src = Path(t) / "all.c"
            src.write_text(text)
            r = subprocess.run([cc, "-std=gnu99", "-fsyntax-only", "-Wall", "-Werror=implicit-function-declaration",
                                "-Wno-unused-function", "-Wno-unused-label", "-I", str(rb.INCLUDE), str(src)],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-2000:])


if __name__ == "__main__":
    unittest.main()
