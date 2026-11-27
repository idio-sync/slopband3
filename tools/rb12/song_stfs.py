"""Write the single-song STFS packages used by band3's disc importer."""
import hashlib
import os
import struct
import tempfile
from pathlib import Path

BLOCK = 4096
HASH_GROUP = 170
END_OF_CHAIN = 0xFFFFFF
GAMES = {
    1: (b"CON ", 1, 0x45410829),
    2: (b"LIVE", 2, 0x45410914),
}


def file_blocks(files):
    """Build the one-block directory and lay out each file contiguously."""
    table = bytearray(BLOCK)
    blocks = [None]
    next_blocks = [END_OF_CHAIN]
    folders = {}
    entries = 0

    def entry(name, parent, payload=None):
        nonlocal entries
        name = name.encode("ascii")
        if entries >= BLOCK // 64 or not 0 < len(name) <= 40:
            raise ValueError("too many STFS entries or an invalid entry name")
        index = entries
        entries += 1
        start = index * 64
        table[start:start + len(name)] = name
        table[start + 0x28] = len(name) | (0x80 if payload is None else 0x40)
        struct.pack_into(">H", table, start + 0x32, parent)
        if payload is not None:
            first = len(blocks)
            count = (len(payload) + BLOCK - 1) // BLOCK
            table[start + 0x29:start + 0x32] = (
                count.to_bytes(3, "little") * 2 + first.to_bytes(3, "little")
            )
            struct.pack_into(">I", table, start + 0x34, len(payload))
            blocks.extend(payload[i:i + BLOCK].ljust(BLOCK, b"\0")
                          for i in range(0, len(payload), BLOCK))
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


def hash_tables(blocks, next_blocks):
    if len(blocks) > HASH_GROUP ** 2:
        raise ValueError("song is too large for a two-level STFS package")
    parent = bytearray(BLOCK)
    groups = []
    for start in range(0, len(blocks), HASH_GROUP):
        group = bytearray(BLOCK)
        for i in range(start, min(start + HASH_GROUP, len(blocks))):
            struct.pack_into(">20sI", group, (i - start) * 24,
                             hashlib.sha1(blocks[i]).digest(), 0x80000000 | next_blocks[i])
        struct.pack_into(">20sI", parent, len(groups) * 24, hashlib.sha1(group).digest(), 0x80000000)
        groups.append(group)
    return parent if len(groups) > 1 else None, groups


def package_header(name, game, count, root_table):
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


def write_package(path, name, game, files):
    """Publish a complete package and fail if the destination already exists."""
    blocks, links = file_blocks(files)
    parent, groups = hash_tables(blocks, links)
    header = package_header(name, game, len(blocks), groups[0] if parent is None else parent)
    stream = tempfile.NamedTemporaryFile(dir=path.parent, suffix=".part", delete=False)
    scratch = Path(stream.name)
    try:
        with stream:
            stream.write(header)
            for group, table in enumerate(groups):
                if group == 1:
                    stream.write(parent)
                stream.write(table)
                stream.writelines(blocks[group * HASH_GROUP:(group + 1) * HASH_GROUP])
        if os.name == "nt":
            os.rename(scratch, path)
        else:
            os.link(scratch, path)
    finally:
        scratch.unlink(missing_ok=True)
