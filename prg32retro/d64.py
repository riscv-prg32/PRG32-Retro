"""Write a 1541 disk image (.d64, 35 tracks) holding PRG files. Pure Python."""
from __future__ import annotations

from pathlib import Path

TRACKS = 35
DIR_TRACK = 18
INTERLEAVE = 10


def sectors_in(track: int) -> int:
    if track <= 17:
        return 21
    if track <= 24:
        return 19
    if track <= 30:
        return 18
    return 17


def _offset(track: int, sector: int) -> int:
    return (sum(sectors_in(t) for t in range(1, track)) + sector) * 256


def _petscii_name(name: str) -> bytes:
    out = bytearray()
    for ch in name.upper()[:16]:
        c = ord(ch)
        out.append(c if 32 <= c <= 95 else ord("_"))
    return bytes(out) + b"\xa0" * (16 - len(out))


class D64:
    def __init__(self, disk_name: str, disk_id: str = "32"):
        self.image = bytearray(_offset(TRACKS + 1, 0))
        self.free = {t: set(range(sectors_in(t))) for t in range(1, TRACKS + 1)}
        self.entries: list[bytes] = []
        self.name = _petscii_name(disk_name)
        self.disk_id = (disk_id.upper() + "  ")[:2].encode("ascii")
        self.free[DIR_TRACK] -= {0, 1}

    def _alloc(self, track: int, start: int) -> int | None:
        n = sectors_in(track)
        for i in range(n):
            s = (start + i) % n
            if s in self.free[track]:
                self.free[track].discard(s)
                return s
        return None

    def _tracks(self):
        # Like the 1541: outward from the directory track.
        for d in range(1, TRACKS):
            for t in (DIR_TRACK - d, DIR_TRACK + d):
                if 1 <= t <= TRACKS:
                    yield t

    def add_prg(self, name: str, data: bytes):
        chunks = [data[i:i + 254] for i in range(0, len(data), 254)] or [b""]
        blocks = []
        sector = 0
        for track in self._tracks():
            while len(blocks) < len(chunks):
                s = self._alloc(track, sector)
                if s is None:
                    break
                blocks.append((track, s))
                sector = s + INTERLEAVE
            if len(blocks) == len(chunks):
                break
            sector = 0
        if len(blocks) < len(chunks):
            raise ValueError("disk full")
        for i, ((t, s), chunk) in enumerate(zip(blocks, chunks)):
            off = _offset(t, s)
            if i + 1 < len(blocks):
                nt, ns = blocks[i + 1]
                self.image[off:off + 2] = bytes((nt, ns))
            else:
                self.image[off:off + 2] = bytes((0, len(chunk) + 1))
            self.image[off + 2:off + 2 + len(chunk)] = chunk
        entry = bytearray(30)
        entry[0] = 0x82                     # PRG, closed
        entry[1], entry[2] = blocks[0]
        entry[3:19] = _petscii_name(name)
        entry[28] = len(blocks) & 0xFF
        entry[29] = len(blocks) >> 8
        if len(self.entries) >= 8 * (sectors_in(DIR_TRACK) - 1):
            raise ValueError("directory full")
        self.entries.append(bytes(entry))

    def to_bytes(self) -> bytes:
        img = self.image
        # Directory sectors 18/1, 18/4, 18/7, ... (8 entries each)
        dir_sectors = []
        for i in range(0, max(1, len(self.entries)), 8):
            s = 1 + 3 * (i // 8)
            if s != 1:
                self.free[DIR_TRACK].discard(s)
            dir_sectors.append((s, self.entries[i:i + 8]))
        for n, (s, entries) in enumerate(dir_sectors):
            off = _offset(DIR_TRACK, s)
            block = bytearray(256)
            if n + 1 < len(dir_sectors):
                block[0], block[1] = DIR_TRACK, dir_sectors[n + 1][0]
            else:
                block[0], block[1] = 0, 0xFF
            for j, e in enumerate(entries):
                block[j * 32 + 2:j * 32 + 32] = e
            img[off:off + 256] = block
        # BAM at 18/0
        bam = bytearray(256)
        bam[0], bam[1], bam[2] = DIR_TRACK, 1, 0x41
        for t in range(1, TRACKS + 1):
            bits = 0
            for s in self.free[t]:
                bits |= 1 << s
            o = 4 * t
            bam[o] = len(self.free[t])
            bam[o + 1:o + 4] = bytes((bits & 0xFF, (bits >> 8) & 0xFF, (bits >> 16) & 0xFF))
        bam[0x90:0xA0] = self.name
        bam[0xA0:0xA2] = b"\xa0\xa0"
        bam[0xA2:0xA4] = self.disk_id
        bam[0xA4] = 0xA0
        bam[0xA5:0xA7] = b"2A"
        bam[0xA7:0xAB] = b"\xa0" * 4
        img[_offset(DIR_TRACK, 0):_offset(DIR_TRACK, 0) + 256] = bam
        return bytes(img)


def write_d64(path: Path, disk_name: str, files: list[tuple[str, bytes]]):
    disk = D64(disk_name)
    for name, data in files:
        disk.add_prg(name, data)
    Path(path).write_bytes(disk.to_bytes())


def read_prg(image: bytes, name: str) -> bytes:
    """Read a file back (used by the tests)."""
    want = _petscii_name(name)
    t, s = DIR_TRACK, 1
    while t:
        blk = image[_offset(t, s):_offset(t, s) + 256]
        for j in range(8):
            e = blk[j * 32 + 2:j * 32 + 32]
            if e[0] & 0x07 == 2 and e[3:19] == want:
                out = bytearray()
                ft, fs = e[1], e[2]
                while ft:
                    b = image[_offset(ft, fs):_offset(ft, fs) + 256]
                    if b[0]:
                        out += b[2:]
                    else:
                        out += b[2:b[1] + 1]
                    ft, fs = b[0], b[1]
                return bytes(out)
        t, s = blk[0], blk[1]
    raise KeyError(name)
