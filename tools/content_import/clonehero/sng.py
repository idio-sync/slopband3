"""Reading .sng song containers (pure stdlib).

Written from the SNG File Specification in mdsitton/SngFileFormat's README
(github.com/mdsitton/SngFileFormat, MIT License, Copyright (c) 2023 Matthew
Sitton; checked 2026-11-28). Little-endian throughout:

    header    "SNGPKG", uint32 version, 16-byte xorMask
    metadata  uint64 length, uint64 count, count x (int32 keyLen, key,
              int32 valueLen, value)                       (UTF-8)
    fileIndex uint64 length, uint64 count, count x (byte nameLen, name,
              uint64 contentsLen, uint64 contentsIndex)   (index from the
              start of the file)
    fileData  uint64 length, then the masked file bytes

A file's byte i is stored XORed with xorMask[i % 16] ^ (i & 0xFF).

The metadata is what song.ini would hold (the container has no song.ini);
keys are returned lowercased, as ini.read_song_ini returns them.
"""
from __future__ import annotations

from dataclasses import dataclass
import io
from pathlib import Path
import struct
from typing import BinaryIO

MAGIC = b"SNGPKG"
HEADER = struct.Struct("<6sI16s")
MAX_COUNT = 1_000_000


def _keystream(mask: bytes) -> bytes:
    return bytes(mask[i % 16] ^ (i & 0xFF) for i in range(256))


def unmask(data: bytes, mask: bytes) -> bytes:
    """A file's stored bytes -> its contents (also the other way round)."""
    if not data:
        return b""
    key = _keystream(mask)
    stream = (key * (len(data) // 256 + 1))[:len(data)]
    value = int.from_bytes(data, "little") ^ int.from_bytes(stream, "little")
    return value.to_bytes(len(data), "little")


@dataclass
class SngEntry:
    name: str
    size: int
    offset: int


class SngFile:
    """An open .sng: `metadata`, `entries` by name (as stored), and `read`.
    File data is read only when asked for."""

    def __init__(self, source: str | Path | bytes | BinaryIO):
        if isinstance(source, (bytes, bytearray)):
            self._fp: BinaryIO = io.BytesIO(bytes(source))
            self._owned = True
        elif isinstance(source, (str, Path)):
            self._fp = open(source, "rb")
            self._owned = True
        else:
            self._fp = source
            self._owned = False
        try:
            self._parse()
        except Exception:
            self.close()
            raise

    def _read(self, n: int) -> bytes:
        data = self._fp.read(n)
        if len(data) != n:
            raise ValueError("truncated .sng file")
        return data

    def _parse(self) -> None:
        fp = self._fp
        fp.seek(0, 2)
        self.file_size = fp.tell()
        fp.seek(0)
        magic, self.version, self.xor_mask = HEADER.unpack(self._read(HEADER.size))
        if magic != MAGIC:
            raise ValueError("not a .sng file (no SNGPKG header)")
        if self.version != 1:
            raise ValueError(f"unsupported .sng version {self.version}")

        meta_len, meta_count = struct.unpack("<QQ", self._read(16))
        if meta_len < 8 or meta_len - 8 > self.file_size or meta_count > MAX_COUNT:
            raise ValueError("bad .sng metadata section")
        block = self._read(meta_len - 8)
        pos = 0
        self.metadata: dict[str, str] = {}
        for _ in range(meta_count):
            key, pos = _string(block, pos)
            value, pos = _string(block, pos)
            self.metadata[key.strip().lower()] = value.strip()

        index_len, file_count = struct.unpack("<QQ", self._read(16))
        if index_len < 8 or index_len - 8 > self.file_size or file_count > MAX_COUNT:
            raise ValueError("bad .sng file index")
        block = self._read(index_len - 8)
        pos = 0
        self.entries: dict[str, SngEntry] = {}
        for _ in range(file_count):
            if pos >= len(block):
                raise ValueError("truncated .sng file index")
            n = block[pos]
            pos += 1
            raw = block[pos:pos + n]
            pos += n
            if len(raw) != n or pos + 16 > len(block):
                raise ValueError("truncated .sng file index")
            size, offset = struct.unpack_from("<QQ", block, pos)
            pos += 16
            name = raw.decode("utf-8", "replace").replace("\\", "/")
            if not name or name.startswith("/") or ".." in name.split("/"):
                raise ValueError(f"bad file name in .sng: {name!r}")
            if offset + size > self.file_size:
                raise ValueError(f"{name} runs past the end of the .sng")
            self.entries[name] = SngEntry(name, size, offset)
        struct.unpack("<Q", self._read(8))  # file data length

    def names(self) -> list[str]:
        return list(self.entries)

    def find(self, name: str) -> str | None:
        """The stored name matching `name` without minding case, or None."""
        if name in self.entries:
            return name
        lowered = name.lower()
        for stored in self.entries:
            if stored.lower() == lowered:
                return stored
        return None

    def read(self, name: str) -> bytes:
        stored = self.find(name)
        if stored is None:
            raise KeyError(name)
        entry = self.entries[stored]
        self._fp.seek(entry.offset)
        return unmask(self._read(entry.size), self.xor_mask)

    def close(self) -> None:
        if self._owned and self._fp is not None:
            self._fp.close()
            self._fp = None

    def __enter__(self) -> "SngFile":
        return self

    def __exit__(self, *exc) -> None:
        self.close()


def _string(block: bytes, pos: int) -> tuple[str, int]:
    if pos + 4 > len(block):
        raise ValueError("truncated .sng metadata")
    (n,) = struct.unpack_from("<i", block, pos)
    pos += 4
    if n < 0 or pos + n > len(block):
        raise ValueError("bad .sng metadata string")
    return block[pos:pos + n].decode("utf-8", "replace"), pos + n


def read_sng(source: str | Path | bytes) -> tuple[dict[str, str], dict[str, bytes]]:
    """A whole .sng: (metadata as song.ini keys, {file name: contents})."""
    with SngFile(source) as sng:
        return dict(sng.metadata), {name: sng.read(name) for name in sng.names()}


def build_sng(metadata: dict[str, str], files: dict[str, bytes], xor_mask: bytes = bytes(range(16)),
              version: int = 1) -> bytes:
    """A .sng holding `files` (used by the tests; the converter only reads)."""
    meta = bytearray()
    for key, value in metadata.items():
        k, v = key.encode("utf-8"), value.encode("utf-8")
        meta += struct.pack("<i", len(k)) + k + struct.pack("<i", len(v)) + v
    names = [(name.encode("utf-8"), data) for name, data in files.items()]
    index_len = 8 + sum(1 + len(n) + 16 for n, _ in names)
    start = HEADER.size + 16 + len(meta) + 8 + index_len + 8
    index = bytearray()
    offset = start
    for name, data in names:
        index += bytes([len(name)]) + name + struct.pack("<QQ", len(data), offset)
        offset += len(data)
    blob = b"".join(unmask(data, xor_mask) for _, data in names)
    return (HEADER.pack(MAGIC, version, xor_mask)
            + struct.pack("<QQ", len(meta) + 8, len(metadata)) + bytes(meta)
            + struct.pack("<QQ", index_len, len(names)) + bytes(index)
            + struct.pack("<Q", len(blob)) + blob)
