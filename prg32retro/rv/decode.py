"""RV32IMAC (+ Zicsr, Zifencei) instruction decoder.

Compressed (C) instructions are expanded to their base equivalents, so the
code generator sees one instruction set. Each instruction is an `Insn` with
its address and size. Field layouts follow the RISC-V Unprivileged ISA,
version 20191213, chapters 2 (RV32I), 7 (M), 8 (A) and 16 (C).
"""
from __future__ import annotations

from dataclasses import dataclass


class DecodeError(Exception):
    pass


@dataclass(frozen=True)
class Insn:
    addr: int
    size: int           # 2 or 4
    op: str             # base mnemonic: add, addi, lw, jal, ...
    rd: int = 0
    rs1: int = 0
    rs2: int = 0
    imm: int = 0
    raw: int = 0

    def __str__(self) -> str:
        return f"{self.addr:08x}: {self.op} rd=x{self.rd} rs1=x{self.rs1} rs2=x{self.rs2} imm={self.imm}"


def _sx(v: int, bits: int) -> int:
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def _b(v: int, hi: int, lo: int) -> int:
    return (v >> lo) & ((1 << (hi - lo + 1)) - 1)


BRANCH = {0: "beq", 1: "bne", 4: "blt", 5: "bge", 6: "bltu", 7: "bgeu"}
LOAD = {0: "lb", 1: "lh", 2: "lw", 4: "lbu", 5: "lhu"}
STORE = {0: "sb", 1: "sh", 2: "sw"}
OPIMM = {0: "addi", 2: "slti", 3: "sltiu", 4: "xori", 6: "ori", 7: "andi"}
OP = {(0, 0): "add", (0, 0x20): "sub", (1, 0): "sll", (2, 0): "slt", (3, 0): "sltu",
      (4, 0): "xor", (5, 0): "srl", (5, 0x20): "sra", (6, 0): "or", (7, 0): "and",
      (0, 1): "mul", (1, 1): "mulh", (2, 1): "mulhsu", (3, 1): "mulhu",
      (4, 1): "div", (5, 1): "divu", (6, 1): "rem", (7, 1): "remu"}
AMO = {0x02: "lr.w", 0x03: "sc.w", 0x01: "amoswap.w", 0x00: "amoadd.w", 0x04: "amoxor.w",
       0x0C: "amoand.w", 0x08: "amoor.w", 0x10: "amomin.w", 0x14: "amomax.w",
       0x18: "amominu.w", 0x1C: "amomaxu.w"}
CSR = {1: "csrrw", 2: "csrrs", 3: "csrrc", 5: "csrrwi", 6: "csrrsi", 7: "csrrci"}


def decode32(w: int, addr: int) -> Insn:
    opc = w & 0x7F
    rd, f3, rs1, rs2, f7 = _b(w, 11, 7), _b(w, 14, 12), _b(w, 19, 15), _b(w, 24, 20), _b(w, 31, 25)
    i_imm = _sx(w >> 20, 12)
    if opc == 0x37:
        return Insn(addr, 4, "lui", rd, imm=w & 0xFFFFF000, raw=w)
    if opc == 0x17:
        return Insn(addr, 4, "auipc", rd, imm=_sx(w & 0xFFFFF000, 32), raw=w)
    if opc == 0x6F:
        imm = (_b(w, 31, 31) << 20) | (_b(w, 19, 12) << 12) | (_b(w, 20, 20) << 11) | (_b(w, 30, 21) << 1)
        return Insn(addr, 4, "jal", rd, imm=_sx(imm, 21), raw=w)
    if opc == 0x67 and f3 == 0:
        return Insn(addr, 4, "jalr", rd, rs1, imm=i_imm, raw=w)
    if opc == 0x63 and f3 in BRANCH:
        imm = (_b(w, 31, 31) << 12) | (_b(w, 7, 7) << 11) | (_b(w, 30, 25) << 5) | (_b(w, 11, 8) << 1)
        return Insn(addr, 4, BRANCH[f3], rs1=rs1, rs2=rs2, imm=_sx(imm, 13), raw=w)
    if opc == 0x03 and f3 in LOAD:
        return Insn(addr, 4, LOAD[f3], rd, rs1, imm=i_imm, raw=w)
    if opc == 0x23 and f3 in STORE:
        imm = (f7 << 5) | rd
        return Insn(addr, 4, STORE[f3], rs1=rs1, rs2=rs2, imm=_sx(imm, 12), raw=w)
    if opc == 0x13:
        if f3 in OPIMM:
            return Insn(addr, 4, OPIMM[f3], rd, rs1, imm=i_imm, raw=w)
        if f3 == 1 and f7 == 0:
            return Insn(addr, 4, "slli", rd, rs1, imm=rs2, raw=w)
        if f3 == 5 and f7 in (0, 0x20):
            return Insn(addr, 4, "srli" if f7 == 0 else "srai", rd, rs1, imm=rs2, raw=w)
    if opc == 0x33 and (f3, f7) in OP:
        return Insn(addr, 4, OP[(f3, f7)], rd, rs1, rs2, raw=w)
    if opc == 0x0F:
        return Insn(addr, 4, "fence.i" if f3 == 1 else "fence", raw=w)
    if opc == 0x73:
        if w == 0x00000073:
            return Insn(addr, 4, "ecall", raw=w)
        if w == 0x00100073:
            return Insn(addr, 4, "ebreak", raw=w)
        if f3 in CSR:
            return Insn(addr, 4, CSR[f3], rd, rs1, imm=w >> 20, raw=w)
    if opc == 0x2F and f3 == 2 and (f7 >> 2) in AMO:
        return Insn(addr, 4, AMO[f7 >> 2], rd, rs1, rs2, raw=w)
    raise DecodeError(f"{addr:08x}: not an RV32IMAC instruction: {w:08x}")


def _creg(v: int) -> int:
    return 8 + (v & 7)


def decode16(h: int, addr: int) -> Insn:
    q, f3 = h & 3, _b(h, 15, 13)
    rd = _b(h, 11, 7)
    rs2 = _b(h, 6, 2)
    if h == 0:
        raise DecodeError(f"{addr:08x}: illegal instruction 0000")
    if q == 0:
        rdp, rs1p = _creg(_b(h, 4, 2)), _creg(_b(h, 9, 7))
        if f3 == 0:     # c.addi4spn
            imm = (_b(h, 10, 7) << 6) | (_b(h, 12, 11) << 4) | (_b(h, 5, 5) << 3) | (_b(h, 6, 6) << 2)
            if imm == 0:
                raise DecodeError(f"{addr:08x}: reserved c.addi4spn")
            return Insn(addr, 2, "addi", rdp, 2, imm=imm, raw=h)
        off = (_b(h, 5, 5) << 6) | (_b(h, 12, 10) << 3) | (_b(h, 6, 6) << 2)
        if f3 == 2:
            return Insn(addr, 2, "lw", rdp, rs1p, imm=off, raw=h)
        if f3 == 6:
            return Insn(addr, 2, "sw", rs1=rs1p, rs2=rdp, imm=off, raw=h)
    elif q == 1:
        imm6 = _sx((_b(h, 12, 12) << 5) | _b(h, 6, 2), 6)
        if f3 == 0:
            return Insn(addr, 2, "addi", rd, rd, imm=imm6, raw=h)     # c.nop / c.addi
        if f3 in (1, 5):    # c.jal / c.j
            imm = ((_b(h, 12, 12) << 11) | (_b(h, 8, 8) << 10) | (_b(h, 10, 9) << 8) |
                   (_b(h, 6, 6) << 7) | (_b(h, 7, 7) << 6) | (_b(h, 2, 2) << 5) |
                   (_b(h, 11, 11) << 4) | (_b(h, 5, 3) << 1))
            return Insn(addr, 2, "jal", 1 if f3 == 1 else 0, imm=_sx(imm, 12), raw=h)
        if f3 == 2:
            return Insn(addr, 2, "addi", rd, 0, imm=imm6, raw=h)      # c.li
        if f3 == 3:
            if rd == 2:     # c.addi16sp
                imm = ((_b(h, 12, 12) << 9) | (_b(h, 4, 3) << 7) | (_b(h, 5, 5) << 6) |
                       (_b(h, 2, 2) << 5) | (_b(h, 6, 6) << 4))
                if imm == 0:
                    raise DecodeError(f"{addr:08x}: reserved c.addi16sp")
                return Insn(addr, 2, "addi", 2, 2, imm=_sx(imm, 10), raw=h)
            if imm6 == 0:
                raise DecodeError(f"{addr:08x}: reserved c.lui")
            return Insn(addr, 2, "lui", rd, imm=(imm6 << 12) & 0xFFFFFFFF, raw=h)
        if f3 == 4:
            rdp = _creg(_b(h, 9, 7))
            f2 = _b(h, 11, 10)
            sh = (_b(h, 12, 12) << 5) | _b(h, 6, 2)
            if f2 == 0:
                return Insn(addr, 2, "srli", rdp, rdp, imm=sh & 31, raw=h)
            if f2 == 1:
                return Insn(addr, 2, "srai", rdp, rdp, imm=sh & 31, raw=h)
            if f2 == 2:
                return Insn(addr, 2, "andi", rdp, rdp, imm=imm6, raw=h)
            rs2p = _creg(_b(h, 4, 2))
            if _b(h, 12, 12) == 0:
                op = ("sub", "xor", "or", "and")[_b(h, 6, 5)]
                return Insn(addr, 2, op, rdp, rdp, rs2p, raw=h)
        if f3 in (6, 7):
            rs1p = _creg(_b(h, 9, 7))
            imm = ((_b(h, 12, 12) << 8) | (_b(h, 6, 5) << 6) | (_b(h, 2, 2) << 5) |
                   (_b(h, 11, 10) << 3) | (_b(h, 4, 3) << 1))
            return Insn(addr, 2, "beq" if f3 == 6 else "bne", rs1=rs1p, rs2=0, imm=_sx(imm, 9), raw=h)
    else:
        if f3 == 0:
            return Insn(addr, 2, "slli", rd, rd, imm=((_b(h, 12, 12) << 5) | rs2) & 31, raw=h)
        if f3 == 2:
            off = (_b(h, 3, 2) << 6) | (_b(h, 12, 12) << 5) | (_b(h, 6, 4) << 2)
            return Insn(addr, 2, "lw", rd, 2, imm=off, raw=h)
        if f3 == 6:
            off = (_b(h, 8, 7) << 6) | (_b(h, 12, 9) << 2)
            return Insn(addr, 2, "sw", rs1=2, rs2=rs2, imm=off, raw=h)
        if f3 == 4:
            if _b(h, 12, 12) == 0:
                if rs2 == 0:
                    if rd == 0:
                        raise DecodeError(f"{addr:08x}: reserved c.jr")
                    return Insn(addr, 2, "jalr", 0, rd, imm=0, raw=h)      # c.jr
                return Insn(addr, 2, "add", rd, 0, rs2, raw=h)             # c.mv
            if rs2 == 0:
                if rd == 0:
                    return Insn(addr, 2, "ebreak", raw=h)
                return Insn(addr, 2, "jalr", 1, rd, imm=0, raw=h)          # c.jalr
            return Insn(addr, 2, "add", rd, rd, rs2, raw=h)
    raise DecodeError(f"{addr:08x}: not an RV32C instruction: {h:04x}")


def decode_at(mem: bytes, offset: int, addr: int) -> Insn:
    if offset + 2 > len(mem):
        raise DecodeError(f"{addr:08x}: outside the image")
    h = mem[offset] | (mem[offset + 1] << 8)
    if h & 3 != 3:
        return decode16(h, addr)
    if offset + 4 > len(mem):
        raise DecodeError(f"{addr:08x}: outside the image")
    w = h | (mem[offset + 2] << 16) | (mem[offset + 3] << 24)
    if (w & 0x1F) == 0x1F:
        raise DecodeError(f"{addr:08x}: instructions longer than 32 bits are not RV32IMAC")
    return decode32(w, addr)
