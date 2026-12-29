"""CLI runner for band3's Content Import (invoked as `python -I -m content_import`).

Commands:
  identify <path> [--max-depth N] [--include-rb3]
      Emit a JSON object listing discovered copies in <path>.

  rb3-info --rb3 <copy> [--rb3-version <dir>]
      Emit a JSON object with RB3/Deluxe fingerprint and whether Deluxe is present.

  describe [--game rb1|rb2]
      Emit JSON metadata for supported games, content types, recipe versions,
      and disk/duration estimates.

  build --copy <path> --game <rb1|rb2> --types <csv> --out <dir>
        [--rb3 <copy>] [--rb3-version <dir>] [--peer-copy <path>]
        [--existing-clothes <file>] [--skip-songs <json>] [--song <name>...] [--reference <pkg>]
        [--jobs N]
      Build the requested content types into <dir>, emitting `@@IMPORT {...}`
      JSON progress lines and a final `@@IMPORT {"stage": "done", ...}` summary.

  clonehero --songs <songs.json> --out <dir> [--skip-songs <json>] [--jobs N]
      Convert Clone Hero / YARG songs (folders or .sng files) into single-song
      packages in <dir>/songs/, recorded in <dir>/clonehero_manifest.json, with
      start / song_done / song_failed / song_skipped / progress / done lines.
"""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import sys

from . import PROTOCOL_PREFIX, SCHEMA_VERSION
from .games import GAMES
from .sources import Rb3Source, SourceError, discover_copies, open_copy


def emit(event: dict, stream=None) -> None:
    """Write one prefixed JSON protocol line, flushed immediately."""
    target = stream if stream is not None else sys.stdout
    target.write(PROTOCOL_PREFIX + json.dumps(event, separators=(",", ":"), sort_keys=True) + "\n")
    target.flush()


def _load_skip_songs(path: Path | None) -> tuple[set[int], set[str]]:
    if path is None:
        return set(), set()
    data = json.loads(path.read_text(encoding="utf-8"))
    ids: set[int] = set()
    for raw_id in data.get("song_ids", []):
        try:
            ids.add(int(raw_id))
        except (TypeError, ValueError):
            pass
    names = {str(s).lower() for s in data.get("shortnames", []) if s}
    return ids, names


def _order_types(spec, types: list[str]) -> list[str]:
    """Ensure dependencies (e.g. clothes before characters) always build first."""
    ordered: list[str] = []
    remaining = list(dict.fromkeys(types))
    while remaining:
        progressed = False
        for t in list(remaining):
            ct = spec.content_type(t)
            if all(dep not in remaining for dep in ct.depends_on):
                ordered.append(t)
                remaining.remove(t)
                progressed = True
        if not progressed:
            ordered.extend(remaining)
            break
    return ordered


def cmd_identify(args) -> int:
    try:
        copies = discover_copies(
            args.path, max_depth=args.max_depth, include_rb3=args.include_rb3
        )
    except SourceError as exc:
        emit({"stage": "error", "error": str(exc)})
        return 1
    payload = {
        "stage": "identify",
        "schema_version": SCHEMA_VERSION,
        "copies": [c.to_dict() for c in copies],
    }
    emit(payload)
    return 0


def cmd_rb3_info(args) -> int:
    try:
        with Rb3Source(args.rb3, args.rb3_version) as rb3:
            emit({
                "stage": "rb3_info",
                "schema_version": SCHEMA_VERSION,
                "rb3_fingerprint": rb3.fingerprint,
                "has_patch": rb3.has_patch,
            })
            return 0
    except SourceError as exc:
        emit({"stage": "error", "error": str(exc)})
        return 1


def cmd_describe(args) -> int:
    if args.game:
        if args.game not in GAMES:
            emit({"stage": "error", "error": f"unknown game: {args.game}"})
            return 1
        games = [GAMES[args.game].to_dict()]
    else:
        games = [GAMES[k].to_dict() for k in sorted(GAMES)]
    emit({"stage": "describe", "schema_version": SCHEMA_VERSION, "games": games})
    return 0


def cmd_build(args) -> int:
    game_id = args.game.lower()
    if game_id not in GAMES:
        emit({"stage": "error", "error": f"unsupported game: {args.game}"})
        return 1
    spec = GAMES[game_id]
    types = [t.strip().lower() for t in args.types.split(",") if t.strip()]
    if not types:
        emit({"stage": "error", "error": "no content types specified"})
        return 1
    for t in types:
        if t not in spec.builders:
            emit({"stage": "error", "error": f"unknown content type {t!r} for {game_id}"})
            return 1
    types = _order_types(spec, types)

    needs_rb3 = any(spec.content_type(t).requires_rb3 for t in types)
    if needs_rb3 and not args.rb3:
        emit({"stage": "error", "error": "a copy of Rock Band 3 (--rb3) is required for these types"})
        return 1

    try:
        skip_ids, skip_names = _load_skip_songs(args.skip_songs)
    except (OSError, json.JSONDecodeError, ValueError) as exc:
        emit({"stage": "error", "error": f"could not read --skip-songs: {exc}"})
        return 1

    with ExitStack() as stack:
        try:
            copy = stack.enter_context(open_copy(args.copy, game_hint=game_id))
        except SourceError as exc:
            emit({"stage": "error", "error": str(exc)})
            return 1

        rb3_source: Rb3Source | None = None
        if args.rb3:
            try:
                rb3_source = stack.enter_context(Rb3Source(args.rb3, args.rb3_version))
            except SourceError as exc:
                emit({"stage": "error", "error": str(exc)})
                return 1

        peer_copy = None
        peer_fp = ""
        if args.peer_copy:
            peer_hint = "rb2" if game_id == "rb1" else "rb1"
            try:
                peer_copy = stack.enter_context(open_copy(args.peer_copy, game_hint=peer_hint))
                peer_info = peer_copy.identify()
                if peer_info.game == "rb2":
                    peer_fp = peer_info.fingerprint
            except SourceError:
                # Peer copy is optional (e.g. RB2 fonts for RB1 or RB1 prefab tags for RB2)
                peer_copy = None

        info = copy.identify()
        if info.game != game_id:
            emit({
                "stage": "error",
                "error": f"copy at {args.copy} is {info.display_name} ({info.game}), expected {spec.display_name} ({game_id})",
            })
            return 1

        emit({
            "stage": "start",
            "game": game_id,
            "copy": info.to_dict(),
            "types": types,
            "rb3_fingerprint": rb3_source.fingerprint if rb3_source else "",
            "rb2_fingerprint": peer_fp if game_id == "rb1" else "",
        })

        type_summaries: dict[str, dict] = {}
        any_built_or_skipped = False
        had_fatal = False

        for type_id in types:
            ct = spec.content_type(type_id)
            emit({
                "stage": "type_start",
                "type": type_id,
                "recipe_version": ct.recipe_version,
            })
            builder = spec.builders[type_id]
            try:
                res = builder(
                    copy,
                    args.out,
                    rb3_source=rb3_source,
                    peer_copy=peer_copy,
                    existing_clothes_txt=args.existing_clothes,
                    only_songs=args.song or None,
                    skip_song_ids=skip_ids,
                    skip_shortnames=skip_names,
                    reference_path=args.reference,
                    jobs=args.jobs,
                    overwrite=True,
                    on_progress=emit,
                )
            except Exception as exc:  # noqa: BLE001
                had_fatal = True
                emit({"stage": "type_error", "type": type_id, "error": str(exc)})
                type_summaries[type_id] = {
                    "recipe_version": ct.recipe_version,
                    "built": [],
                    "skipped": [],
                    "failed": {"*": str(exc)},
                    "files": [],
                }
                continue

            if res.items_built or res.items_skipped:
                any_built_or_skipped = True
            type_summaries[type_id] = {
                "recipe_version": ct.recipe_version,
                "built": res.items_built,
                "skipped": res.items_skipped,
                "failed": res.items_failed,
                "files": [
                    {"path": f.relpath, "sha256": f.sha256, "size": f.size}
                    for f in res.files
                ],
            }
            emit({
                "stage": "type_done",
                "type": type_id,
                "built": len(res.items_built),
                "skipped": len(res.items_skipped),
                "failed": len(res.items_failed),
            })

        emit({
            "stage": "done",
            "schema_version": SCHEMA_VERSION,
            "game": game_id,
            "copy": info.to_dict(),
            "rb3_fingerprint": rb3_source.fingerprint if rb3_source else "",
            "rb2_fingerprint": peer_fp if game_id == "rb1" else "",
            "types": type_summaries,
        })
        if had_fatal and not any_built_or_skipped:
            return 1
        return 0


def cmd_clonehero(args) -> int:
    from .games import clonehero  # noqa: PLC0415 (numpy and soundfile load only for this)
    from .clonehero import audio  # noqa: PLC0415

    clonehero.end_with_parent()  # Linux: ends with band3 (Windows: band3's job object)
    # a runtime without a working soundfile stops the run before any song: each song would
    # otherwise be recorded as failed, and a failed song isn't tried again until it changes
    try:
        audio.require_soundfile()
    except audio.AudioError as exc:
        print(f"clonehero: soundfile: {exc.__cause__!r}", file=sys.stderr)
        emit({"stage": "error", "error": str(exc)})
        return 1
    try:
        songs = clonehero.load_songs_json(args.songs)
    except (OSError, ValueError) as exc:
        emit({"stage": "error", "error": f"could not read --songs: {exc}"})
        return 1
    try:
        skip_ids, skip_names = _load_skip_songs(args.skip_songs)
    except (OSError, json.JSONDecodeError, ValueError) as exc:
        emit({"stage": "error", "error": f"could not read --skip-songs: {exc}"})
        return 1
    try:
        clonehero.run(songs, args.out, skip_ids=skip_ids, skip_shortnames=skip_names,
                      jobs=args.jobs, emit=emit)
    except clonehero.ConverterBusy as exc:
        emit({"stage": "error", "error": str(exc)})
        return 1
    except OSError as exc:
        emit({"stage": "error", "error": f"could not write to {args.out}: {exc}"})
        return 1
    return 0


RB3_HELP = "Rock Band 3: its folder, an .iso, or a Games on Demand package"
RB3_VERSION_HELP = "folder of the game version whose files are used over the copy's"


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="content_import",
        description="band3 Xbox 360 content importer runner.",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    p_id = sub.add_parser("identify", help="identify supported Xbox 360 copies in a file or folder")
    p_id.add_argument("path", type=Path, help="file (.iso) or folder to inspect")
    p_id.add_argument("--max-depth", type=int, default=4, help="maximum folder recursion depth")
    p_id.add_argument("--include-rb3", action="store_true", help="also report Rock Band 3 copies")
    p_id.set_defaults(func=cmd_identify)

    p_rb3 = sub.add_parser("rb3-info", help="fingerprint a copy of Rock Band 3")
    p_rb3.add_argument("--rb3", type=Path, required=True, help=RB3_HELP)
    p_rb3.add_argument("--rb3-version", type=Path, help=RB3_VERSION_HELP)
    p_rb3.set_defaults(func=cmd_rb3_info)

    p_desc = sub.add_parser("describe", help="describe supported games and content types")
    p_desc.add_argument("--game", help="limit output to one game (rb1, rb2)")
    p_desc.set_defaults(func=cmd_describe)

    p_build = sub.add_parser("build", help="build selected content types for a copy")
    p_build.add_argument("--copy", type=Path, required=True, help="path to GoD, .iso, or extracted copy")
    p_build.add_argument("--game", required=True, help="game id (rb1, rb2)")
    p_build.add_argument("--types", required=True, help="comma-separated content types")
    p_build.add_argument("--out", type=Path, required=True, help="output directory (e.g. imports/rb2.new)")
    p_build.add_argument("--rb3", type=Path, help=RB3_HELP + " (used by asset types)")
    p_build.add_argument("--rb3-version", type=Path, help=RB3_VERSION_HELP)
    p_build.add_argument("--peer-copy", type=Path, help="optional companion RB1/RB2 copy")
    p_build.add_argument("--existing-clothes", type=Path, help="optional existing clothes.txt for partial character rebuild")
    p_build.add_argument("--skip-songs", type=Path, help="JSON file of {song_ids:[], shortnames:[]} to skip")
    p_build.add_argument("--song", action="append", default=[], help="build only specific song shortname(s)")
    p_build.add_argument("--reference", type=Path, help="optional export STFS package for metadata")
    p_build.add_argument("--jobs", type=int, default=1, help="worker count")
    p_build.set_defaults(func=cmd_build)

    p_ch = sub.add_parser("clonehero", help="convert Clone Hero / YARG songs to packages")
    p_ch.add_argument("--songs", type=Path, required=True,
                      help='JSON {"schema_version":1,"songs":[{source,kind,size,mtime}]}')
    p_ch.add_argument("--out", type=Path, required=True, help="output folder (<user data>/imports/clonehero)")
    p_ch.add_argument("--skip-songs", type=Path, help="JSON {song_ids:[], shortnames:[]} already taken")
    p_ch.add_argument("--jobs", type=int, default=1, help="songs converted at once (processes)")
    p_ch.set_defaults(func=cmd_clonehero)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return args.func(args)
