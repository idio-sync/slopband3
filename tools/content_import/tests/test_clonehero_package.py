"""Clone Hero songs to packages: album art, a whole song's package, the manifest, the
`clonehero` command's protocol, and the recipe version C++ checks against.

Building a package needs `soundfile` (Content Import's runtime has it); those tests are
skipped without it.
"""
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
import wave

import numpy as np

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import import PROTOCOL_PREFIX  # noqa: E402
from content_import.clonehero import art  # noqa: E402
from content_import.games import clonehero as ch  # noqa: E402
from content_import.stfs import StfsReader  # noqa: E402

try:
    import soundfile  # noqa: F401
    HAVE_SOUNDFILE = True
except (ImportError, OSError):
    HAVE_SOUNDFILE = False

try:
    from PIL import Image
    HAVE_PIL = True
except ImportError:
    HAVE_PIL = False

REPO = Path(__file__).resolve().parents[3]

CHART = """[Song]
{
  Name = "Test Song"
  Artist = "Test Artist"
  Charter = "Tester"
  Offset = 0
  Resolution = 192
  MusicStream = "song.ogg"
}
[SyncTrack]
{
  0 = TS 4
  0 = B 120000
}
[Events]
{
  768 = E "section Intro"
}
[ExpertSingle]
{
%s
}
"""

INI = """[song]
name = Test Song %s
artist = Test Artist
album = Test Album
genre = Rock
year = 2020
charter = Tester
diff_guitar = 3
delay = 0
"""


def write_wav(path: Path, seconds: float, rate: int = 44100, channels: int = 2, freq: float = 220.0):
    t = np.arange(int(seconds * rate)) / rate
    x = np.sin(2 * np.pi * freq * t) * 0.3
    data = np.repeat(x[:, None], channels, axis=1)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes((data * 32767).astype("<i2").tobytes())


def make_song(folder: Path, tag: str = "A", stems=("song",), seconds: float = 12.0, art_png=True):
    folder.mkdir(parents=True, exist_ok=True)
    notes = "\n".join(f"  {768 + i * 192} = N {i % 5} 0" for i in range(30))
    (folder / "notes.chart").write_text(CHART % notes, encoding="utf-8")
    (folder / "song.ini").write_text(INI % tag, encoding="utf-8")
    for stem in stems:
        write_wav(folder / f"{stem}.wav", seconds)
    if art_png and HAVE_PIL:
        img = Image.new("RGB", (300, 300), (200, 30, 40))
        img.save(folder / "album.png")
    return folder


def song_entry(folder: Path, kind="folder") -> dict:
    files = [p for p in folder.iterdir() if p.is_file()] if kind == "folder" else [folder]
    return {"source": str(folder), "kind": kind, "size": sum(p.stat().st_size for p in files),
            "mtime": int(max(p.stat().st_mtime for p in files))}


@unittest.skipUnless(HAVE_PIL, "Pillow isn't installed")
class ArtTest(unittest.TestCase):
    def test_keep_png_xbox_layout_and_colours(self):
        img = Image.new("RGB", (512, 384), (10, 200, 60))
        for x in range(256, 512):
            for y in range(0, 384, 4):
                img.putpixel((x, y), (250, 250, 250))
        buf = io.BytesIO()
        img.save(buf, "PNG")
        data = art.keep_png_xbox(buf.getvalue())
        self.assertEqual(len(data), 32 + 32768 + 8192 + 2048 + 512 + 128)
        # Rock Band 2's own album art header: v1, 4 bpp, DXT1, 4 mips, 256 x 256, 128
        self.assertEqual(data[:12].hex(), "010408000000040001000180")
        self.assertEqual(data[12:32], bytes(20))
        pixels = art.decode_png_xbox(data)
        self.assertEqual(pixels.shape, (256, 256, 3))
        left = pixels[:, :100].reshape(-1, 3).mean(axis=0)
        self.assertLess(abs(left[0] - 10), 12)
        self.assertLess(abs(left[1] - 200), 12)
        self.assertLess(abs(left[2] - 60), 12)

    def test_find_art_and_bad_image(self):
        self.assertEqual(art.find_art(["notes.mid", "Album.JPG", "background.png"]), "Album.JPG")
        self.assertIsNone(art.find_art(["notes.mid"]))
        with self.assertRaises(art.ArtError):
            art.keep_png_xbox(b"not an image")


class RecipeVersionTest(unittest.TestCase):
    def test_matches_cpp(self):
        header = REPO / "src" / "Content" / "clonehero_songs.h"
        if not header.is_file():
            self.skipTest("src/Content/clonehero_songs.h isn't there yet")
        m = re.search(r"kCloneHeroRecipeVersion\s*=\s*(\d+)", header.read_text(encoding="utf-8"))
        self.assertIsNotNone(m)
        self.assertEqual(int(m.group(1)), ch.RECIPE_VERSION)


class ManifestTest(unittest.TestCase):
    def test_save_is_whole_and_load_tolerates_junk(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / ch.MANIFEST
            self.assertEqual(ch.load_manifest(path)["songs"], {})
            path.write_text("{not json", encoding="utf-8")
            self.assertEqual(ch.load_manifest(path)["songs"], {})
            ch.save_manifest(path, {"songs": {"x": {"status": "failed"}}})
            data = json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual(data["schema_version"], 1)
            self.assertEqual(data["recipe_version"], ch.RECIPE_VERSION)
            self.assertEqual(data["songs"], {"x": {"status": "failed"}})
            self.assertEqual([p.name for p in Path(tmp).iterdir()], [ch.MANIFEST])

    def test_up_to_date(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            (out / "songs").mkdir()
            (out / "songs" / "ch_x.stfs").write_bytes(b"x")
            built = {"status": "built", "size": 5, "mtime": 7, "recipe_version": ch.RECIPE_VERSION,
                     "package": "songs/ch_x.stfs"}
            self.assertTrue(ch.up_to_date(built, 5, 7, out))
            self.assertFalse(ch.up_to_date(built, 6, 7, out))
            self.assertFalse(ch.up_to_date({**built, "recipe_version": 0}, 5, 7, out))
            self.assertFalse(ch.up_to_date({**built, "package": "songs/gone.stfs"}, 5, 7, out))
            self.assertTrue(ch.up_to_date({**built, "status": "failed", "package": ""}, 5, 7, out))


class CommandTest(unittest.TestCase):
    def test_bad_songs_json_is_a_fatal_error_line(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "songs.json"
            bad.write_text("[]", encoding="utf-8")
            proc = subprocess.run(
                [sys.executable, "-m", "content_import", "clonehero", "--songs", str(bad), "--out", tmp],
                cwd=_TOOLS_DIR, capture_output=True, text=True, timeout=120)
            self.assertEqual(proc.returncode, 1)
            lines = [json.loads(l[len(PROTOCOL_PREFIX):]) for l in proc.stdout.splitlines()
                     if l.startswith(PROTOCOL_PREFIX)]
            self.assertEqual(lines[-1]["stage"], "error")

    def test_a_song_that_cant_be_read_fails_with_a_reason(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp) / "broken"
            folder.mkdir()
            (folder / "song.ini").write_text("[song]\nname = x\n", encoding="utf-8")
            events = []
            counts = ch.run([song_entry(folder)], Path(tmp) / "out", emit=events.append)
            self.assertEqual(counts, {"built": 0, "failed": 1, "skipped": 0})
            failed = [e for e in events if e["stage"] == "song_failed"]
            self.assertEqual(len(failed), 1)
            self.assertIn("notes.mid or notes.chart", failed[0]["error"])
            manifest = json.loads((Path(tmp) / "out" / ch.MANIFEST).read_text(encoding="utf-8"))
            self.assertEqual(manifest["songs"][str(folder)]["status"], "failed")

    @staticmethod
    def _song(folder: Path, name="Same Song", chart="[Song]\n{\n}\n[ExpertSingle]\n{\n  768 = N 0 0\n}\n"):
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "song.ini").write_text(f"[song]\nname = {name}\nartist = A\n", encoding="utf-8")
        (folder / "notes.chart").write_text(chart, encoding="utf-8")
        return folder

    def _seed_built(self, out: Path, source: Path):
        """A manifest as an earlier run left it: `source` built (its package a stand-in)."""
        with ch.SongFiles(source, "folder") as files:
            ident = ch.identify(files)
        (out / "songs").mkdir(parents=True, exist_ok=True)
        package = out / "songs" / f"{ident.shortname}.stfs"
        package.write_bytes(b"first song's package")
        entry = song_entry(source)
        manifest = {"schema_version": 1, "recipe_version": ch.RECIPE_VERSION, "songs": {
            str(source): {"kind": "folder", "size": entry["size"], "mtime": entry["mtime"], "status": "built",
                          "reason": "", "shortname": ident.shortname, "song_id": ident.song_id,
                          "package": f"songs/{ident.shortname}.stfs", "sha256": "", "recipe_version": ch.RECIPE_VERSION,
                          "name": "Same Song", "artist": "A"}}}
        ch.save_manifest(out / ch.MANIFEST, manifest)
        return package, ident

    def test_a_copy_of_a_song_built_in_an_earlier_run_is_skipped_not_written_over(self):
        with tempfile.TemporaryDirectory() as tmp:
            first = self._song(Path(tmp) / "first")
            second = self._song(Path(tmp) / "second")  # the same chart and metadata
            out = Path(tmp) / "out"
            package, ident = self._seed_built(out, first)
            events = []
            counts = ch.run([song_entry(second)], out, emit=events.append)
            self.assertEqual(counts["skipped"], 1)
            skipped = [e for e in events if e["stage"] == "song_skipped"]
            self.assertIn(str(ident.song_id), skipped[0]["skipped_reason"])
            self.assertEqual(package.read_bytes(), b"first song's package")
            manifest = json.loads((out / ch.MANIFEST).read_text(encoding="utf-8"))
            self.assertEqual(manifest["songs"][str(second)]["status"], "skipped")
            self.assertEqual(manifest["songs"][str(first)]["status"], "built")

    def test_a_skipped_song_is_looked_at_again_and_converted_once_the_other_is_gone(self):
        with tempfile.TemporaryDirectory() as tmp:
            first = self._song(Path(tmp) / "first")
            second = self._song(Path(tmp) / "second")
            out = Path(tmp) / "out"
            self._seed_built(out, first)
            ch.run([song_entry(second)], out, emit=lambda e: None)
            entry = json.loads((out / ch.MANIFEST).read_text(encoding="utf-8"))["songs"][str(second)]
            self.assertFalse(ch.up_to_date(entry, entry["size"], entry["mtime"], out))
            # band3 drops the first's entry when its folder goes; the second is tried again
            manifest = json.loads((out / ch.MANIFEST).read_text(encoding="utf-8"))
            del manifest["songs"][str(first)]
            ch.save_manifest(out / ch.MANIFEST, manifest)
            events = []
            ch.run([song_entry(second)], out, emit=events.append)
            self.assertFalse([e for e in events if e["stage"] == "song_skipped"])
            done = [e for e in events if e["stage"] in ("song_done", "song_failed")]
            self.assertEqual(len(done), 1)  # built with soundfile; without it, failed on the audio
            if done[0]["stage"] == "song_failed":
                self.assertIn("audio", done[0]["error"])

    def test_a_set_aside_package_is_up_to_date(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            (out / "songs").mkdir()
            built = {"status": "built", "package": "songs/ch_x.stfs", "size": 5, "mtime": 7,
                     "recipe_version": ch.RECIPE_VERSION}
            self.assertFalse(ch.up_to_date(built, 5, 7, out))
            for suffix in (".setaside", ".setaside-next"):
                aside = out / "songs" / f"ch_x.stfs{suffix}"
                aside.write_bytes(b"x")
                self.assertTrue(ch.up_to_date(built, 5, 7, out), suffix)
                aside.unlink()

    def test_one_converter_at_a_time(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "out"
            held = ch.ConvertLock(out / ch.LOCK_FILE)
            self.assertTrue(held.acquire())
            try:
                self.assertFalse(ch.ConvertLock(out / ch.LOCK_FILE).acquire())
                with self.assertRaises(ch.ConverterBusy):
                    ch.run([], out, emit=lambda e: None)
            finally:
                held.release()
            again = ch.ConvertLock(out / ch.LOCK_FILE)
            self.assertTrue(again.acquire())
            again.release()
            self.assertEqual(ch.run([], out, emit=lambda e: None), {"built": 0, "failed": 0, "skipped": 0})

    def test_the_manifest_is_written_every_few_songs_and_a_failed_write_isnt_fatal(self):
        from unittest import mock  # noqa: PLC0415

        with tempfile.TemporaryDirectory() as tmp:
            songs = []
            for i in range(25):  # each fails at once: no chart
                folder = Path(tmp) / f"s{i:02}"
                folder.mkdir()
                (folder / "song.ini").write_text("[song]\nname = x\n", encoding="utf-8")
                songs.append(song_entry(folder))
            out = Path(tmp) / "out"
            real = ch.save_manifest
            calls = []

            def flaky(path, manifest):
                calls.append(len(manifest["songs"]))
                if len(calls) == 1:
                    raise OSError("disk full")
                real(path, manifest)

            with mock.patch.object(ch, "save_manifest", flaky), mock.patch("sys.stderr", io.StringIO()):
                counts = ch.run(songs, out, emit=lambda e: None)
            self.assertEqual(counts["failed"], 25)
            self.assertLessEqual(len(calls), 5)  # not one a song
            manifest = json.loads((out / ch.MANIFEST).read_text(encoding="utf-8"))
            self.assertEqual(len(manifest["songs"]), 25)  # the last write has them all

    def test_a_runtime_without_soundfile_stops_before_any_song(self):
        # each song would otherwise be recorded as failed, and not tried again
        from unittest import mock  # noqa: PLC0415

        from content_import import runner  # noqa: PLC0415
        from content_import.clonehero import audio  # noqa: PLC0415

        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp) / "song"
            folder.mkdir()
            (folder / "song.ini").write_text("[song]\nname = x\n", encoding="utf-8")
            (folder / "notes.chart").write_text("[Song]\n{\n}\n", encoding="utf-8")
            songs = Path(tmp) / "songs.json"
            songs.write_text(json.dumps({"schema_version": 1, "songs": [song_entry(folder)]}), encoding="utf-8")
            out = Path(tmp) / "out"
            events = []

            def missing():
                raise audio.AudioError("the audio converter (soundfile) isn't installed") from ImportError("x")

            with mock.patch.object(audio, "require_soundfile", missing), \
                    mock.patch.object(runner, "emit", events.append), \
                    mock.patch("sys.stderr", io.StringIO()):
                code = runner.main(["clonehero", "--songs", str(songs), "--out", str(out)])
            self.assertEqual(code, 1)
            self.assertEqual([e["stage"] for e in events], ["error"])
            self.assertIn("soundfile", events[0]["error"])
            self.assertFalse((out / ch.MANIFEST).exists())


@unittest.skipUnless(HAVE_SOUNDFILE, "soundfile isn't installed (Content Import's runtime has it)")
class PackageTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.out = self.root / "out"

    def tearDown(self):
        self.tmp.cleanup()

    def _files(self, package: Path) -> dict[str, bytes]:
        with StfsReader(package) as p:
            return {e["path"]: p.read(e) for e in p.files if not e["dir"]}

    def test_song_package_contents(self):
        folder = make_song(self.root / "songs" / "A", stems=("song", "guitar"))
        result = ch.convert_song(folder, "folder", self.out)
        self.assertEqual(result.status, "built", result.reason)
        self.assertRegex(result.shortname, r"^ch_[0-9a-f]{12}$")
        self.assertTrue(2_100_000_000 <= result.song_id <= 2_147_483_647)
        package = self.out / result.package
        self.assertTrue(package.is_file())
        self.assertEqual(list(self.out.glob("songs/*.part")), [])
        files = self._files(package)
        s = result.shortname
        expected = {"songs/songs.dta", f"songs/{s}/{s}.mid", f"songs/{s}/{s}.mogg",
                    f"songs/{s}/gen/{s}.milo_xbox"}
        if HAVE_PIL:
            expected.add(f"songs/{s}/gen/{s}_keep.png_xbox")
        self.assertEqual(set(files), expected)
        # the generated venue is in the song milo, as the disc songs carry theirs
        from content_import.clonehero.venue_milo import read_milo_keys
        self.assertTrue(read_milo_keys(files[f"songs/{s}/gen/{s}.milo_xbox"])["shot_bg"])
        self.assertNotIn(b"VENUE", files[f"songs/{s}/{s}.mid"])
        dta = files["songs/songs.dta"].decode("utf-8")
        self.assertIn(f"(song_id {result.song_id})", dta)
        self.assertIn('(name "Test Song A")', dta)
        self.assertIn("(guitar (0 1))", dta)
        self.assertIn("(game_origin clonehero)", dta)
        mogg = files[f"songs/{s}/{s}.mogg"]
        version, ogg_offset = int.from_bytes(mogg[:4], "little"), int.from_bytes(mogg[4:8], "little")
        self.assertEqual(version, 10)
        self.assertEqual(mogg[ogg_offset:ogg_offset + 4], b"OggS")
        mid = files[f"songs/{s}/{s}.mid"]
        self.assertEqual(mid[:4], b"MThd")
        self.assertEqual(int.from_bytes(mid[12:14], "big"), 480)

    def test_sng_song(self):
        from content_import.clonehero import ini, sng
        folder = make_song(self.root / "src" / "S", tag="S", stems=("song", "drums"))
        meta = ini.read_song_ini((folder / "song.ini").read_bytes())
        files = {p.name: p.read_bytes() for p in folder.iterdir() if p.name != "song.ini"}
        path = self.root / "S.sng"
        path.write_bytes(sng.build_sng(meta, files))
        result = ch.convert_song(path, "sng", self.out)
        self.assertEqual(result.status, "built", result.reason)
        same = ch.convert_song(folder, "folder", self.root / "out2")
        self.assertEqual((same.shortname, same.song_id), (result.shortname, result.song_id))
        dta = self._files(self.out / result.package)["songs/songs.dta"].decode("utf-8")
        self.assertIn("(drum (0 1))", dta)
        self.assertIn("(guitar (2 3))", dta)  # charted, no stem: a silent pair

    def test_run_merges_manifest_skips_taken_ids_and_reports(self):
        a = make_song(self.root / "songs" / "A", tag="A")
        b = make_song(self.root / "songs" / "B", tag="B")
        copy_of_a = make_song(self.root / "songs" / "A copy", tag="A")  # the same song again
        self.out.mkdir(parents=True)
        (self.out / "songs").mkdir()
        (self.out / "songs" / "leftover.stfs.part").write_bytes(b"half")
        ch.save_manifest(self.out / ch.MANIFEST, {"songs": {"elsewhere": {"status": "failed", "size": 1}}})

        events = []
        counts = ch.run([song_entry(a), song_entry(b), song_entry(copy_of_a)], self.out, emit=events.append)
        self.assertEqual(counts, {"built": 2, "failed": 0, "skipped": 1})
        self.assertFalse((self.out / "songs" / "leftover.stfs.part").exists())
        stages = [e["stage"] for e in events]
        self.assertEqual(stages[0], "start")
        self.assertEqual(stages[-1], "done")
        self.assertEqual(stages.count("progress"), 3)
        skipped = [e for e in events if e["stage"] == "song_skipped"]
        self.assertEqual(skipped[0]["item"], str(copy_of_a))
        self.assertIn("already another song's", skipped[0]["skipped_reason"])
        done = [e for e in events if e["stage"] == "song_done"]
        for e in done:
            self.assertEqual(set(e), {"stage", "game", "item", "package", "shortname", "song_id", "name", "artist"})
            self.assertEqual(e["game"], "clonehero")

        manifest = json.loads((self.out / ch.MANIFEST).read_text(encoding="utf-8"))
        self.assertIn("elsewhere", manifest["songs"])  # not given: kept as it was
        entry = manifest["songs"][str(a)]
        self.assertEqual(entry["status"], "built")
        self.assertEqual(entry["recipe_version"], ch.RECIPE_VERSION)
        self.assertEqual(entry["package"], f"songs/{entry['shortname']}.stfs")
        import hashlib
        self.assertEqual(hashlib.sha256((self.out / entry["package"]).read_bytes()).hexdigest(), entry["sha256"])

        # again as they are: nothing rebuilt; the player's library now lists A's id (its own)
        stamp = (self.out / entry["package"]).stat().st_mtime_ns
        events = []
        counts = ch.run([song_entry(a), song_entry(b)], self.out, skip_ids={entry["song_id"]},
                        skip_shortnames={entry["shortname"]}, emit=events.append)
        self.assertEqual(counts["built"], 2)
        self.assertEqual((self.out / entry["package"]).stat().st_mtime_ns, stamp)

        # a changed source is rebuilt, and its own id in the library doesn't block it
        (a / "song.ini").write_text(INI % "A" + "\nloading_phrase = hi\n", encoding="utf-8")
        events = []
        counts = ch.run([song_entry(a)], self.out, skip_ids={entry["song_id"]}, emit=events.append)
        self.assertEqual(counts, {"built": 1, "failed": 0, "skipped": 0})

        # another source with A's id in the library is left out
        events = []
        counts = ch.run([song_entry(copy_of_a)], self.out, skip_ids={entry["song_id"]}, emit=events.append)
        self.assertEqual(counts, {"built": 0, "failed": 0, "skipped": 1})

    def test_jobs_give_the_same_packages(self):
        songs = [make_song(self.root / "songs" / t, tag=t, seconds=6) for t in ("A", "B", "C")]
        one = self.root / "one"
        two = self.root / "two"
        ch.run([song_entry(s) for s in songs], one, jobs=1, emit=lambda e: None)
        ch.run([song_entry(s) for s in songs], two, jobs=2, emit=lambda e: None)
        m1 = json.loads((one / ch.MANIFEST).read_text(encoding="utf-8"))["songs"]
        m2 = json.loads((two / ch.MANIFEST).read_text(encoding="utf-8"))["songs"]
        self.assertEqual({k: v["sha256"] for k, v in m1.items()}, {k: v["sha256"] for k, v in m2.items()})


if __name__ == "__main__":
    unittest.main()
