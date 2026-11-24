"""Unit tests for GoD, ISO, extracted disc/ARK readers, ARK v3/v5/v6, and copy discovery."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.sources import SourceError, discover_copies, open_copy, read_xex_title_id
from content_import.sources.ark import parse_encrypted_header
from content_import.tests.fixtures import (
    make_ark,
    make_disc_files,
    make_songs_dtb,
    make_test_midi,
    make_xex2,
    make_xdvdfs,
    write_god_copy,
    write_iso_copy,
)


class SourcesTest(unittest.TestCase):
    def test_xex2_title_id_parsing(self):
        self.assertEqual(read_xex_title_id(make_xex2(0x45410829)), 0x45410829)
        self.assertEqual(read_xex_title_id(make_xex2(0x45410869)), 0x45410869)
        self.assertIsNone(read_xex_title_id(b"NOT_AN_XEX"))

    def test_ark_v3_v5_v6_multipart_roundtrip(self):
        payload_a = b"A" * 500
        payload_b = b"B" * 700
        for ver in (3, 5, 6):
            raw_hdr, parts = make_ark(
                ver,
                {"songs/a/a.mid": payload_a, "songs/b/b.mogg": payload_b},
                part_limit=400,
            )
            self.assertGreaterEqual(len(parts), 3)
            parsed_ver, sizes, names, entries, trailing = parse_encrypted_header(raw_hdr)
            self.assertEqual(parsed_ver, ver)
            self.assertEqual(sum(sizes), len(payload_a) + len(payload_b))
            self.assertEqual(len(entries), 2)
            self.assertEqual(trailing, 0)
            if ver >= 5:
                self.assertEqual(len(names), len(parts))

    def test_open_god_root_and_data_dir_and_multipart_read(self):
        disc_files, raw_hdr = make_disc_files(
            "rb1",
            [("maps", "Maps", 1001), ("wave", "Wave of Mutilation", 1002)],
            part_limit=300,  # force reads across multiple ARK parts
        )
        xdvdfs = make_xdvdfs(disc_files)
        with tempfile.TemporaryDirectory() as tmp:
            root = write_god_copy(Path(tmp), 0x45410829, xdvdfs)
            data_dir = root / "00007000" / "AABBCCDD.data"

            for target in (root, root / "00007000", data_dir):
                with open_copy(target) as copy:
                    info = copy.identify()
                    self.assertEqual(info.game, "rb1")
                    self.assertEqual(info.format, "god")
                    self.assertEqual(info.title_id, "45410829")
                    self.assertEqual(info.ark_version, 3)
                    self.assertEqual(info.fingerprint, hashlib.sha256(raw_hdr).hexdigest())
                    self.assertIn("songs/maps/maps.mid", copy.list())
                    self.assertEqual(copy.read("songs/maps/maps.mid"), make_test_midi())
                    self.assertEqual(copy.read_disc("videos/intro.bik"), b"BIKirb1")

    def test_open_iso_at_offset_zero_and_xgd3_offset(self):
        disc_files, raw_hdr = make_disc_files("rb2", [("hellothere", "Hello There", None)], part_limit=256)
        xdvdfs = make_xdvdfs(disc_files)
        expected_fp = hashlib.sha256(raw_hdr).hexdigest()
        with tempfile.TemporaryDirectory() as tmp:
            iso0 = write_iso_copy(Path(tmp) / "rb2_raw.iso", xdvdfs, partition_base=0)
            iso_xgd3 = write_iso_copy(Path(tmp) / "rb2_xgd3.iso", xdvdfs, partition_base=0x2080000)

            for iso in (iso0, iso_xgd3):
                with open_copy(iso) as copy:
                    info = copy.identify()
                    self.assertEqual(info.game, "rb2")
                    self.assertEqual(info.format, "iso")
                    self.assertEqual(info.title_id, "45410869")
                    self.assertEqual(info.ark_version, 5)
                    self.assertEqual(info.fingerprint, expected_fp)
                    self.assertEqual(copy.read("songs/hellothere/hellothere.mid"), make_test_midi())

    def test_open_extracted_disc_and_extracted_ark(self):
        disc_files, raw_hdr = make_disc_files("rb2", [("everlong", "Everlong", None)], part_limit=200)
        with tempfile.TemporaryDirectory() as tmp:
            # Extracted disc (gen/*.hdr + gen/*.ark + default.xex)
            ext_disc = Path(tmp) / "rb2_disc"
            for rel, data in disc_files.items():
                p = ext_disc / Path(*rel.split("/"))
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(data)
            with open_copy(ext_disc) as copy:
                info = copy.identify()
                self.assertEqual(info.game, "rb2")
                self.assertEqual(info.format, "extracted_disc")
                self.assertEqual(info.fingerprint, hashlib.sha256(raw_hdr).hexdigest())
                self.assertEqual(copy.read("songs/everlong/everlong.mid"), make_test_midi())

            # Extracted ARK (songs/gen/songs.dtb unpacked on disk)
            ext_ark = Path(tmp) / "rb2_ark"
            (ext_ark / "songs" / "gen").mkdir(parents=True)
            (ext_ark / "songs" / "gen" / "songs.dtb").write_bytes(
                make_songs_dtb([("everlong", "Everlong", None)])
            )
            (ext_ark / "songs" / "everlong").mkdir(parents=True)
            (ext_ark / "songs" / "everlong" / "everlong.mid").write_bytes(make_test_midi())
            (ext_ark / "songs" / "everlong" / "everlong.mogg").write_bytes(b"MOGGDATA")
            with open_copy(ext_ark) as copy:
                info = copy.identify()
                self.assertEqual(info.game, "rb2")
                self.assertEqual(info.format, "extracted_ark")
                self.assertTrue(info.fingerprint.startswith("dtb:"))

    def test_discover_copies_multi_game_folder_excludes_rb3_by_default(self):
        rb1_disc, _ = make_disc_files("rb1", [("maps", "Maps", 1001)])
        rb2_disc, _ = make_disc_files("rb2", [("everlong", "Everlong", None)])
        rb3_disc, _ = make_disc_files("rb3", [("freebird", "Free Bird", 3001)])

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            write_god_copy(root / "gods", 0x45410829, make_xdvdfs(rb1_disc))
            write_iso_copy(root / "isos" / "rb2.iso", make_xdvdfs(rb2_disc))
            rb3_dir = root / "rb3_extracted"
            for rel, data in rb3_disc.items():
                p = rb3_dir / Path(*rel.split("/"))
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(data)
            # Noise files that must not crash discovery
            (root / "isos" / "corrupt.iso").write_bytes(b"not a disc image")
            (root / "readme.txt").write_text("hello", encoding="utf-8")

            found = discover_copies(root)
            self.assertEqual(sorted(c.game for c in found), ["rb1", "rb2"])

            found_with_rb3 = discover_copies(root, include_rb3=True)
            self.assertEqual(sorted(c.game for c in found_with_rb3), ["rb1", "rb2", "rb3"])

    def test_invalid_sources_raise_source_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad_iso = Path(tmp) / "empty.iso"
            bad_iso.write_bytes(b"\0" * 4096)
            with self.assertRaises(SourceError):
                open_copy(bad_iso)
            with self.assertRaises(SourceError):
                open_copy(Path(tmp) / "missing")


if __name__ == "__main__":
    unittest.main()
