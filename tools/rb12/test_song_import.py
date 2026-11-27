"""Test the disc catalog conversion and the package reader's normal entry point."""
import struct
import tempfile
import unittest
from pathlib import Path

from song_import import make_metadata, midi_length_ms, read_catalog, reference_matches_disc
from song_stfs import write_package
from rv_import import Stfs


def dtb_array(*nodes):
    return struct.pack("<hi", len(nodes), 0) + b"".join(nodes)


def dtb_list(*nodes):
    return struct.pack("<i", 0x10) + dtb_array(*nodes)


def dtb_text(text, kind=5):
    encoded = text.encode("latin-1")
    return struct.pack("<ii", kind, len(encoded)) + encoded


def dtb_int(value):
    return struct.pack("<ii", 0, value)


def test_midi():
    # Change tempo from 500 to 1,000 ms per quarter at tick 480.
    tempo = bytes.fromhex("00 ff 51 03 07 a1 20 83 60 ff 51 03 0f 42 40 00 ff 2f 00")
    events = bytes.fromhex("00 ff 03 06") + b"EVENTS"
    events += bytes.fromhex("87 40 ff 01 05") + b"[end]" + bytes.fromhex("83 60 ff 2f 00")
    return (
        b"MThd" + struct.pack(">IHHH", 6, 1, 2, 480)
        + b"MTrk" + struct.pack(">I", len(tempo)) + tempo
        + b"MTrk" + struct.pack(">I", len(events)) + events
    )


class SongImportTest(unittest.TestCase):
    def test_length_uses_chart_end_and_tempo_changes(self):
        self.assertEqual(midi_length_ms(test_midi()), 1500)

    def test_reference_must_point_to_disc_files(self):
        self.assertTrue(reference_matches_disc(
            b"(example (name \"Title\") (song (tracks ()) ('name' 'songs/example/example')))", "example"
        ))
        self.assertFalse(reference_matches_disc(
            b"(example (song (name songs/example/example) (midi_file songs/remix/example.mid)))", "example"
        ))

    def test_catalog_keeps_string_types_and_uses_native_or_stable_id(self):
        entry = dtb_list(
            dtb_text("example"),
            dtb_list(dtb_text("name"), dtb_text('Example (Live)', 0x12)),
            dtb_list(dtb_text("song"), dtb_list(dtb_text("name"), dtb_text("songs/example/example", 0x12))),
            dtb_list(dtb_text("song_id"), dtb_int(123)),
            dtb_list(dtb_text("format"), dtb_int(4)),
        )
        fields = read_catalog(b"\x01" + dtb_array(entry))["example"]
        rb2 = make_metadata("example", fields, 2, test_midi()).decode("latin-1")
        self.assertIn('(name "Example (Live)")', rb2)
        self.assertIn("(song_id 123)", rb2)
        self.assertIn("(game_origin rb2)", rb2)
        self.assertIn("(format 10)", rb2)
        self.assertIn("(song_length 1500)", rb2)
        self.assertNotIn("(format 4)", rb2)
        del fields["song_id"]
        fallback = make_metadata("example", fields, 2, test_midi())
        self.assertRegex(fallback, rb"\(song_id 1[0-9]{9}\)")
        self.assertEqual(fallback, make_metadata("example", fields, 2, test_midi()))
        rb1 = make_metadata("example", fields, 1, test_midi())
        self.assertIn(b"(exported TRUE)", rb1)
        self.assertIn(b"(game_origin rb1)", rb1)

    def test_package_round_trip_spans_hash_tables(self):
        files = {
            "songs/songs.dta": b"(example)",
            "songs/example/example.mid": b"MThd" + bytes(range(256)) * 3000,
        }
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "song.stfs"
            write_package(path, "Example", 2, files)
            package = Stfs(path)
            try:
                actual = {entry["path"]: package.read(entry) for entry in package.files if not entry["dir"]}
            finally:
                package.close()
            self.assertEqual(actual, files)


if __name__ == "__main__":
    unittest.main()
