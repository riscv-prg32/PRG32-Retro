"""Read a binary PRG32 cartridge (.prg32, header magic PRG2).

Layout (components/prg32/include/prg32.h, prg32_cart_header_v2_t, packed,
little-endian): magic, abi_major, abi_minor, header_size, flags, load_addr,
code_size, mem_size, init/update/draw offsets, payload CRC32, 32-byte name,
then (v2) abi_hash, required/optional features, isa_flags,
relocation_offset/count and import_model. The code payload follows the
header; an AUD0 audio block and a PRG32META trailer may follow it.
"""
from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass
from pathlib import Path

from .recomp import Image

HEADER_V1 = struct.Struct("<4sHHHHIIIIIII32s")
HEADER_V2_TAIL = struct.Struct("<IIIIIII")
FLAG_AUDIO = 1 << 2
IMPORT_ABI_TABLE = 1


class CartridgeError(Exception):
    pass


@dataclass
class Cartridge:
    name: str
    image: Image
    audio_block: bytes | None
    abi_hash: int
    import_model: int
    flags: int


def read(path: Path) -> Cartridge:
    data = Path(path).read_bytes()
    if len(data) < HEADER_V1.size or data[:4] != b"PRG2":
        raise CartridgeError(f"{Path(path).name} is not a PRG32 cartridge (no PRG2 header)")
    (magic, major, minor, hsize, flags, load, code_size, mem_size, init_o, update_o, draw_o,
     crc, name) = HEADER_V1.unpack_from(data, 0)
    abi_hash = import_model = 0
    reloc_count = 0
    if hsize >= HEADER_V1.size + HEADER_V2_TAIL.size:
        (abi_hash, _req, _opt, _isa, _reloc_off, reloc_count,
         import_model) = HEADER_V2_TAIL.unpack_from(data, HEADER_V1.size)
    if major != 1:
        raise CartridgeError(f"cartridge ABI major {major} is not supported (1 is)")
    payload = data[hsize:hsize + code_size]
    if len(payload) != code_size:
        raise CartridgeError("truncated cartridge: the code payload is shorter than the header says")
    if zlib.crc32(payload) & 0xFFFFFFFF != crc:
        raise CartridgeError("payload CRC32 mismatch: the cartridge is damaged")
    if reloc_count:
        raise CartridgeError("cartridge has relocations, which the PRG2 format reserves but no "
                             "builder emits yet")
    if import_model != IMPORT_ABI_TABLE:
        raise CartridgeError("legacy absolute-import cartridge: it calls fixed firmware addresses; "
                             "rebuild it as a portable cartridge")
    audio = None
    end = hsize + code_size
    if flags & FLAG_AUDIO and data[end:end + 4] == b"AUD0":
        size = struct.unpack_from("<I", data, end + 36)[0]   # AUDIO_BLOCK_SIZE_OFFSET
        audio = data[end:end + size]
    text = name.split(b"\0", 1)[0].decode("utf-8", "replace")
    img = Image(base=load, data=payload, mem_size=max(mem_size, code_size),
                entries={"init": load + init_o, "update": load + update_o, "draw": load + draw_o},
                name=text or Path(path).stem)
    return Cartridge(text, img, audio, abi_hash, import_model, flags)
