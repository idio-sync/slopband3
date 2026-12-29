"""Read-only Games on Demand (GoD), Xbox 360 ISO, and XDVDFS volume readers."""
import os
import struct
import threading
from pathlib import Path

BLOCK = 0x1000
DATA_PER_SUB = 0xCC           # data blocks after each sub hash table
SUBS_PER_FILE = 0xCB          # sub hash tables per DataNNNN file
DATA_PER_FILE = DATA_PER_SUB * SUBS_PER_FILE
SECTOR = 0x800
VOLUME_SECTOR = 32            # the volume's header: its magic, then the root folder
ENHANCED_LAYOUT = 0x40        # in a GoD header's flags: see GodStream.volume_places
MAGIC = b"MICROSOFT*XBOX*MEDIA"

# Known Xbox 360 XDVDFS partition base offsets:
#   0x0        - raw XDVDFS image
#   0xFB20, 0x20600 - images other tools cut
#   0xFD90000  - Redump / standard XGD2
#   0x2080000  - XGD3
#   0x18300000 - XGD1
#   0x1FB20000 - alternate XGD2 offset
PARTITION_BASES = (0, 0xFB20, 0x20600, 0xFD90000, 0x2080000, 0x18300000, 0x1FB20000)


class VolumeError(ValueError):
    """Raised when an XDVDFS/GoD/ISO volume cannot be opened or parsed."""


class GodStream:
    """Thread-safe random-access reader over a GoD `.data` folder (Data0000..)."""

    def __init__(self, data_dir: Path | str):
        self.data_dir = Path(data_dir)
        names = sorted(
            n for n in os.listdir(self.data_dir)
            if n.startswith("Data") and (self.data_dir / n).is_file()
        )
        if not names:
            raise VolumeError(f"no GoD DataNNNN files found in {self.data_dir}")
        self.files = [open(self.data_dir / n, "rb") for n in names]
        self.base = 0
        self._lock = threading.Lock()
        self.enhanced, self.start_block = self._read_header()

    def _read_header(self) -> tuple[bool, int]:
        """(layout, first block kept) from the container header beside `<hash>.data`."""
        try:
            with open(self.data_dir.with_suffix(""), "rb") as f:
                h = f.read(0x398)
        except OSError:
            return False, 0
        if len(h) < 0x398 or h[:4] not in (b"LIVE", b"PIRS", b"CON "):
            return False, 0
        return bool(h[0x391] & ENHANCED_LAYOUT), int.from_bytes(h[0x395:0x398], "little")

    def volume_places(self) -> list[tuple[int, int]]:
        """Where the volume may be, as (offset of its header, offset of its sector 0)."""
        first = 2 * self.start_block * SECTOR
        places = [(VOLUME_SECTOR * SECTOR, -first)]
        if self.enhanced:
            # the header is kept apart, in two sectors before the first kept
            places.insert(0, (0, 2 * SECTOR - first))
        return places

    def close(self):
        for f in self.files:
            try:
                f.close()
            except OSError:
                pass
        self.files.clear()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def _block_unlocked(self, n: int) -> bytes:
        file_idx = n // DATA_PER_FILE
        if file_idx < 0 or file_idx >= len(self.files):
            raise EOFError(f"GoD block {n} out of range")
        f = self.files[file_idx]
        r = n % DATA_PER_FILE
        sub, idx = divmod(r, DATA_PER_SUB)
        f.seek((2 + sub * (DATA_PER_SUB + 1) + idx) * BLOCK)
        return f.read(BLOCK)

    def read(self, off: int, size: int) -> bytes:
        with self._lock:
            pos = off + self.base
            out = bytearray()
            while size > 0:
                b, o = divmod(pos, BLOCK)
                chunk = self._block_unlocked(b)[o:o + size]
                if not chunk:
                    raise EOFError(hex(pos))
                out += chunk
                pos += len(chunk)
                size -= len(chunk)
            return bytes(out)


class IsoStream:
    """Thread-safe random-access reader over a raw or Redump Xbox 360 .iso."""

    def __init__(self, iso_path: Path | str):
        self.iso_path = Path(iso_path)
        self._file = open(self.iso_path, "rb")
        self._file.seek(0, os.SEEK_END)
        self.size = self._file.tell()
        self.base = 0
        self._lock = threading.Lock()

    def volume_places(self) -> list[tuple[int, int]]:
        """Where the volume may be, as (offset of its header, offset of its sector 0)."""
        return [(base + VOLUME_SECTOR * SECTOR, base) for base in PARTITION_BASES]

    def close(self):
        self._file.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def read(self, off: int, size: int) -> bytes:
        with self._lock:
            pos = off + self.base
            if pos < 0 or pos + size > self.size:
                raise EOFError(hex(pos))
            self._file.seek(pos)
            data = self._file.read(size)
            if len(data) != size:
                raise EOFError(hex(pos))
            return data


def find_volume(stream) -> tuple[int, int]:
    """Locate the XDVDFS header, set stream.base, and return (root_sector, root_size)."""
    for header, base in stream.volume_places():
        stream.base = 0
        try:
            if stream.read(header, len(MAGIC)) == MAGIC:
                root_sector, root_size = struct.unpack(
                    "<II", stream.read(header + len(MAGIC), 8)
                )
                stream.base = base
                return root_sector, root_size
        except (EOFError, IndexError, OSError):
            pass
    raise VolumeError("no XDVDFS volume found")


def walk(stream, sector: int, size: int, prefix: str = ""):
    """Yield (relative_posix_path, start_sector, byte_size) for every file in an XDVDFS tree."""
    if size == 0:
        return
    data = stream.read(sector * SECTOR, size)
    seen: set[int] = set()
    stack = [0]
    while stack:
        off = stack.pop()
        if off in seen or off + 14 > len(data):
            continue
        seen.add(off)
        left, right, start, length, attr, nlen = struct.unpack_from("<HHIIBB", data, off)
        if left == 0xFFFF and right == 0xFFFF:
            continue
        if off + 14 + nlen > len(data):
            continue
        name = data[off + 14:off + 14 + nlen].decode("latin-1")
        path = prefix + name
        if attr & 0x10:
            if length:
                yield from walk(stream, start, length, path + "/")
        else:
            yield path, start, length
        if left:
            stack.append(left * 4)
        if right:
            stack.append(right * 4)
