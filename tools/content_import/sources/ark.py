"""Harmonix ARK v3/v5/v6 header parser and archive reader (pure stdlib)."""
from __future__ import annotations

from bisect import bisect_right
from itertools import accumulate
from pathlib import Path
import struct

from ..dtb import decrypt


class ArkError(ValueError):
    """Raised when an ARK header or segment cannot be parsed or read."""


def parse_header(buf: bytes) -> tuple[int, list[int], list[str], list[tuple[int, int, int, str]], int]:
    """Parse a decrypted ARK v3/v4/v5/v6 header.

    Returns (version, part_sizes, ark_names, entries, trailing_bytes), where
    each entry is (global_offset, size, inflated_size, posix_path).
    """
    pos = 0

    def u32() -> int:
        nonlocal pos
        if pos + 4 > len(buf):
            raise ArkError("truncated ARK header")
        v = struct.unpack_from("<I", buf, pos)[0]
        pos += 4
        return v

    ver = u32()
    if ver not in (3, 4, 5, 6):
        raise ArkError(f"unsupported ARK version {ver}")
    if ver >= 6:
        u32()       # key count / unknown (1)
        pos += 16   # 16-byte hash/key
    _nark = u32()
    nark2 = u32()
    sizes = [u32() for _ in range(nark2)]
    ark_names: list[str] = []
    if ver >= 5:
        for _ in range(u32()):
            n = u32()
            if pos + n > len(buf):
                raise ArkError("truncated ARK part name")
            ark_names.append(buf[pos:pos + n].decode("latin-1"))
            pos += n
    if ver >= 6:
        checksum_count = u32()
        pos += 4 * checksum_count
    strsize = u32()
    if pos + strsize > len(buf):
        raise ArkError("truncated ARK string table")
    strtab = buf[pos:pos + strsize]
    pos += strsize
    offs = [u32() for _ in range(u32())]

    def get_str(idx: int) -> str:
        o = offs[idx]
        end = strtab.index(b"\0", o)
        return strtab[o:end].decode("latin-1")

    entry_count = u32()
    entries: list[tuple[int, int, int, str]] = []
    for _ in range(entry_count):
        if ver >= 5:
            if pos + 8 > len(buf):
                raise ArkError("truncated ARK entry")
            off = struct.unpack_from("<Q", buf, pos)[0]
            pos += 8
        else:
            off = u32()
        name_i, dir_i, size, inflated = u32(), u32(), u32(), u32()
        d = get_str(dir_i)
        nm = get_str(name_i)
        path = f"{d}/{nm}" if d else nm
        entries.append((off, size, inflated, path))
    return ver, sizes, ark_names, entries, len(buf) - pos


def parse_encrypted_header(raw_hdr: bytes):
    """Decrypt and parse an encrypted .hdr buffer."""
    return parse_header(decrypt(raw_hdr))


class StreamArk:
    """Read files directly from ARK segments inside an XDVDFS stream (GoD or ISO)."""

    def __init__(self, stream, disc_files: dict[str, tuple[int, int]], hdr_path: str):
        self.stream = stream
        self.hdr_path = hdr_path
        hdr_off, hdr_size = disc_files[hdr_path]
        self.raw_hdr = stream.read(hdr_off, hdr_size)
        self.version, self.sizes, self.ark_names, entries, _ = parse_encrypted_header(self.raw_hdr)

        disc_lower = {k.lower(): (k, v) for k, v in disc_files.items()}
        if self.ark_names:
            arks = []
            for name in self.ark_names:
                key = f"gen/{Path(name).name}".lower()
                if key not in disc_lower:
                    raise ArkError(f"missing ARK segment {key}")
                arks.append(disc_lower[key][1][0])
        else:
            arks = [
                disc_files[p][0]
                for p in sorted(disc_files)
                if p.lower().startswith("gen/") and p.lower().endswith(".ark")
            ]
        if len(arks) != len(self.sizes):
            raise ArkError(
                f"ARK segment count mismatch: header lists {len(self.sizes)}, found {len(arks)}"
            )
        self.segments = arks
        self.bases = list(accumulate(self.sizes, initial=0))
        self.entries: dict[str, tuple[int, int]] = {}
        self.original_paths: dict[str, str] = {}
        for off, size, _inflated, path in entries:
            norm = path.replace("\\", "/").lstrip("./")
            low = norm.lower()
            self.entries[low] = (off, size)
            self.original_paths[low] = norm

    def list(self) -> list[str]:
        return sorted(self.entries)

    def read(self, path: str) -> bytes:
        key = path.replace("\\", "/").lstrip("./").lower()
        if key not in self.entries:
            raise FileNotFoundError(path)
        offset, size = self.entries[key]
        out = bytearray()
        while size:
            part = bisect_right(self.bases, offset) - 1
            if part < 0 or part >= len(self.segments):
                raise ArkError(f"ARK offset {offset} out of range for {path}")
            count = min(size, self.bases[part + 1] - offset)
            out.extend(self.stream.read(self.segments[part] + offset - self.bases[part], count))
            offset += count
            size -= count
        return bytes(out)


class DirArk:
    """Read files directly from ARK segments in an extracted disc folder (`gen/*.hdr`)."""

    def __init__(self, disc_dir: Path, hdr_path: Path):
        self.disc_dir = Path(disc_dir)
        self.hdr_path = Path(hdr_path)
        self.raw_hdr = self.hdr_path.read_bytes()
        self.version, self.sizes, self.ark_names, entries, _ = parse_encrypted_header(self.raw_hdr)

        gen_dir = self.hdr_path.parent
        by_lower = {p.name.lower(): p for p in gen_dir.iterdir() if p.is_file()}
        if self.ark_names:
            arks = []
            for name in self.ark_names:
                key = Path(name).name.lower()
                if key not in by_lower:
                    raise ArkError(f"missing ARK segment {gen_dir / name}")
                arks.append(by_lower[key])
        else:
            arks = sorted(
                (p for p in gen_dir.iterdir() if p.is_file() and p.suffix.lower() == ".ark"),
                key=lambda p: p.name.lower(),
            )
        if len(arks) != len(self.sizes):
            raise ArkError(
                f"ARK segment count mismatch: header lists {len(self.sizes)}, found {len(arks)}"
            )
        self.segments = arks
        self.bases = list(accumulate(self.sizes, initial=0))
        self.entries: dict[str, tuple[int, int]] = {}
        self.original_paths: dict[str, str] = {}
        for off, size, _inflated, path in entries:
            norm = path.replace("\\", "/").lstrip("./")
            low = norm.lower()
            self.entries[low] = (off, size)
            self.original_paths[low] = norm

    def list(self) -> list[str]:
        return sorted(self.entries)

    def read(self, path: str) -> bytes:
        key = path.replace("\\", "/").lstrip("./").lower()
        if key not in self.entries:
            raise FileNotFoundError(path)
        offset, size = self.entries[key]
        out = bytearray()
        while size:
            part = bisect_right(self.bases, offset) - 1
            if part < 0 or part >= len(self.segments):
                raise ArkError(f"ARK offset {offset} out of range for {path}")
            count = min(size, self.bases[part + 1] - offset)
            with open(self.segments[part], "rb") as f:
                f.seek(offset - self.bases[part])
                chunk = f.read(count)
            if len(chunk) != count:
                raise ArkError(f"truncated ARK segment {self.segments[part]}")
            out.extend(chunk)
            offset += count
            size -= count
        return bytes(out)
