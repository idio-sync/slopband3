"""Venue vocabulary: section types, shot names to MIDI focus, and the BandDirector key reader."""
from pathlib import Path
import struct
import sys
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.clonehero import venue_names as V
from content_import.clonehero.venue_measure import read_band_director


def _s(text: str) -> bytes:
    raw = text.encode("latin-1")
    return struct.pack(">I", len(raw)) + raw


def _prop_keys(prop: str, keys, ktype: int = 6, handler: str = "") -> bytes:
    out = struct.pack(">II", ktype, ktype) + _s("BandDirector")
    out += b"\x01" + struct.pack(">HII", 1, 0, 5) + _s(prop)
    out += struct.pack(">I", 0) + _s(handler) + struct.pack(">I", 0) + b"\x00"
    out += struct.pack(">I", len(keys))
    for value, frame in keys:
        if ktype == 2:
            out += _s("")
        out += _s(value) + struct.pack(">f", frame)
    return out


class SectionTypes(unittest.TestCase):
    def test_disc_and_autochart_names(self):
        cases = {
            "prc_intro_a": "intro", "[prc_verse_2]": "verse", "prc_prechorus_1": "prechorus",
            "prc_chorus_3": "chorus", "prc_gtr_solo_b": "solo", "prc_bridge": "bridge",
            "prc_breakdown": "breakdown", "prc_main_riff_2": "riff", "prc_outro_c": "outro",
            "prc_ending": "outro", "prc_bre": "outro", "prc_melody": "other",
            "section Intro 1": "intro", "Pre-Chorus 2": "prechorus", "Chorus 3": "chorus",
            "Outro 1": "outro", "Guitar Solo": "solo", "prc_build_up": "prechorus",
            "prc_build_1": "prechorus", "prc_section_1": "other",
        }
        for name, kind in cases.items():
            self.assertEqual(V.section_type(name), kind, name)


class Shots(unittest.TestCase):
    def test_every_coop_shot_maps(self):
        for name in V.COOP_SHOTS:
            self.assertIsNotNone(V.shot_parts(name), name)
            self.assertIn(V.shot_distance(name), ("far", "near", "behind", "closeup"))

    def test_focus_notes(self):
        self.assertEqual(V.shot_midi("coop_v_closeup"), ((64,), (72,)))
        self.assertEqual(V.shot_midi("coop_bg_near"), ((61, 63), (70, 73)))
        self.assertEqual(V.shot_midi("coop_k_near"), ((), (70, 73)))  # keys: no focus flag
        self.assertEqual(V.shot_midi("coop_all_far"), ((), (71,)))
        self.assertEqual(V.shot_midi("coop_d_behind"), ((62,), ()))
        self.assertEqual(V.shot_group("coop_gv_near"), "duo")
        self.assertIsNone(V.shot_parts("directed_crowd"))


class Reader(unittest.TestCase):
    def test_symbol_and_object_keys(self):
        blob = b"junk" + struct.pack(">I", 2)
        blob += _prop_keys("lightpreset", [("intro", 0.0), ("verse", 120.5)], handler="lightpreset_interp")
        blob += _prop_keys("postproc", [("ProFilm_a.pp", 0.0), ("video_a.pp", 30.0)], ktype=2)
        keys = read_band_director(blob)
        self.assertEqual(keys["lightpreset"], [(0.0, "intro"), (120.5, "verse")])
        self.assertEqual(keys["postproc"], [(0.0, "ProFilm_a.pp"), (30.0, "video_a.pp")])


if __name__ == "__main__":
    unittest.main()
