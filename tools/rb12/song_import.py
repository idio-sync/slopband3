"""Thin CLI wrapper over tools/content_import for RB1 and RB2 disc songs.

Keeps `tools/rb12/import_rb1_songs.py`, `import_rb2_songs.py`, and
`test_song_import.py` working while delegating all reading, catalog conversion,
and STFS packaging to the self-contained `tools/content_import` package.
"""
import argparse
from pathlib import Path
import struct
import sys

_TOOLS_DIR = str(Path(__file__).resolve().parents[1])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.games.songs import (  # noqa: E402
    CATALOG,
    build_songs,
    list_songs,
    make_metadata,
    midi_length_ms,
    read_catalog,
    read_reference,
    reference_entries,
    reference_matches_disc,
    song_assets,
)
from content_import.sources import SourceError, open_copy  # noqa: E402


def run(game: int, args) -> None:
    game_id = f"rb{game}"
    with open_copy(args.source, game_hint=game_id) as copy:
        info = copy.identify()
        if info.game != game_id:
            raise ValueError(
                f"expected a Rock Band {game} Xbox 360 copy, got {info.display_name} ({info.game})"
            )
        if args.list:
            for name in list_songs(copy):
                print(name)
            return

        def on_progress(ev: dict) -> None:
            item = ev.get("item")
            if not item:
                return
            dest = args.out / f"rb{game}-{item}.stfs"
            if "skipped" in ev:
                if ev["skipped"] == "exists":
                    print(f"Exists: {dest}")
                else:
                    print(f"Skipped {item}: {ev['skipped']}")
            elif "error" in ev:
                print(f"Failed {item}: {ev['error']}", file=sys.stderr)
            else:
                print(f"Imported {item}: {dest}")

        result = build_songs(
            copy,
            game,
            args.out,
            only_songs=args.song or None,
            reference_path=args.reference,
            overwrite=False,
            flat_out=True,
            on_progress=on_progress,
        )
        if result.items_failed and not result.items_built and not result.items_skipped:
            first_song, first_err = next(iter(result.items_failed.items()))
            raise ValueError(f"{first_song}: {first_err}")


def main(game: int) -> None:
    parser = argparse.ArgumentParser(
        description=f"Import Xbox 360 Rock Band {game} disc songs for band3."
    )
    parser.add_argument(
        "source",
        type=Path,
        help="GoD root/.data directory, Xbox 360 .iso, extracted disc, or extracted ARK root",
    )
    parser.add_argument(
        "out",
        type=Path,
        nargs="?",
        help="output directory inside band3's song folders",
    )
    parser.add_argument(
        "--song",
        action="append",
        default=[],
        metavar="SHORTNAME",
        help="import one song, repeat for more (default: all available songs)",
    )
    parser.add_argument("--list", action="store_true", help="show available shortnames")
    parser.add_argument(
        "--reference",
        type=Path,
        metavar="PACKAGE",
        help="optionally use metadata for matching songs from this export package",
    )
    args = parser.parse_args()
    if not args.list and args.out is None:
        parser.error("an output directory is required unless --list is used")
    try:
        run(game, args)
    except (SourceError, OSError, ValueError, KeyError, EOFError, IndexError, struct.error) as error:
        parser.exit(1, f"Import failed: {error}\n")


__all__ = [
    "CATALOG",
    "make_metadata",
    "midi_length_ms",
    "read_catalog",
    "read_reference",
    "reference_entries",
    "reference_matches_disc",
    "song_assets",
    "run",
    "main",
]
