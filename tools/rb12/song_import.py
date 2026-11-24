"""Shared implementation for the Xbox 360 RB1 and RB2 disc-song import tools."""
import argparse
import re
import struct
import sys
import zlib
from bisect import bisect_right
from contextlib import ExitStack, closing
from itertools import accumulate
from pathlib import Path

import arkhdr
import arklist
import godfs
from song_stfs import write_package

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from read_game_config import ARRAY, DtbPrinter, decrypt, parse_dtb
from rv_import import Stfs

CATALOG = "songs/gen/songs.dtb"
SHORTNAME = re.compile(r"[a-z0-9_]+", re.IGNORECASE | re.ASCII)
DTA_TOKEN = re.compile(rb';[^\r\n]*|"(?:\\.|[^"\\])*"|\x27[^\x27]*\x27|[()]|[^()\s;]+')


class GodArchive:
    """Read files directly from the disc's ARK segments inside a GoD dump."""

    def __init__(self, path, stack, game):
        self.stream = godfs.GodStream(path)
        for stream in self.stream.files:
            stack.enter_context(stream)
        disc = {p: (sector * godfs.SECTOR, size)
                for p, sector, size in godfs.walk(self.stream, *godfs.find_volume(self.stream))}
        headers = [p for p in disc if p.startswith("gen/") and p.endswith(".hdr")]
        if len(headers) != 1:
            raise ValueError("expected one ARK header in the Xbox 360 disc dump")
        version, sizes, names, entries, _ = arklist.parse(
            arkhdr.decrypt(self.stream.read(*disc[headers[0]]))
        )
        expected = {1: 3, 2: 5}[game]
        if version != expected:
            raise ValueError(f"expected a Rock Band {game} Xbox 360 ARK (version {expected}), got {version}")
        arks = ([f"gen/{Path(name).name}" for name in names] if names else
                sorted(p for p in disc if p.startswith("gen/") and p.endswith(".ark")))
        self.segments = [disc[path][0] for path in arks]
        self.bases = list(accumulate(sizes, initial=0))
        if len(self.segments) != len(sizes):
            raise ValueError("disc archive is missing ARK segments")
        self.paths = {p.lower(): (offset, size) for offset, size, _, p in entries
                      if p.startswith("songs/")}

    def read(self, path):
        offset, size = self.paths[path]
        data = bytearray()
        while size:
            part = bisect_right(self.bases, offset) - 1
            count = min(size, self.bases[part + 1] - offset)
            data.extend(self.stream.read(self.segments[part] + offset - self.bases[part], count))
            offset += count
            size -= count
        return bytes(data)


class ExtractedArchive:
    def __init__(self, root):
        self.paths = {p.relative_to(root).as_posix().lower(): p
                      for p in (root / "songs").rglob("*") if p.is_file()}
        if CATALOG not in self.paths:
            raise ValueError(f"{root} must contain {CATALOG} or be a GoD .data directory")

    def read(self, path):
        return self.paths[path].read_bytes()


def read_catalog(data):
    """Index the DTB's original DTA expressions by song and field name."""
    for raw in (data, decrypt(data)):
        try:
            items = parse_dtb(raw)
            printer = DtbPrinter(raw)
            printer.take("<h")
            printer.take("<i")
            catalog = {}
            for item in items:
                kind = struct.unpack_from("<i", raw, printer.pos)[0]
                if (kind != ARRAY or not isinstance(item, list) or not item
                        or not isinstance(item[0], str) or not SHORTNAME.fullmatch(item[0])):
                    printer.node(1)
                    continue
                printer.take("<i")
                count = printer.take("<h")
                printer.take("<i")
                printer.node(2)
                if count != len(item):
                    raise ValueError("inconsistent DTB array length")
                fields = {}
                for field in item[1:]:
                    expression = printer.node(2)
                    if isinstance(field, list) and field and isinstance(field[0], str):
                        fields[field[0]] = expression
                if "name" in fields and "song" in fields:
                    catalog[item[0].lower()] = fields
            if catalog:
                return catalog
        except (IndexError, RecursionError, struct.error, ValueError):
            continue
    raise ValueError("could not read the disc's song catalog")


def midi_vlq(track, offset):
    value = 0
    for _ in range(4):
        byte = track[offset]
        offset += 1
        value = value << 7 | (byte & 0x7F)
        if byte < 0x80:
            return value, offset
    raise ValueError("invalid MIDI variable-length quantity")


def midi_timing(track):
    """Return chart markers, tempo changes and the last tick in one track."""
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
            offset += 1 if status >> 4 in (0xC, 0xD) else 2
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


def midi_length_ms(midi):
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


def make_metadata(shortname, original, game, midi):
    fields = dict(original)
    fields["game_origin"] = f"(game_origin rb{game})"
    if game == 1:
        fields.update(downloaded="(downloaded TRUE)", exported="(exported TRUE)",
                      song_location="(song_location 2)")
    else:
        fields.update(format="(format 10)", version="(version 2)")
        if "song_length" not in fields:
            fields["song_length"] = f"(song_length {midi_length_ms(midi)})"
        # RB2 disc entries typically omit IDs. Use a repeatable ID for stand-alone
        # imports; reference exports can carry Harmonix's IDs instead.
        fallback_id = 1_000_000_000 + zlib.crc32(f"rb2:{shortname}".encode()) % 1_000_000_000
        fields.setdefault("song_id", f"(song_id {fallback_id})")
    return (f"({shortname}\n  " + "\n  ".join(fields.values()) + "\n)\n").encode("latin-1")


def reference_entries(data):
    """Keep the original expressions and encoding from a text export catalog."""
    entries = {}
    depth = 0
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


def read_reference(path):
    with closing(Stfs(path)) as package:
        for entry in package.files:
            if entry["path"] == "songs/songs.dta" and not entry["dir"]:
                return reference_entries(package.read(entry))
    raise ValueError(f"{path} does not contain songs/songs.dta")


def reference_matches_disc(data, shortname):
    """Check that the reference will open the files included in this package."""
    fields = []
    paths = {}
    for token in DTA_TOKEN.finditer(data):
        value = token.group()
        if value.startswith(b";"):
            continue
        if value == b"(":
            fields.append(None)
        elif value == b")":
            fields.pop()
        elif fields[-1] is None:
            fields[-1] = value.strip(b"'")
        elif len(fields) == 3 and fields[1] == b"song" and fields[2] in (b"name", b"midi_file"):
            paths[fields[2]] = value.strip(b"'\x22").decode("latin-1").replace("\\", "/").lower()
    expected = f"songs/{shortname}/{shortname}"
    return paths.get(b"name") == expected and paths.get(b"midi_file", expected + ".mid") == expected + ".mid"


def song_assets(source, catalog):
    """Only include catalog entries with both a playable chart and audio."""
    files = {name: [] for name in catalog}
    for path in sorted(source.paths):
        parts = path.split("/")
        if len(parts) >= 3 and parts[0] == "songs" and parts[1] in files:
            files[parts[1]].append(path)
    return {
        name: paths for name, paths in files.items()
        if all(f"songs/{name}/{name}{ext}" in paths for ext in (".mid", ".mogg"))
    }


def run(game, args):
    with ExitStack() as stack:
        source = (GodArchive(args.source, stack, game) if args.source.suffix.lower() == ".data"
                  else ExtractedArchive(args.source))
        catalog = read_catalog(source.read(CATALOG))
        available = song_assets(source, catalog)
        if args.list:
            for name in sorted(available):
                print(name)
            return
        songs = list(dict.fromkeys(name.lower() for name in args.song)) if args.song else sorted(available)
        missing = [name for name in songs if name not in available]
        if missing:
            raise ValueError("missing catalog entry, MIDI or MOGG for " + ", ".join(missing))
        if not songs:
            raise ValueError("no disc songs with both MIDI and MOGG found")
        reference = read_reference(args.reference) if args.reference else {}
        args.out.mkdir(parents=True, exist_ok=True)
        for name in songs:
            path = args.out / f"rb{game}-{name}.stfs"
            if path.exists():
                print(f"Exists: {path}")
                continue
            assets = {asset: source.read(asset) for asset in available[name]}
            metadata = reference.get(name)
            if metadata is not None and not reference_matches_disc(metadata, name):
                print(f"Using disc metadata for {name}: reference paths differ", file=sys.stderr)
                metadata = None
            if metadata is None:
                metadata = make_metadata(name, catalog[name], game, assets[f"songs/{name}/{name}.mid"])
            assets["songs/songs.dta"] = metadata
            try:
                write_package(path, f"Rock Band {game} Disc Import - {name}", game, assets)
            except FileExistsError:
                print(f"Exists: {path}")
            else:
                print(f"Imported {name}: {path}")


def main(game):
    parser = argparse.ArgumentParser(description=f"Import Xbox 360 Rock Band {game} disc songs for band3.")
    parser.add_argument("source", type=Path, help="extracted Xbox 360 ARK root or GoD .data directory")
    parser.add_argument("out", type=Path, nargs="?", help="output directory inside band3's song folders")
    parser.add_argument("--song", action="append", default=[], metavar="SHORTNAME",
                        help="import one song, repeat for more (default: all available songs)")
    parser.add_argument("--list", action="store_true", help="show available shortnames")
    parser.add_argument("--reference", type=Path, metavar="PACKAGE",
                        help="optionally use metadata for matching songs from this export package")
    args = parser.parse_args()
    if not args.list and args.out is None:
        parser.error("an output directory is required unless --list is used")
    try:
        run(game, args)
    except (OSError, ValueError, KeyError, EOFError, IndexError, struct.error) as error:
        parser.exit(1, f"Import failed: {error}\n")
