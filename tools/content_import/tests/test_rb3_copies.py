"""Rb3Source over each kind of Rock Band 3 copy band3 plays: a folder, an .iso, a GoD copy,
and an added version's files (Title Update 5's or Rock Band 3 Deluxe's) over any of them."""
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import import PROTOCOL_PREFIX
from content_import.runner import main as runner_main
from content_import.sources import Rb3Source, SourceError, open_copy
from content_import.tests.fixtures import (
    make_ark,
    make_disc_files,
    make_xdvdfs,
    write_god_copy,
    write_iso_copy,
)

RB3 = 0x45410914
MAIN = {"ui/a.dtb": b"MAIN_A" * 900, "world/b.milo_xbox": b"MAIN_B" * 700}


def _ark_files(files: dict[str, bytes], base: str) -> dict[str, bytes]:
    hdr, parts = make_ark(6, files, ark_base=base, part_limit=4096)
    return {f"gen/{base}.hdr": hdr, **{f"gen/{name}": data for name, data in parts.items()}}


def _write(folder: Path, files: dict[str, bytes]) -> Path:
    for rel, data in files.items():
        path = folder / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return folder


def _package(title_folder: Path) -> Path:
    return title_folder / "00007000" / "AABBCCDD"


class Rb3CopiesTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        self.main = _ark_files(MAIN, "main_xbox")
        # a disc's own patch archive, which a version's replaces
        self.disc = {
            "default.xex": b"XEX2",
            **self.main,
            **_ark_files({"ui/a.dtb": b"DISC_PATCH_A"}, "patch_xbox"),
        }
        self.version_files = _ark_files({"ui/a.dtb": b"ADDED_A", "ui/new.dtb": b"NEW"}, "patch_xbox")
        self.folder = _write(self.tmp / "extracted", self.disc)
        with Rb3Source(self.folder) as rb3:
            self.folder_fingerprint = rb3.fingerprint

    def check_reads_as_the_folder(self, path: Path):
        with Rb3Source(path) as rb3:
            self.assertEqual(rb3.fingerprint, self.folder_fingerprint)
            self.assertEqual(rb3.list(), ["ui/a.dtb", "world/b.milo_xbox"])
            self.assertEqual(rb3.read("ui/a.dtb"), b"DISC_PATCH_A")
            self.assertEqual(rb3.read_main("ui/a.dtb"), MAIN["ui/a.dtb"])
            self.assertEqual(rb3.read("world/b.milo_xbox"), MAIN["world/b.milo_xbox"])
        # nothing of the copy is left open
        for file in [path] if path.is_file() else []:
            file.rename(file.with_name("moved"))

    def test_iso(self):
        self.check_reads_as_the_folder(write_iso_copy(self.tmp / "rb3.iso", make_xdvdfs(self.disc)))

    def test_iso_of_a_whole_disc(self):
        iso = write_iso_copy(self.tmp / "rb3.iso", make_xdvdfs(self.disc), partition_base=0x2080000)
        self.check_reads_as_the_folder(iso)

    def test_god_package(self):
        title = write_god_copy(self.tmp, RB3, make_xdvdfs(self.disc))
        self.check_reads_as_the_folder(_package(title))

    def test_god_package_as_the_xbox_writes_it(self):
        title = write_god_copy(self.tmp, RB3, make_xdvdfs(self.disc), enhanced=True)
        self.check_reads_as_the_folder(_package(title))

    def test_god_package_with_a_start_block(self):
        image = make_xdvdfs(self.disc, first_sector=40)
        title = write_god_copy(self.tmp, RB3, image, start_block=20)
        self.check_reads_as_the_folder(_package(title))

    def test_god_folder(self):
        self.check_reads_as_the_folder(write_god_copy(self.tmp, RB3, make_xdvdfs(self.disc)))

    def test_upper_case_names_on_the_disc(self):
        disc = {k.replace("gen/", "GEN/").replace("main_xbox.hdr", "MAIN_XBOX.HDR"): v
                for k, v in self.disc.items()}
        self.check_reads_as_the_folder(write_iso_copy(self.tmp / "rb3.iso", make_xdvdfs(disc)))

    def test_version_replaces_the_copys_patch(self):
        version = _write(self.tmp / "tu5", self.version_files)
        patched = _write(self.tmp / "patched", {**self.main, **self.version_files})
        with Rb3Source(patched) as rb3:
            expected = rb3.fingerprint
        self.assertNotEqual(expected, self.folder_fingerprint)
        iso = write_iso_copy(self.tmp / "rb3.iso", make_xdvdfs(self.disc))
        for copy in (self.folder, iso):
            with self.subTest(copy=copy.name), Rb3Source(copy, version) as rb3:
                self.assertEqual(rb3.fingerprint, expected)
                self.assertEqual(rb3.read("ui/a.dtb"), b"ADDED_A")
                self.assertEqual(rb3.read("ui/new.dtb"), b"NEW")
                self.assertEqual(rb3.read_main("ui/a.dtb"), MAIN["ui/a.dtb"])

    def test_version_without_a_patch_leaves_the_copys(self):
        version = _write(self.tmp / "xex_only", {"default.xex": b"XEX2"})
        with Rb3Source(self.folder, version) as rb3:
            self.assertEqual(rb3.fingerprint, self.folder_fingerprint)

    def test_what_isnt_a_copy_says_so(self):
        junk = self.tmp / "junk.iso"
        junk.write_bytes(b"\0" * 200000)
        no_archive = write_iso_copy(self.tmp / "other.iso", make_xdvdfs({"default.xex": b"XEX2"}))
        for path in (junk, no_archive, self.tmp / "missing"):
            with self.subTest(path=path.name), self.assertRaises(SourceError):
                Rb3Source(path)
        # and none of them is left open
        junk.unlink()
        no_archive.unlink()

    def test_runner_takes_a_disc_image_and_a_version(self):
        version = _write(self.tmp / "tu5", self.version_files)
        iso = write_iso_copy(self.tmp / "rb3.iso", make_xdvdfs(self.disc))
        with Rb3Source(self.folder, version) as rb3:
            expected = rb3.fingerprint
        out = io.StringIO()
        with patch("sys.stdout", out):
            code = runner_main(["rb3-info", "--rb3", str(iso), "--rb3-version", str(version)])
        self.assertEqual(code, 0)
        event = json.loads(out.getvalue().splitlines()[0][len(PROTOCOL_PREFIX):])
        self.assertEqual(event["rb3_fingerprint"], expected)


class GodLayoutCopyTest(unittest.TestCase):
    def test_other_games_xbox_written_god_copies_open_too(self):
        disc, raw_hdr = make_disc_files("rb2", [("everlong", "Everlong", None)])
        with tempfile.TemporaryDirectory() as tmp:
            title = write_god_copy(Path(tmp), 0x45410869, make_xdvdfs(disc), enhanced=True)
            with open_copy(title) as copy:
                self.assertEqual(copy.identify().game, "rb2")
                self.assertEqual(copy.identify().fingerprint, hashlib.sha256(raw_hdr).hexdigest())


if __name__ == "__main__":
    unittest.main()
