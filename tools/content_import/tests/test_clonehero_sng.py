""".sng containers (clonehero/sng.py), built in the test byte by byte."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import import clonehero
from content_import.clonehero import sng
from content_import.clonehero.midi_check import check_midi
from content_import.tests.test_clonehero_chart import make_chart

MASK = bytes([0x5A, 0x01, 0xFF, 0x80, 0x33, 0x00, 0x7E, 0x10, 0x99, 0x42, 0x0F, 0xF0, 0x24, 0x68, 0xAC, 0xE1])


def by_hand(metadata, files, mask=MASK):
    """The SNG spec's layout written out step by step, independent of build_sng."""
    meta = b"".join(struct.pack("<i", len(k.encode())) + k.encode() + struct.pack("<i", len(v.encode())) + v.encode()
                    for k, v in metadata)
    header = b"SNGPKG" + struct.pack("<I", 1) + mask
    meta_section = struct.pack("<QQ", len(meta) + 8, len(metadata)) + meta
    index_size = 8 + sum(1 + len(n.encode()) + 16 for n, _ in files)
    offset = len(header) + len(meta_section) + 8 + index_size + 8
    index = b""
    blob = b""
    for name, data in files:
        index += bytes([len(name.encode())]) + name.encode() + struct.pack("<QQ", len(data), offset)
        masked = bytes(b ^ (mask[i % 16] ^ (i & 0xFF)) for i, b in enumerate(data))
        blob += masked
        offset += len(data)
    return header + meta_section + struct.pack("<QQ", index_size, len(files)) + index + struct.pack("<Q", len(blob)) + blob


class SngTest(unittest.TestCase):
    def setUp(self):
        self.chart = make_chart({"ExpertSingle": ["768 = N 0 0", "960 = N 7 0"]}, song={"Name": "From Chart"})
        self.audio = bytes(range(256)) * 40 + b"tail"
        self.metadata = [("Name", "Sng Song"), ("artist", "Sng Band"), ("diff_guitar", "4"), ("delay", "0")]
        self.files = [("notes.chart", self.chart), ("song.opus", self.audio), ("album.jpg", b"\xff\xd8jpeg")]
        self.data = by_hand(self.metadata, self.files)

    def test_read_metadata_and_files(self):
        meta, files = sng.read_sng(self.data)
        self.assertEqual(meta, {"name": "Sng Song", "artist": "Sng Band", "diff_guitar": "4", "delay": "0"})
        self.assertEqual(files, dict(self.files))

    def test_lazy_reads_from_a_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "song.sng"
            path.write_bytes(self.data)
            with sng.SngFile(path) as package:
                self.assertEqual(package.version, 1)
                self.assertEqual(package.xor_mask, MASK)
                self.assertEqual(package.names(), ["notes.chart", "song.opus", "album.jpg"])
                self.assertEqual(package.entries["song.opus"].size, len(self.audio))
                self.assertEqual(package.read("SONG.OPUS"), self.audio)
                self.assertEqual(package.find("Notes.Chart"), "notes.chart")
                with self.assertRaises(KeyError):
                    package.read("missing.ogg")

    def test_build_sng_matches_the_spec(self):
        self.assertEqual(sng.build_sng(dict(self.metadata), dict(self.files), xor_mask=MASK), self.data)
        self.assertEqual(sng.unmask(sng.unmask(self.audio, MASK), MASK), self.audio)

    def test_bad_files(self):
        with self.assertRaises(ValueError):
            sng.read_sng(b"NOTSNG" + self.data[6:])
        with self.assertRaises(ValueError):
            sng.read_sng(self.data[:40])
        bad_version = self.data[:6] + struct.pack("<I", 2) + self.data[10:]
        with self.assertRaises(ValueError):
            sng.read_sng(bad_version)
        with self.assertRaises(ValueError):
            sng.read_sng(by_hand([], [("../evil.txt", b"x")]))
        truncated = self.data[:-3]
        with self.assertRaises(ValueError):
            sng.read_sng(truncated)

    def test_unmask_in_pieces_and_large(self):
        big = bytes((i * 7 + 3) & 0xFF for i in range(3 * sng.BLOCK + 1234))
        whole = sng.unmask(big, MASK)
        self.assertEqual(whole, bytes(b ^ (MASK[i % 16] ^ (i & 0xFF)) for i, b in enumerate(big[:5000])) + whole[5000:])
        pieces = b"".join(sng.unmask(big[a:a + 999_999], MASK, a) for a in range(0, len(big), 999_999))
        self.assertEqual(pieces, whole)

    def test_a_file_opened_as_a_stream(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "song.sng"
            path.write_bytes(self.data)
            with sng.SngFile(path) as package:
                stream = package.open("song.opus")
                self.assertEqual(stream.read(5), self.audio[:5])
                self.assertEqual(stream.seek(-4, 2), len(self.audio) - 4)
                self.assertEqual(stream.read(), b"tail")
                stream.seek(1000)
                buf = bytearray(300)
                self.assertEqual(stream.readinto(buf), 300)
                self.assertEqual(bytes(buf), self.audio[1000:1300])
                self.assertEqual(stream.tell(), 1300)
                # another file read in between doesn't upset it
                self.assertEqual(package.read("notes.chart"), self.chart)
                self.assertEqual(stream.read(10), self.audio[1300:1310])

    def test_chart_names_band3_finds_are_the_ones_the_converter_takes(self):
        # src/Content/clonehero_songs.cpp's IsSongFolderListing takes the same names
        self.assertEqual(clonehero.find_chart(["song.ini", "notes.midi"]), "notes.midi")
        self.assertEqual(clonehero.find_chart(["song.ini", "Song [Y].chart", "other.chart"]), "Song [Y].chart")
        self.assertEqual(clonehero.find_chart(["NOTES.MID", "notes.chart"]), "NOTES.MID")
        self.assertIsNone(clonehero.find_chart(["song.ini", "notes.txt", "notes.mid.bak"]))

    def test_a_song_from_an_sng(self):
        meta, files = sng.read_sng(self.data)
        name = clonehero.find_chart(files)
        self.assertEqual(name, "notes.chart")
        prepared = clonehero.prepare_chart(name, files[name], meta)
        self.assertEqual(prepared.metadata["name"], "Sng Song")      # the .sng's metadata beats the .chart's
        self.assertEqual(check_midi(prepared.midi), [])
        self.assertTrue(prepared.parts["guitar"])


if __name__ == "__main__":
    unittest.main()
