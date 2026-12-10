"""Unit tests for RB1/RB2 song builder, skip logic, determinism, and runner CLI protocol."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import import PROTOCOL_PREFIX
from content_import.games.songs import build_songs
from content_import.sources import open_copy
from content_import.stfs import StfsReader
from content_import.tests.fixtures import (
    make_disc_files,
    make_xdvdfs,
    write_god_copy,
    write_iso_copy,
)


def parse_protocol_lines(stdout: str) -> list[dict]:
    events = []
    for line in stdout.splitlines():
        if line.startswith(PROTOCOL_PREFIX):
            events.append(json.loads(line[len(PROTOCOL_PREFIX):]))
    return events


class SongBuilderAndRunnerTest(unittest.TestCase):
    def test_build_songs_skip_by_id_and_shortname_and_isolation(self):
        disc_files, _ = make_disc_files(
            "rb2",
            [
                ("everlong", "Everlong", None),          # synthetic CRC32 song_id
                ("hellothere", "Hello There", 2002),     # explicit song_id
                ("brokenchart", "Broken Chart", None),   # bad MIDI -> per-song failure
                ("keepme", "Keep Me", None),             # built cleanly
            ],
            corrupt_midi_for={"brokenchart"},
        )
        with tempfile.TemporaryDirectory() as tmp:
            iso = write_iso_copy(Path(tmp) / "rb2.iso", make_xdvdfs(disc_files))
            out = Path(tmp) / "out"
            events = []
            with open_copy(iso) as copy:
                res = build_songs(
                    copy,
                    2,
                    out,
                    skip_song_ids={2002},
                    skip_shortnames={"everlong"},
                    on_progress=events.append,
                )

            self.assertEqual(res.items_built, ["keepme"])
            self.assertEqual(res.items_skipped, ["everlong", "hellothere"])
            self.assertEqual(list(res.items_failed), ["brokenchart"])
            self.assertEqual(len(res.files), 1)
            self.assertEqual(res.files[0].relpath, "songs/rb2-keepme.stfs")

            pkg_path = out / "songs" / "rb2-keepme.stfs"
            self.assertTrue(pkg_path.is_file())
            self.assertEqual(hashlib.sha256(pkg_path.read_bytes()).hexdigest(), res.files[0].sha256)
            self.assertEqual(pkg_path.stat().st_size, res.files[0].size)

            # Verify STFS contents round-trip
            with StfsReader(pkg_path) as stfs:
                paths = {e["path"]: stfs.read(e) for e in stfs.files if not e["dir"]}
            self.assertIn("songs/songs.dta", paths)
            self.assertIn("songs/keepme/keepme.mid", paths)
            self.assertIn("songs/keepme/keepme.mogg", paths)
            dta = paths["songs/songs.dta"].decode("latin-1")
            self.assertIn("(game_origin rb2)", dta)
            self.assertIn("(song_length 1500)", dta)
            self.assertIn("(format 10)", dta)

            # Every song produced one progress event (total=4)
            self.assertEqual(len(events), 4)
            self.assertEqual(events[-1]["done"], 4)
            self.assertEqual(events[-1]["total"], 4)

    def test_determinism_single_vs_parallel_workers(self):
        disc_files, _ = make_disc_files(
            "rb1",
            [
                ("maps", "Maps", 1001),
                ("sabotage", "Sabotage", 1002),
                ("wanted", "Wanted Dead or Alive", 1003),
            ],
            part_limit=300,
        )
        with tempfile.TemporaryDirectory() as tmp:
            god = write_god_copy(Path(tmp) / "god", 0x45410829, make_xdvdfs(disc_files))
            out_a = Path(tmp) / "out_a"
            out_b = Path(tmp) / "out_b"

            with open_copy(god) as copy:
                res_a = build_songs(copy, 1, out_a, jobs=1)
                res_b = build_songs(copy, 1, out_b, jobs=3)

            self.assertEqual(res_a.items_built, ["maps", "sabotage", "wanted"])
            self.assertEqual(res_a.items_built, res_b.items_built)
            self.assertEqual(
                [(f.relpath, f.sha256, f.size) for f in res_a.files],
                [(f.relpath, f.sha256, f.size) for f in res_b.files],
            )
            for f in res_a.files:
                self.assertEqual(
                    (out_a / f.relpath).read_bytes(),
                    (out_b / f.relpath).read_bytes(),
                )

    def test_runner_cli_isolated_mode_identify_describe_build(self):
        disc_files, _ = make_disc_files(
            "rb2",
            [("everlong", "Everlong", None), ("hellothere", "Hello There", 2002)],
        )
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            iso = write_iso_copy(tmp_path / "rb2.iso", make_xdvdfs(disc_files))
            skip_file = tmp_path / "skip.json"
            skip_file.write_text(
                json.dumps({"song_ids": [2002], "shortnames": []}), encoding="utf-8"
            )
            out = tmp_path / "rb2.new"

            # Run with `python -I` (isolated mode, just as band3 spawns it), setting sys.path via -c wrapper
            # or PYTHONPATH? Note: -I ignores PYTHONPATH, so pass cwd=tools (band3 ships content_import beside python
            # or runs with sys.path entry). Testing with `sys.path.insert` + `-I` verifies stdlib-only isolation!
            def run_cli(*cli_args: str) -> subprocess.CompletedProcess:
                code = (
                    "import sys; sys.path.insert(0, sys.argv[1]); "
                    "from content_import.runner import main; "
                    "sys.exit(main(sys.argv[2:]))"
                )
                return subprocess.run(
                    [sys.executable, "-I", "-c", code, _TOOLS_DIR, *cli_args],
                    capture_output=True,
                    text=True,
                    check=False,
                )

            p_desc = run_cli("describe")
            self.assertEqual(p_desc.returncode, 0, p_desc.stderr)
            ev_desc = parse_protocol_lines(p_desc.stdout)
            self.assertEqual(ev_desc[0]["stage"], "describe")
            self.assertEqual(
                [g["id"] for g in ev_desc[0]["games"]],
                ["bh", "gh2", "gh3", "gh5", "gha", "ghm", "ghvh", "ghwor", "ghwt", "rb1", "rb2"],
            )

            p_id = run_cli("identify", str(tmp_path))
            self.assertEqual(p_id.returncode, 0, p_id.stderr)
            ev_id = parse_protocol_lines(p_id.stdout)
            self.assertEqual(ev_id[0]["stage"], "identify")
            self.assertEqual(len(ev_id[0]["copies"]), 1)
            self.assertEqual(ev_id[0]["copies"][0]["game"], "rb2")

            p_build = run_cli(
                "build",
                "--copy", str(iso),
                "--game", "rb2",
                "--types", "songs",
                "--out", str(out),
                "--skip-songs", str(skip_file),
                "--jobs", "2",
            )
            self.assertEqual(p_build.returncode, 0, p_build.stderr)
            events = parse_protocol_lines(p_build.stdout)
            stages = [e["stage"] for e in events]
            self.assertIn("start", stages)
            self.assertIn("type_start", stages)
            self.assertIn("progress", stages)
            self.assertIn("type_done", stages)
            self.assertEqual(stages[-1], "done")
            done_ev = events[-1]
            songs_summary = done_ev["types"]["songs"]
            self.assertEqual(songs_summary["built"], ["everlong"])
            self.assertEqual(songs_summary["skipped"], ["hellothere"])
            self.assertEqual(songs_summary["failed"], {})
            self.assertEqual(len(songs_summary["files"]), 1)
            self.assertTrue((out / songs_summary["files"][0]["path"]).is_file())


if __name__ == "__main__":
    unittest.main()
