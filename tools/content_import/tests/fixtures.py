"""Synthetic binary fixture builders (XEX2, ARK v3/v5/v6, XDVDFS, ISO, GoD, DTB, MIDI).

Zero copyrighted game bytes: every fixture is synthesized from format specs.
"""
from pathlib import Path
import struct

from content_import.dtb import encrypt
from content_import.sources.xdvdfs import BLOCK, DATA_PER_SUB, MAGIC, SECTOR


def make_xex2(title_id: int, version: int = 0x01000000) -> bytes:
    """Build a minimal valid XEX2 header containing the Execution Info title ID."""
    # Header: magic(4) + flags(4) + pe_offset(4) + res(4) + cert_offset(4) + opt_count(4)
    # 1 optional header entry at 0x18: key=0x00040006, value=0x30 (offset to exec info)
    buf = bytearray(0x60)
    buf[0:4] = b"XEX2"
    struct.pack_into(">I", buf, 0x14, 1)
    struct.pack_into(">II", buf, 0x18, 0x00040006, 0x30)
    # Execution info at 0x30: media_id(4), version(4), base_version(4), title_id(4)
    struct.pack_into(">IIII", buf, 0x30, 0x11223344, version, version, title_id)
    return bytes(buf)


def make_god_header(title_id: int, *, enhanced: bool = False, start_block: int = 0) -> bytes:
    """Build a minimal GoD container header (LIVE, content_type=0x7000)."""
    buf = bytearray(0x400)
    buf[0:4] = b"LIVE"
    struct.pack_into(">II", buf, 0x340, 0xA000, 0x7000)
    struct.pack_into(">I", buf, 0x360, title_id)
    buf[0x391] = 0x40 if enhanced else 0
    buf[0x395:0x398] = start_block.to_bytes(3, "little")
    struct.pack_into(">I", buf, 0x39D, 1)  # data files
    struct.pack_into(">I", buf, 0x3A9, 1)  # SVOD volume
    return bytes(buf)


def make_ark(
    version: int,
    files: dict[str, bytes],
    *,
    part_limit: int | None = None,
    seed: int = 0x13572468,
    ark_base: str = "main_xbox",
) -> tuple[bytes, dict[str, bytes]]:
    """Build an encrypted Harmonix ARK v3/v5/v6 header + part files.

    Returns (raw_encrypted_hdr, {part_filename: part_bytes}).
    """
    sorted_items = sorted(files.items())
    blob = bytearray()
    entries_meta: list[tuple[int, int, str, str]] = []
    for path, data in sorted_items:
        off = len(blob)
        blob.extend(data)
        if "/" in path:
            d, nm = path.rsplit("/", 1)
        else:
            d, nm = "", path
        entries_meta.append((off, len(data), d, nm))

    if part_limit and len(blob) > part_limit:
        parts = [bytes(blob[i:i + part_limit]) for i in range(0, len(blob), part_limit)]
    else:
        parts = [bytes(blob)]

    part_names = [f"gen/{ark_base}_{i}.ark" for i in range(len(parts))]
    part_sizes = [len(p) for p in parts]

    # Build string table + offsets
    strings: dict[str, int] = {}
    strtab = bytearray()
    str_offs: list[int] = []

    def intern(s: str) -> int:
        if s not in strings:
            strings[s] = len(str_offs)
            str_offs.append(len(strtab))
            strtab.extend(s.encode("latin-1") + b"\0")
        return strings[s]

    indexed = [(off, sz, intern(nm), intern(d)) for off, sz, d, nm in entries_meta]

    hdr = bytearray()
    hdr += struct.pack("<I", version)
    if version >= 6:
        hdr += struct.pack("<I", 1)
        hdr += b"\x00" * 16
    hdr += struct.pack("<II", len(parts), len(parts))
    for sz in part_sizes:
        hdr += struct.pack("<I", sz)
    if version >= 5:
        hdr += struct.pack("<I", len(part_names))
        for nm in part_names:
            b = nm.encode("latin-1")
            hdr += struct.pack("<I", len(b)) + b
    if version >= 6:
        hdr += struct.pack("<I", len(parts))
        for _ in parts:
            hdr += struct.pack("<I", 0)
    hdr += struct.pack("<I", len(strtab)) + strtab
    hdr += struct.pack("<I", len(str_offs))
    for o in str_offs:
        hdr += struct.pack("<I", o)
    hdr += struct.pack("<I", len(indexed))
    for off, sz, nm_i, d_i in indexed:
        if version >= 5:
            hdr += struct.pack("<QIIII", off, nm_i, d_i, sz, 0)
        else:
            hdr += struct.pack("<IIIII", off, nm_i, d_i, sz, 0)

    raw_hdr = encrypt(bytes(hdr), seed=seed)
    part_map = {f"{ark_base}_{i}.ark": p for i, p in enumerate(parts)}
    return raw_hdr, part_map


def make_xdvdfs(files: dict[str, bytes], *, first_sector: int = 0) -> bytes:
    """Build a minimal valid XDVDFS image (partition base = 0) containing `files`.

    Its sectors are numbered from `first_sector`, as a GoD copy's with a start block are."""
    # Group files into nested directory dicts
    root: dict = {}
    for path, data in sorted(files.items()):
        parts = path.split("/")
        cur = root
        for comp in parts[:-1]:
            cur = cur.setdefault(comp, {})
        cur[parts[-1]] = data

    # Sectors 0..31 unused, sector 32 = volume header, sectors 33+ = directories & files
    sectors: list[bytearray] = [bytearray(SECTOR) for _ in range(33)]

    def alloc(payload: bytes) -> tuple[int, int]:
        if not payload:
            return 0, 0
        start = len(sectors)
        padded = payload + b"\0" * ((-len(payload)) % SECTOR)
        for i in range(0, len(padded), SECTOR):
            sectors.append(bytearray(padded[i:i + SECTOR]))
        return first_sector + start, len(payload)

    def build_dir(tree: dict) -> tuple[int, int]:
        # Build flat records linked via right-child chain (valid BST for sorted names).
        records: list[tuple[str, int, int, int]] = []
        for name in sorted(tree):
            val = tree[name]
            if isinstance(val, dict):
                st, sz = build_dir(val)
                records.append((name, st, sz, 0x10))
            else:
                st, sz = alloc(val)
                records.append((name, st, sz, 0x00))

        # Precompute byte offsets (4-byte aligned)
        offsets = []
        cur = 0
        for name, _, _, _ in records:
            offsets.append(cur)
            rec_len = 14 + len(name.encode("latin-1"))
            cur += (rec_len + 3) & ~3

        buf = bytearray(cur)
        for i, (name, st, sz, attr) in enumerate(records):
            enc = name.encode("latin-1")
            left = 0
            right = (offsets[i + 1] // 4) if i + 1 < len(records) else 0
            struct.pack_into("<HHIIBB", buf, offsets[i], left, right, st, sz, attr, len(enc))
            buf[offsets[i] + 14:offsets[i] + 14 + len(enc)] = enc
        return alloc(bytes(buf))

    root_sector, root_size = build_dir(root)
    sectors[32][0:20] = MAGIC
    struct.pack_into("<II", sectors[32], 20, root_sector, root_size)
    sectors[32][SECTOR - 20:SECTOR] = MAGIC
    return b"".join(sectors)


def write_god_copy(
    root_dir: Path,
    title_id: int,
    xdvdfs_bytes: bytes,
    hash_name: str = "AABBCCDD",
    *,
    enhanced: bool = False,
    start_block: int = 0,
) -> Path:
    """Write a synthetic GoD layout `<root>/<tid>/00007000/<hash>` + `<hash>.data/Data0000`.

    `enhanced` is the layout of the Xbox's own copies: the volume's header first, then the
    sectors from the start block on."""
    if enhanced:
        start_block = 16
        xdvdfs_bytes = xdvdfs_bytes[32 * SECTOR:34 * SECTOR] + xdvdfs_bytes[32 * SECTOR:]
    tid_str = f"{title_id:08X}"
    god_dir = root_dir / tid_str / "00007000"
    data_dir = god_dir / f"{hash_name}.data"
    data_dir.mkdir(parents=True, exist_ok=True)
    (god_dir / hash_name).write_bytes(
        make_god_header(title_id, enhanced=enhanced, start_block=start_block)
    )

    # Pack 4 KiB blocks into Data0000 (header: 2 hash blocks, then groups of 1 sub-hash + DATA_PER_SUB data blocks)
    padded = xdvdfs_bytes + b"\0" * ((-len(xdvdfs_bytes)) % BLOCK)
    n_blocks = len(padded) // BLOCK
    out = bytearray()
    out.extend(b"\0" * (2 * BLOCK))  # master hash tables (unused by reader)
    for b in range(n_blocks):
        if b > 0 and b % DATA_PER_SUB == 0:
            out.extend(b"\0" * BLOCK)  # sub hash table
        out.extend(padded[b * BLOCK:(b + 1) * BLOCK])
    (data_dir / "Data0000").write_bytes(out)
    return root_dir / tid_str


def write_iso_copy(path: Path, xdvdfs_bytes: bytes, *, partition_base: int = 0) -> Path:
    """Write a synthetic .iso with an XDVDFS volume at `partition_base`."""
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "wb") as f:
        if partition_base:
            f.seek(partition_base)
        f.write(xdvdfs_bytes)
    return path


def dtb_array(*nodes: bytes) -> bytes:
    return struct.pack("<hi", len(nodes), 0) + b"".join(nodes)


def dtb_list(*nodes: bytes) -> bytes:
    return struct.pack("<i", 0x10) + dtb_array(*nodes)


def dtb_text(text: str, kind: int = 5) -> bytes:
    encoded = text.encode("latin-1")
    return struct.pack("<ii", kind, len(encoded)) + encoded


def dtb_int(value: int) -> bytes:
    return struct.pack("<ii", 0, value)


def make_test_midi() -> bytes:
    """Valid MIDI with a tempo change at tick 480 and [end] at tick 960 -> 1500 ms."""
    tempo = bytes.fromhex("00 ff 51 03 07 a1 20 83 60 ff 51 03 0f 42 40 00 ff 2f 00")
    events = bytes.fromhex("00 ff 03 06") + b"EVENTS"
    events += bytes.fromhex("87 40 ff 01 05") + b"[end]" + bytes.fromhex("83 60 ff 2f 00")
    return (
        b"MThd" + struct.pack(">IHHH", 6, 1, 2, 480)
        + b"MTrk" + struct.pack(">I", len(tempo)) + tempo
        + b"MTrk" + struct.pack(">I", len(events)) + events
    )


def make_songs_dtb(songs: list[tuple[str, str, int | None]], *, encrypted: bool = True) -> bytes:
    """Build a synthetic `songs/gen/songs.dtb` from [(shortname, title, song_id_or_None)]."""
    entries = []
    for short, title, song_id in songs:
        fields = [
            dtb_text(short),
            dtb_list(dtb_text("name"), dtb_text(title, 0x12)),
            dtb_list(dtb_text("song"), dtb_list(dtb_text("name"), dtb_text(f"songs/{short}/{short}", 0x12))),
            dtb_list(dtb_text("format"), dtb_int(4)),
        ]
        if song_id is not None:
            fields.append(dtb_list(dtb_text("song_id"), dtb_int(song_id)))
        entries.append(dtb_list(*fields))
    plain = b"\x01" + dtb_array(*entries)
    return encrypt(plain) if encrypted else plain


def make_disc_files(
    game: str,
    songs: list[tuple[str, str, int | None]],
    *,
    extra_ark_files: dict[str, bytes] | None = None,
    part_limit: int | None = None,
    corrupt_midi_for: set[str] | None = None,
) -> tuple[dict[str, bytes], bytes]:
    """Build disc files (`default.xex`, `gen/main_xbox.hdr`, `gen/main_xbox_*.ark`) for RB1/RB2/RB3."""
    meta = {
        "rb1": (0x45410829, 3),
        "rb2": (0x45410869, 5),
        "rb3": (0x45410914, 6),
    }
    title_id, ark_ver = meta[game]
    ark_files: dict[str, bytes] = {
        "songs/gen/songs.dtb": make_songs_dtb(songs, encrypted=True),
    }
    corrupt = corrupt_midi_for or set()
    midi = make_test_midi()
    for short, _, _ in songs:
        ark_files[f"songs/{short}/{short}.mid"] = b"BAD!" if short in corrupt else midi
        ark_files[f"songs/{short}/{short}.mogg"] = b"MOGG" + (short.encode("ascii") * 64)
        ark_files[f"songs/{short}/gen/{short}.milo_xbox"] = b"MILO" + short.encode("ascii")
    if extra_ark_files:
        ark_files.update(extra_ark_files)

    raw_hdr, parts = make_ark(ark_ver, ark_files, part_limit=part_limit)
    disc_files = {
        "default.xex": make_xex2(title_id),
        "gen/main_xbox.hdr": raw_hdr,
        "videos/intro.bik": b"BIKi" + game.encode("ascii"),
    }
    for nm, data in parts.items():
        disc_files[f"gen/{nm}"] = data
    return disc_files, raw_hdr
