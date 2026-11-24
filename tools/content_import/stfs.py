"""Read and write Xbox 360 STFS packages (CON/LIVE/PIRS) in pure stdlib.

Writer produces deterministic single-song STFS packages for band3's disc
importer; reader inspects existing packages (e.g. --reference export packages
and round-trip tests).
"""
import hashlib
import os
import struct
import tempfile
from pathlib import Path

BLOCK = 4096
HASH_GROUP = 170
END_OF_CHAIN = 0xFFFFFF
STFS_MAGICS = (b"CON ", b"LIVE", b"PIRS")

GAMES = {
    1: (b"CON ", 1, 0x45410829),
    2: (b"LIVE", 2, 0x45410914),
}


def read_stfs_header_info(path: Path) -> dict | None:
    """Return {magic, content_type, title_id} if path starts with an STFS header."""
    try:
        with open(path, "rb") as f:
            h = f.read(0x370)
    except OSError:
        return None
    if len(h) < 0x364 or h[:4] not in STFS_MAGICS:
        return None
    header_size, content_type = struct.unpack_from(">II", h, 0x340)
    title_id = struct.unpack_from(">I", h, 0x360)[0]
    return {
        "magic": h[:4].decode("ascii"),
        "header_size": header_size,
        "content_type": content_type,
        "title_id": title_id,
    }


def file_blocks(files: dict[str, bytes]):
    """Build the one-block directory and lay out each file contiguously."""
    table = bytearray(BLOCK)
    blocks: list[bytes | None] = [None]
    next_blocks = [END_OF_CHAIN]
    folders: dict[tuple[str, ...], int] = {}
    entries = 0

    def entry(name: str, parent: int, payload: bytes | None = None) -> int:
        nonlocal entries
        encoded = name.encode("ascii")
        if entries >= BLOCK // 64 or not 0 < len(encoded) <= 40:
            raise ValueError("too many STFS entries or an invalid entry name")
        index = entries
        entries += 1
        start = index * 64
        table[start:start + len(encoded)] = encoded
        table[start + 0x28] = len(encoded) | (0x80 if payload is None else 0x40)
        struct.pack_into(">H", table, start + 0x32, parent)
        if payload is not None:
            first = len(blocks)
            count = (len(payload) + BLOCK - 1) // BLOCK
            table[start + 0x29:start + 0x32] = (
                count.to_bytes(3, "little") * 2 + first.to_bytes(3, "little")
            )
            struct.pack_into(">I", table, start + 0x34, len(payload))
            blocks.extend(
                payload[i:i + BLOCK].ljust(BLOCK, b"\0")
                for i in range(0, len(payload), BLOCK)
            )
            if count:
                next_blocks.extend(range(first + 1, first + count))
                next_blocks.append(END_OF_CHAIN)
        return index

    for path, payload in sorted(files.items()):
        *parents, name = path.split("/")
        parent = 0xFFFF
        for depth, component in enumerate(parents, 1):
            folder = tuple(parents[:depth])
            if folder not in folders:
                folders[folder] = entry(component, parent)
            parent = folders[folder]
        entry(name, parent, payload)
    blocks[0] = bytes(table)
    return blocks, next_blocks


def hash_tables(blocks: list[bytes], next_blocks: list[int]):
    if len(blocks) > HASH_GROUP ** 2:
        raise ValueError("song is too large for a two-level STFS package")
    parent = bytearray(BLOCK)
    groups = []
    for start in range(0, len(blocks), HASH_GROUP):
        group = bytearray(BLOCK)
        for i in range(start, min(start + HASH_GROUP, len(blocks))):
            struct.pack_into(
                ">20sI", group, (i - start) * 24,
                hashlib.sha1(blocks[i]).digest(), 0x80000000 | next_blocks[i],
            )
        struct.pack_into(
            ">20sI", parent, len(groups) * 24,
            hashlib.sha1(group).digest(), 0x80000000,
        )
        groups.append(group)
    return parent if len(groups) > 1 else None, groups


def package_header(name: str, game: int, count: int, root_table: bytes) -> bytearray:
    magic, content_type, title_id = GAMES[game]
    header = bytearray(0xA000)
    header[:4] = magic
    struct.pack_into(">QII", header, 0x22C, 0xFFFFFFFFFFFFFFFF, 1, 1)
    struct.pack_into(">IIIQ", header, 0x340, len(header), content_type, 2, count * BLOCK)
    struct.pack_into(">I", header, 0x360, title_id)
    # Read-only block layout, one file table block at logical block zero.
    struct.pack_into("<BBBH", header, 0x379, 0x24, 0, 1, 1)
    header[0x381:0x395] = hashlib.sha1(root_table).digest()
    struct.pack_into(">I", header, 0x395, count)
    title = name[:100].encode("utf-16be")
    header[0x411:0x411 + len(title)] = title
    header[0x32C:0x340] = hashlib.sha1(header[0x344:]).digest()
    return header


def write_package(
    path: Path,
    name: str,
    game: int,
    files: dict[str, bytes],
    *,
    overwrite: bool = False,
) -> tuple[str, int]:
    """Publish a complete STFS package atomically.

    Returns (sha256_hex, size_bytes) computed while writing. If overwrite is
    False, raises FileExistsError if path already exists.
    """
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    blocks, links = file_blocks(files)
    parent, groups = hash_tables(blocks, links)
    header = package_header(name, game, len(blocks), groups[0] if parent is None else parent)

    digest = hashlib.sha256()
    total_size = 0

    def emit(stream, chunk: bytes | bytearray):
        nonlocal total_size
        stream.write(chunk)
        digest.update(chunk)
        total_size += len(chunk)

    stream = tempfile.NamedTemporaryFile(dir=path.parent, suffix=".part", delete=False)
    scratch = Path(stream.name)
    try:
        with stream:
            emit(stream, header)
            for group, table in enumerate(groups):
                if group == 1:
                    emit(stream, parent)
                emit(stream, table)
                for blk in blocks[group * HASH_GROUP:(group + 1) * HASH_GROUP]:
                    emit(stream, blk)
        if overwrite:
            os.replace(scratch, path)
        elif os.name == "nt":
            os.rename(scratch, path)
        else:
            os.link(scratch, path)
    finally:
        scratch.unlink(missing_ok=True)
    return digest.hexdigest(), total_size


class StfsReader:
    """Read-only STFS package reader (CON/LIVE/PIRS)."""

    def __init__(self, path: Path | str):
        self.f = open(path, "rb")
        try:
            h = self.f.read(0x1000)
            if len(h) < 0x39D or h[:4] not in STFS_MAGICS:
                raise ValueError("not an STFS package")
            header_size = struct.unpack_from(">I", h, 0x340)[0]
            vd = h[0x379:0x379 + 0x24]
            self.data_start = (header_size + 0xFFF) & 0xF000
            self.shift = 0 if (vd[2] & 1) else 1
            ft_blocks = struct.unpack_from("<H", vd, 3)[0]
            ft_start = vd[5] | (vd[6] << 8) | (vd[7] << 16)
            self.files = self._table(
                self._read(ft_start, ft_blocks, ft_blocks * 0x1000, False)
            )
        except Exception:
            self.f.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def close(self):
        self.f.close()

    def _block_offset(self, block: int) -> int:
        s = self.shift
        n = (((block + 0xAA) // 0xAA) << s) + block
        if block >= 0xAA:
            n += ((block + 0x70E4) // 0x70E4) << s
            if block >= 0x70E4:
                n += 1 << s
        return self.data_start + (n << 12)

    def _next_block(self, block: int) -> int:
        s = self.shift
        num = 0
        if block >= 0xAA:
            num = (block // 0xAA) * (0xAB if s == 0 else 0xAC)
            num += ((block // 0x70E4) + 1) << s
            if block >= 0x70E4:
                num += 1 << s
        self.f.seek(self.data_start + (num << 12) + (block % 0xAA) * 0x18)
        entry = self.f.read(0x18)
        if len(entry) < 0x18:
            raise ValueError("block chain leaves the file")
        return (entry[0x15] << 16) | (entry[0x16] << 8) | entry[0x17]

    def _read(self, start: int, count: int, size: int, contiguous: bool) -> bytes:
        out = bytearray()
        block = start
        for _ in range(count):
            self.f.seek(self._block_offset(block))
            out += self.f.read(0x1000)
            block = block + 1 if contiguous else self._next_block(block)
        return bytes(out[:size])

    @staticmethod
    def _table(raw: bytes) -> list[dict]:
        entries = []
        for i in range(0, len(raw), 0x40):
            rec = raw[i:i + 0x40]
            if len(rec) < 0x40:
                break
            flags = rec[0x28]
            nlen = flags & 0x3F
            if nlen == 0:
                continue
            name = rec[:nlen].decode("latin-1", "replace")
            blocks = rec[0x29] | (rec[0x2A] << 8) | (rec[0x2B] << 16)
            start = rec[0x2F] | (rec[0x30] << 8) | (rec[0x31] << 16)
            parent = struct.unpack_from(">H", rec, 0x32)[0]
            size = struct.unpack_from(">I", rec, 0x34)[0]
            entries.append({
                "name": name,
                "dir": bool(flags & 0x80),
                "contiguous": bool(flags & 0x40),
                "blocks": blocks,
                "start": start,
                "parent": parent,
                "size": size,
            })
        for entry in entries:
            parts = [entry["name"]]
            parent = entry["parent"]
            seen = set()
            while parent != 0xFFFF and parent < len(entries) and parent not in seen:
                seen.add(parent)
                parts.append(entries[parent]["name"])
                parent = entries[parent]["parent"]
            entry["path"] = "/".join(reversed(parts))
        return entries

    def read(self, entry: dict) -> bytes:
        return self._read(
            entry["start"], entry["blocks"], entry["size"], entry["contiguous"]
        )
