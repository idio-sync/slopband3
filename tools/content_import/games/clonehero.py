"""Clone Hero and YARG songs as single-song Rock Band 3 packages (the `clonehero` command).

A song is a folder holding song.ini and notes.mid or notes.chart (with its audio stems and
album art beside them), or one .sng file holding all of those. `convert_song` makes one song's
package; `run` converts a list of songs, reporting each over the Content Import protocol and
recording it in `<out>/clonehero_manifest.json`. The source songs are only ever read.

One song (convert_song):
  1. read song.ini (or the .sng's metadata) and the chart (notes.mid wins over notes.chart);
  2. its shortname and song_id (clonehero/ids.py), checked against the ids taken;
  3. the chart fixed for Rock Band 3 (clonehero/midi_fix.py, checked by midi_check.py);
  4. the audio stems as one mogg (clonehero/audio.py, mogg.py), moved by the fix's shift;
  5. songs.dta (clonehero/dta.py), album art (clonehero/art.py), the song milo (milo.py);
  6. one STFS package, written to a .part file and renamed when whole (stfs.write_package).

Every failure becomes a reason a player can read; a traceback goes to stderr only.
"""
from __future__ import annotations

from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass, field
import json
import os
from pathlib import Path
import sys
import tempfile
import traceback
from typing import Callable

from .. import clonehero as ch_mod
from ..clonehero import art as art_mod
from ..clonehero import audio as audio_mod
from ..clonehero import chart as chart_mod
from ..clonehero import dta as dta_mod
from ..clonehero import ids as ids_mod
from ..clonehero import ini as ini_mod
from ..clonehero import milo as milo_mod
from ..clonehero import mogg as mogg_mod
from ..stfs import write_package

RECIPE_VERSION = 1
SCHEMA_VERSION = 1
GAME = "clonehero"
MANIFEST = "clonehero_manifest.json"
SONGS_DIR = "songs"
STFS_GAME = 2  # LIVE package for Rock Band 3's title id (stfs.GAMES)
# quality steps tried when a song's package would be too big for a two-level STFS
QUALITIES = (audio_mod.VORBIS_QUALITY, 0.3, 0.1)


class SongError(Exception):
    """A song can't be converted; the message is the player's reason."""


class SongSkipped(Exception):
    """A song is left out on purpose (its id is taken); the message is the reason."""


@dataclass
class SongResult:
    source: str
    kind: str
    status: str  # built | failed | skipped
    reason: str = ""
    shortname: str = ""
    song_id: int = 0
    package: str = ""
    sha256: str = ""
    name: str = ""
    artist: str = ""
    seconds: float = 0.0
    warnings: list[str] = field(default_factory=list)


# ------------------------------------------------------------------ reading a song

class SongFiles:
    """A song's files, by name, from its folder (files directly in it) or its .sng."""

    def __init__(self, source: str | Path, kind: str):
        self.source = Path(source)
        self.kind = kind
        self._sng = None
        if kind == "folder":
            try:
                self.paths = {p.name: p for p in self.source.iterdir() if p.is_file()}
            except OSError as exc:
                raise SongError(f"the song's folder can't be read ({exc.strerror or exc})") from exc
            self.metadata: dict[str, str] | None = None
        elif kind == "sng":
            from ..clonehero import sng as sng_mod  # noqa: PLC0415

            try:
                self._sng = sng_mod.SngFile(self.source)
            except OSError as exc:
                raise SongError(f"the .sng file can't be read ({exc.strerror or exc})") from exc
            except ValueError as exc:
                raise SongError(f"the .sng file is damaged ({exc})") from exc
            self.paths = {name: name for name in self._sng.names() if "/" not in name}
            self.metadata = dict(self._sng.metadata)
        else:
            raise SongError(f"unknown song kind {kind!r}")
        self._lower = {name.lower(): name for name in self.paths}

    def find(self, name: str) -> str | None:
        return self._lower.get(name.lower())

    def read(self, name: str) -> bytes:
        stored = self.find(name)
        if stored is None:
            raise KeyError(name)
        try:
            if self._sng is not None:
                return self._sng.read(stored)
            return self.paths[stored].read_bytes()
        except OSError as exc:
            raise SongError(f"{stored} can't be read ({exc.strerror or exc})") from exc
        except ValueError as exc:
            raise SongError(f"{stored} in the .sng is damaged ({exc})") from exc

    def source_for_audio(self, name: str):
        """A path (folder) or the bytes (.sng) for the audio decoder."""
        stored = self.find(name)
        return self.paths[stored] if self._sng is None else self.read(stored)

    def close(self):
        if self._sng is not None:
            self._sng.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


@dataclass
class Identity:
    shortname: str
    song_id: int
    meta: dict  # song.ini's, with a .chart's [Song] filling its blanks
    raw_meta: dict  # song.ini's (or the .sng's) alone
    chart_name: str
    chart_bytes: bytes


def identify(files: SongFiles) -> Identity:
    """The song's metadata, chart and ids (no audio read)."""
    if files.metadata is not None:
        meta = {k.lower(): v for k, v in files.metadata.items()}
    else:
        ini_name = files.find("song.ini")
        if ini_name is None:
            raise SongError("the folder has no song.ini")
        meta = ini_mod.read_song_ini(files.read(ini_name))
    raw_meta = dict(meta)
    chart_name = ch_mod.find_chart(list(files.paths))
    if chart_name is None:
        raise SongError("no notes.mid or notes.chart")
    chart_bytes = files.read(chart_name)
    if chart_name.lower().endswith(".chart"):
        # the ids hash the metadata with the .chart's [Song] filling song.ini's blanks
        try:
            chart = chart_mod.parse_chart(chart_bytes)
        except ValueError as exc:
            raise SongError(f"{chart_name} can't be read ({exc})") from exc
        meta = ini_mod.merge_metadata(meta, ini_mod.chart_metadata(chart.song))
    shortname, song_id = ids_mod.song_identity(chart_bytes, meta)
    return Identity(shortname, song_id, meta, raw_meta, chart_name, chart_bytes)


# ------------------------------------------------------------------ one song

def convert_song(
    source: str | Path,
    kind: str,
    out_dir: str | Path,
    taken_ids: set[int] | frozenset[int] = frozenset(),
    taken_shortnames: set[str] | frozenset[str] = frozenset(),
) -> SongResult:
    """Convert one song into `<out_dir>/songs/<shortname>.stfs`; never raises."""
    result = SongResult(str(source), kind, "failed")
    try:
        with SongFiles(source, kind) as files:
            _convert(files, Path(out_dir), taken_ids, taken_shortnames, result)
        result.status = "built"
        result.reason = ""
        for note in result.warnings:
            print(f"clonehero: {source}: {note}", file=sys.stderr)
    except SongSkipped as exc:
        result.status = "skipped"
        result.reason = str(exc)
    except (SongError, audio_mod.AudioError) as exc:
        result.status = "failed"
        result.reason = str(exc)
    except MemoryError:
        result.status = "failed"
        result.reason = "ran out of memory converting it"
    except Exception as exc:  # noqa: BLE001
        result.status = "failed"
        result.reason = f"it couldn't be converted ({type(exc).__name__}: {str(exc)[:200]})"
        print(f"clonehero: {source}:", file=sys.stderr)
        traceback.print_exc(file=sys.stderr)
    return result


def _convert(files: SongFiles, out_dir: Path, taken_ids, taken_shortnames, result: SongResult) -> None:
    ident = identify(files)
    meta = ident.meta
    result.shortname, result.song_id = ident.shortname, ident.song_id
    result.name = dta_mod.clean_text(meta.get("name", "")) or Path(files.source).stem
    result.artist = dta_mod.clean_text(meta.get("artist", ""))
    if ident.song_id in taken_ids:
        raise SongSkipped(f"its song id {ident.song_id} is already another song's")
    if ident.shortname.lower() in taken_shortnames:
        raise SongSkipped(f"its short name {ident.shortname} is already another song's")

    stems = audio_mod.find_stems(files.paths)
    if not stems:
        raise SongError("no audio files (song.ogg, guitar.ogg, ...) found")
    sources = {stem: files.source_for_audio(name) for stem, name in stems.items()}
    audio_ms = audio_mod.longest_stem_ms(sources)

    try:
        prepared = ch_mod.prepare_chart(ident.chart_name, ident.chart_bytes, ident.raw_meta,
                                        audio_length_ms=audio_ms)
    except ValueError as exc:
        raise SongError(f"its chart can't be used ({exc})") from exc
    if (prepared.shortname, prepared.song_id) != (ident.shortname, ident.song_id):
        raise SongError("its chart read differently twice")  # can't happen: same bytes, same metadata
    result.warnings += list(prepared.notes)

    art_bytes = None
    art_name = art_mod.find_art(files.paths)
    if art_name is not None:
        try:
            art_bytes = art_mod.keep_png_xbox(files.read(art_name))
        except art_mod.ArtError as exc:
            result.warnings.append(str(exc))  # the song plays without its cover

    packaged = None
    for quality in QUALITIES:
        song_audio = audio_mod.convert(
            sources,
            audio_shift_ms=prepared.audio_shift_ms,
            min_seconds=prepared.song_length_ms / 1000.0,
            parts=prepared.parts,
            quality=quality,
        )
        mogg = mogg_mod.make_mogg(song_audio.ogg)
        packaged = _package_files(prepared, song_audio.layout, mogg, art_bytes)
        if sum(len(v) for v in packaged.values()) < 112 * 1024 * 1024:
            break
    result.seconds = song_audio.seconds
    if song_audio.gain != 1.0:
        result.warnings.append(f"audio scaled by {song_audio.gain:.2f} to keep the mix from clipping")

    dest = out_dir / SONGS_DIR / f"{ident.shortname}.stfs"
    title = f"{result.artist} - {result.name}" if result.artist else result.name
    try:
        sha256, _size = write_package(dest, title[:100], STFS_GAME, packaged, overwrite=True)
    except ValueError as exc:
        raise SongError(f"its package would be too big ({exc})") from exc
    except OSError as exc:
        raise SongError(f"its package couldn't be written ({exc.strerror or exc})") from exc
    result.package = f"{SONGS_DIR}/{ident.shortname}.stfs"
    result.sha256 = sha256


def _package_files(prepared, layout: dict, mogg: bytes, art_bytes: bytes | None) -> dict[str, bytes]:
    s = prepared.shortname
    out = {
        "songs/songs.dta": ch_mod.make_songs_dta(prepared, layout, album_art=art_bytes is not None),
        f"songs/{s}/{s}.mid": prepared.midi,
        f"songs/{s}/{s}.mogg": mogg,
    }
    if art_bytes is not None:
        out[f"songs/{s}/gen/{s}_keep.png_xbox"] = art_bytes
    milo = milo_mod.song_milo(vocal_parts=prepared.vocal_parts)
    if milo is not None:
        out[f"songs/{s}/gen/{s}.milo_xbox"] = milo
    return out


# ------------------------------------------------------------------ the manifest

def load_manifest(path: Path) -> dict:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
        if isinstance(data, dict) and isinstance(data.get("songs"), dict):
            data.setdefault("schema_version", SCHEMA_VERSION)
            return data
    except (OSError, ValueError):
        pass
    return {"schema_version": SCHEMA_VERSION, "recipe_version": RECIPE_VERSION, "songs": {}}


def save_manifest(path: Path, manifest: dict) -> None:
    """Write the manifest whole or not at all (a temporary file renamed over it)."""
    manifest["schema_version"] = SCHEMA_VERSION
    manifest["recipe_version"] = RECIPE_VERSION
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=path.parent, prefix=path.name + ".", suffix=".tmp")
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            json.dump(manifest, f, ensure_ascii=False, indent=1, sort_keys=True)
            f.write("\n")
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def manifest_entry(result: SongResult, size: int, mtime: int) -> dict:
    return {
        "kind": result.kind,
        "size": size,
        "mtime": mtime,
        "status": result.status,
        "reason": result.reason,
        "shortname": result.shortname,
        "song_id": result.song_id,
        "package": result.package if result.status == "built" else "",
        "sha256": result.sha256 if result.status == "built" else "",
        "recipe_version": RECIPE_VERSION,
        "name": result.name,
        "artist": result.artist,
    }


def up_to_date(entry: dict | None, size: int, mtime: int, out_dir: Path) -> bool:
    if not entry:
        return False
    if entry.get("size") != size or entry.get("mtime") != mtime:
        return False
    if entry.get("recipe_version") != RECIPE_VERSION:
        return False
    if entry.get("status") == "built":
        return bool(entry.get("package")) and (out_dir / entry["package"]).is_file()
    return entry.get("status") in ("failed", "skipped")


# ------------------------------------------------------------------ the command

def _identify_quiet(source: str, kind: str):
    try:
        with SongFiles(source, kind) as files:
            ident = identify(files)
            return ident.shortname, ident.song_id
    except Exception:  # noqa: BLE001 (convert_song reports it properly)
        return None


def _clean_parts(songs_dir: Path) -> None:
    """Leftovers of a converter that was stopped mid-package."""
    try:
        for p in songs_dir.glob("*.part"):
            try:
                p.unlink()
            except OSError:
                pass
    except OSError:
        pass


def _song_events(result: SongResult) -> dict:
    if result.status == "built":
        return {"stage": "song_done", "game": GAME, "item": result.source, "package": result.package,
                "shortname": result.shortname, "song_id": result.song_id, "name": result.name,
                "artist": result.artist}
    if result.status == "skipped":
        return {"stage": "song_skipped", "game": GAME, "item": result.source,
                "skipped_reason": result.reason}
    return {"stage": "song_failed", "game": GAME, "item": result.source, "error": result.reason}


def _result_from_entry(source: str, entry: dict) -> SongResult:
    return SongResult(source, entry.get("kind", "folder"), entry.get("status", "failed"),
                      entry.get("reason", ""), entry.get("shortname", ""), int(entry.get("song_id", 0) or 0),
                      entry.get("package", ""), entry.get("sha256", ""), entry.get("name", ""),
                      entry.get("artist", ""))


def run(
    songs: list[dict],
    out_dir: str | Path,
    *,
    skip_ids: set[int] | None = None,
    skip_shortnames: set[str] | None = None,
    jobs: int = 1,
    emit: Callable[[dict], None],
) -> dict:
    """Convert `songs` ([{source, kind, size, mtime}]); returns {built, failed, skipped}."""
    out_dir = Path(out_dir)
    songs_dir = out_dir / SONGS_DIR
    songs_dir.mkdir(parents=True, exist_ok=True)
    _clean_parts(songs_dir)
    manifest_path = out_dir / MANIFEST
    manifest = load_manifest(manifest_path)
    entries: dict = manifest["songs"]
    skip_ids = set(skip_ids or ())
    skip_names = {s.lower() for s in (skip_shortnames or ())}

    # this converter's own songs, so a rebuild doesn't collide with its last build
    ours = {}
    for src, e in entries.items():
        if e.get("status") == "built" and e.get("song_id"):
            ours[int(e["song_id"])] = src
    ours_names = {str(e.get("shortname", "")).lower(): src for src, e in entries.items()
                  if e.get("status") == "built" and e.get("shortname")}

    total = len(songs)
    emit({"stage": "start", "game": GAME, "total": total})
    counts = {"built": 0, "failed": 0, "skipped": 0}
    done = 0

    def finish(result: SongResult, size: int, mtime: int, *, record: bool = True):
        nonlocal done
        done += 1
        if record:
            entries[result.source] = manifest_entry(result, size, mtime)
            save_manifest(manifest_path, manifest)
        counts[result.status] = counts.get(result.status, 0) + 1
        emit(_song_events(result))
        emit({"stage": "progress", "game": GAME, "done": done, "total": total, "item": result.source})

    # songs already converted as they are now; then the ids each of the others will take,
    # in order, so two copies of one song settle the same way however many jobs run
    todo = []
    claimed_ids: dict[int, str] = {}
    claimed_names: dict[str, str] = {}
    for song in songs:
        source = str(song.get("source", ""))
        kind = str(song.get("kind", "folder"))
        size = int(song.get("size", 0) or 0)
        mtime = int(song.get("mtime", 0) or 0)
        if up_to_date(entries.get(source), size, mtime, out_dir):
            e = entries[source]
            if e.get("status") == "built":
                claimed_ids[int(e.get("song_id", 0))] = source
                claimed_names[str(e.get("shortname", "")).lower()] = source
            finish(_result_from_entry(source, e), size, mtime, record=False)
            continue
        todo.append((source, kind, size, mtime))

    plans = []
    for source, kind, size, mtime in todo:
        ident = _identify_quiet(source, kind)
        taken_ids, taken_names = set(), set()
        if ident is not None:
            shortname, song_id = ident
            lowered = shortname.lower()

            def taken(value, skip, own, claimed):
                if value in claimed and claimed[value] != source:
                    return True
                if value in skip:
                    return own.get(value) != source  # its own last build doesn't count
                return False

            if taken(song_id, skip_ids, ours, claimed_ids):
                taken_ids.add(song_id)
            if taken(lowered, skip_names, ours_names, claimed_names):
                taken_names.add(lowered)
            if not taken_ids and not taken_names:
                claimed_ids[song_id] = source
                claimed_names[lowered] = source
        plans.append((source, kind, size, mtime, frozenset(taken_ids), frozenset(taken_names)))

    jobs = max(1, int(jobs or 1))
    if jobs == 1 or len(plans) <= 1:
        for source, kind, size, mtime, tids, tnames in plans:
            finish(convert_song(source, kind, out_dir, tids, tnames), size, mtime)
    else:
        with ProcessPoolExecutor(max_workers=min(jobs, len(plans))) as pool:
            futures = [(pool.submit(convert_song, source, kind, str(out_dir), tids, tnames), source, kind, size, mtime)
                       for source, kind, size, mtime, tids, tnames in plans]
            # report in the order given (each waits on its own song)
            for fut, source, kind, size, mtime in futures:
                try:
                    result = fut.result()
                except Exception as exc:  # noqa: BLE001 (a worker died)
                    result = SongResult(source, kind, "failed", f"the converter stopped on it ({type(exc).__name__})")
                finish(result, size, mtime)

    emit({"stage": "done", "game": GAME, **counts})
    return counts


def load_songs_json(path: str | Path) -> list[dict]:
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    songs = data.get("songs") if isinstance(data, dict) else None
    if not isinstance(songs, list):
        raise ValueError("songs.json has no songs list")
    return [s for s in songs if isinstance(s, dict) and s.get("source")]


__all__ = ["RECIPE_VERSION", "SongResult", "convert_song", "run", "load_songs_json"]
