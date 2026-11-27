"""Shared Rock Band 1 & Rock Band 2 disc-song builder (pure stdlib).

Reads song assets and `songs/gen/songs.dtb` from a `Copy`, converts metadata to
Rock Band 3's format, skips songs the player already owns (by `song_id` or
`shortname`), and writes deterministic single-song STFS packages into
`<out>/songs/rb<N>-<shortname>.stfs` (or directly into `<out>` when
`flat_out=True` for the legacy developer CLI).
"""
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass, field
from pathlib import Path
import re
import struct
from typing import Callable
import zlib

from ..dtb import ARRAY, DtbPrinter, decrypt, parse_dtb
from ..sources.copy import Copy
from ..stfs import StfsReader, write_package

CATALOG = "songs/gen/songs.dtb"
SHORTNAME = re.compile(r"[a-z0-9_]+", re.IGNORECASE | re.ASCII)
DTA_TOKEN = re.compile(rb';[^\r\n]*|"(?:\\.|[^"\\])*"|\x27[^\x27]*\x27|[()]|[^()\s;]+')
SONG_ID_RE = re.compile(r"\(\s*song_id\s+(\d+)\s*\)")

RECIPES_VERSION = 1


@dataclass
class BuiltFile:
    relpath: str
    sha256: str
    size: int


@dataclass
class SongBuildResult:
    items_built: list[str] = field(default_factory=list)
    items_skipped: list[str] = field(default_factory=list)
    items_failed: dict[str, str] = field(default_factory=dict)
    files: list[BuiltFile] = field(default_factory=list)


def read_catalog(data: bytes) -> dict[str, dict[str, str]]:
    """Index the DTB's original DTA expressions by song shortname and field name."""
    candidates = [data]
    try:
        candidates.append(decrypt(data))
    except ValueError:
        pass
    for raw in candidates:
        try:
            items = parse_dtb(raw)
            printer = DtbPrinter(raw)
            printer.take("<h")
            printer.take("<i")
            catalog: dict[str, dict[str, str]] = {}
            for item in items:
                kind = struct.unpack_from("<i", raw, printer.pos)[0]
                if (
                    kind != ARRAY
                    or not isinstance(item, list)
                    or not item
                    or not isinstance(item[0], str)
                    or not SHORTNAME.fullmatch(item[0])
                ):
                    printer.node(1)
                    continue
                printer.take("<i")
                count = printer.take("<h")
                printer.take("<i")
                printer.node(2)
                if count != len(item):
                    raise ValueError("inconsistent DTB array length")
                fields: dict[str, str] = {}
                for fld in item[1:]:
                    expression = printer.node(2)
                    if isinstance(fld, list) and fld and isinstance(fld[0], str):
                        fields[fld[0]] = expression
                if "name" in fields and "song" in fields:
                    catalog[item[0].lower()] = fields
            if catalog:
                return catalog
        except (IndexError, RecursionError, struct.error, ValueError):
            continue
    raise ValueError("could not read the disc's song catalog")


def midi_vlq(track: bytes, offset: int) -> tuple[int, int]:
    value = 0
    for _ in range(4):
        byte = track[offset]
        offset += 1
        value = (value << 7) | (byte & 0x7F)
        if byte < 0x80:
            return value, offset
    raise ValueError("invalid MIDI variable-length quantity")


def midi_timing(track: bytes):
    """Return chart [end] tick, tempo changes, and the last tick in one track."""
    offset = tick = 0
    running = None
    tempos = []
    end = None
    while offset < len(track):
        delta, offset = midi_vlq(track, offset)
        tick += delta
        status = track[offset]
        if status >= 0x80:
            offset += 1
        elif running is None:
            raise ValueError("MIDI event has no running status")
        else:
            status = running
        if status < 0xF0:
            running = status
            offset += 1 if (status >> 4) in (0xC, 0xD) else 2
        elif status in (0xFF, 0xF0, 0xF7):
            kind = track[offset] if status == 0xFF else None
            size, offset = midi_vlq(track, offset + (kind is not None))
            event = track[offset:offset + size]
            offset += size
            if kind == 0x51 and size == 3:
                tempos.append((tick, int.from_bytes(event, "big")))
            elif kind in (1, 6) and event == b"[end]":
                end = tick
        else:
            raise ValueError("unsupported MIDI event")
        if offset > len(track):
            raise ValueError("truncated MIDI event")
    return end, tempos, tick


def midi_length_ms(midi: bytes) -> int:
    """Convert the authored [end] tick to milliseconds using the MIDI tempo map."""
    magic, header_size, _, tracks, division = struct.unpack_from(">4sIHHH", midi)
    if magic != b"MThd" or header_size < 6 or not 0 < division < 0x8000:
        raise ValueError("expected a MIDI chart with ticks per quarter note")
    offset = 8 + header_size
    ends, tempos = [], []
    last_tick = 0
    for _ in range(tracks):
        magic, size = struct.unpack_from(">4sI", midi, offset)
        offset += 8
        if magic != b"MTrk" or offset + size > len(midi):
            raise ValueError("missing or truncated MIDI track")
        end, changes, tick = midi_timing(midi[offset:offset + size])
        offset += size
        if end is not None:
            ends.append(end)
        tempos.extend(changes)
        last_tick = max(last_tick, tick)

    end = min(ends, default=last_tick)
    previous, tempo, total = 0, 500_000, 0
    for tick, change in sorted(tempos, key=lambda entry: entry[0]):
        if tick >= end:
            break
        total += (tick - previous) * tempo
        previous, tempo = tick, change
    return round((total + (end - previous) * tempo) / (division * 1000))


def extract_song_id(fields: dict[str, str]) -> int | None:
    expr = fields.get("song_id")
    if not expr:
        return None
    m = SONG_ID_RE.search(expr)
    return int(m.group(1)) if m else None


def extract_song_id_from_dta(data: bytes) -> int | None:
    m = SONG_ID_RE.search(data.decode("latin-1", "replace"))
    return int(m.group(1)) if m else None


def fallback_rb2_song_id(shortname: str) -> int:
    return 1_000_000_000 + zlib.crc32(f"rb2:{shortname}".encode()) % 1_000_000_000


def make_metadata(shortname: str, original: dict[str, str], game_num: int, midi: bytes) -> bytes:
    fields = dict(original)
    fields["game_origin"] = f"(game_origin rb{game_num})"
    if game_num == 1:
        fields.update(
            downloaded="(downloaded TRUE)",
            exported="(exported TRUE)",
            song_location="(song_location 2)",
        )
    else:
        fields.update(format="(format 10)", version="(version 2)")
        if "song_length" not in fields:
            fields["song_length"] = f"(song_length {midi_length_ms(midi)})"
        fields.setdefault("song_id", f"(song_id {fallback_rb2_song_id(shortname)})")
    return (f"({shortname}\n  " + "\n  ".join(fields.values()) + "\n)\n").encode("latin-1")


def reference_entries(data: bytes) -> dict[str, bytes]:
    """Keep the original expressions and encoding from a text export catalog."""
    entries: dict[str, bytes] = {}
    depth = 0
    start = 0
    key = None
    for token in DTA_TOKEN.finditer(data):
        value = token.group()
        if value == b"(":
            if depth == 0:
                start = token.start()
                key = None
            depth += 1
        elif value == b")":
            depth -= 1
            if depth == 0 and key:
                entries[key] = data[start:token.end()] + b"\n"
        elif depth == 1 and key is None and not value.startswith(b";"):
            key = value.strip(b"'").decode("latin-1").lower()
    if depth or not entries:
        raise ValueError("could not read the reference songs.dta")
    return entries


def read_reference(path: Path | str) -> dict[str, bytes]:
    with StfsReader(path) as package:
        for entry in package.files:
            if entry["path"] == "songs/songs.dta" and not entry["dir"]:
                return reference_entries(package.read(entry))
    raise ValueError(f"{path} does not contain songs/songs.dta")


def reference_matches_disc(data: bytes, shortname: str) -> bool:
    """Check that the reference will open the files included in this package."""
    fields: list[bytes | None] = []
    paths: dict[bytes, str] = {}
    for token in DTA_TOKEN.finditer(data):
        value = token.group()
        if value.startswith(b";"):
            continue
        if value == b"(":
            fields.append(None)
        elif value == b")":
            if not fields:
                return False
            fields.pop()
        elif fields and fields[-1] is None:
            fields[-1] = value.strip(b"'")
        elif len(fields) == 3 and fields[1] == b"song" and fields[2] in (b"name", b"midi_file"):
            paths[fields[2]] = value.strip(b"'\x22").decode("latin-1").replace("\\", "/").lower()
    expected = f"songs/{shortname}/{shortname}"
    return (
        paths.get(b"name") == expected
        and paths.get(b"midi_file", expected + ".mid") == expected + ".mid"
    )


def song_assets(copy: Copy, catalog: dict[str, dict[str, str]]) -> dict[str, list[str]]:
    """Only include catalog entries with both a playable chart and audio."""
    files: dict[str, list[str]] = {name: [] for name in catalog}
    for path in copy.list():
        parts = path.split("/")
        if len(parts) >= 3 and parts[0] == "songs" and parts[1] in files:
            files[parts[1]].append(path)
    return {
        name: paths
        for name, paths in files.items()
        if all(f"songs/{name}/{name}{ext}" in paths for ext in (".mid", ".mogg"))
    }


def list_songs(copy: Copy) -> list[str]:
    catalog = read_catalog(copy.read(CATALOG))
    return sorted(song_assets(copy, catalog))


def build_songs(
    copy: Copy,
    game_num: int,
    out_root: Path,
    *,
    only_songs: list[str] | None = None,
    skip_song_ids: set[int] | None = None,
    skip_shortnames: set[str] | None = None,
    reference_path: Path | None = None,
    jobs: int = 1,
    overwrite: bool = True,
    flat_out: bool = False,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> SongBuildResult:
    """Build single-song STFS packages for RB1 or RB2 from `copy`.

    When `flat_out=False` (the default for Content Import), packages are written
    to `<out_root>/songs/rb<N>-<shortname>.stfs` and `BuiltFile.relpath` is
    relative to `out_root` (`songs/rb<N>-<shortname>.stfs`).
    """
    catalog = read_catalog(copy.read(CATALOG))
    available = song_assets(copy, catalog)
    if only_songs:
        songs = list(dict.fromkeys(name.lower() for name in only_songs))
        missing = [name for name in songs if name not in available]
        if missing:
            raise ValueError("missing catalog entry, MIDI or MOGG for " + ", ".join(missing))
    else:
        songs = sorted(available)
    if not songs:
        raise ValueError("no disc songs with both MIDI and MOGG found")

    skip_ids = set(skip_song_ids or ())
    skip_names = {s.lower() for s in (skip_shortnames or ())}
    reference = read_reference(reference_path) if reference_path else {}

    out_root = Path(out_root)
    songs_dir = out_root if flat_out else out_root / "songs"
    songs_dir.mkdir(parents=True, exist_ok=True)

    total = len(songs)
    result = SongBuildResult()

    def build_one(name: str):
        filename = f"rb{game_num}-{name}.stfs"
        dest = songs_dir / filename
        relpath = filename if flat_out else f"songs/{filename}"

        if name in skip_names:
            return ("skipped", name, "already owned (shortname)", None)

        ref_meta = reference.get(name)
        if ref_meta is not None and not reference_matches_disc(ref_meta, name):
            ref_meta = None

        # Check song_id skip before reading large audio assets when possible.
        if ref_meta is not None:
            candidate_id = extract_song_id_from_dta(ref_meta)
        else:
            candidate_id = extract_song_id(catalog[name])
            if candidate_id is None and game_num == 2:
                candidate_id = fallback_rb2_song_id(name)
        if candidate_id is not None and candidate_id in skip_ids:
            return ("skipped", name, f"already owned (song_id {candidate_id})", None)

        if not overwrite and dest.exists():
            return ("skipped", name, "exists", None)

        assets = {asset: copy.read(asset) for asset in available[name]}
        metadata = ref_meta
        if metadata is None:
            metadata = make_metadata(name, catalog[name], game_num, assets[f"songs/{name}/{name}.mid"])
        assets["songs/songs.dta"] = metadata
        sha256, size = write_package(
            dest, f"Rock Band {game_num} Disc Import - {name}", game_num, assets, overwrite=overwrite
        )
        return ("built", name, None, BuiltFile(relpath=relpath, sha256=sha256, size=size))

    outcomes: list[tuple[str, str, str | None, BuiltFile | None]] = []
    done = 0

    def record(status: str, name: str, detail: str | None, built_file: BuiltFile | None):
        nonlocal done
        done += 1
        outcomes.append((status, name, detail, built_file))
        if on_progress:
            ev = {
                "stage": "progress",
                "type": "songs",
                "done": done,
                "total": total,
                "item": name,
            }
            if status == "skipped" and detail:
                ev["skipped"] = detail
            elif status == "failed" and detail:
                ev["error"] = detail
            on_progress(ev)

    worker_count = max(1, int(jobs))
    if worker_count == 1 or len(songs) <= 1:
        for name in songs:
            try:
                status, nm, detail, bf = build_one(name)
                record(status, nm, detail, bf)
            except Exception as exc:  # noqa: BLE001
                record("failed", name, str(exc), None)
    else:
        with ThreadPoolExecutor(max_workers=worker_count) as pool:
            futures = {pool.submit(build_one, name): name for name in songs}
            for fut in as_completed(futures):
                name = futures[fut]
                try:
                    status, nm, detail, bf = fut.result()
                    record(status, nm, detail, bf)
                except Exception as exc:  # noqa: BLE001
                    record("failed", name, str(exc), None)

    # Sort results deterministically by shortname regardless of worker completion order.
    for status, name, detail, bf in sorted(outcomes, key=lambda o: o[1]):
        if status == "built" and bf is not None:
            result.items_built.append(name)
            result.files.append(bf)
        elif status == "skipped":
            result.items_skipped.append(name)
        elif status == "failed":
            result.items_failed[name] = detail or "unknown error"

    return result
