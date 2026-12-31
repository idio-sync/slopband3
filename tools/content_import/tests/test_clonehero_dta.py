"""song.ini reading, songs.dta entries and song ids for Clone Hero songs."""
from pathlib import Path
import re
import sys
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.clonehero import dta, ids, ini

LAYOUT = {
    "tracks": {"drum": [0, 1], "bass": [2, 3], "guitar": [4, 5], "vocals": [6], "keys": []},
    "pans": [-1.0, 1.0, -1.0, 1.0, -1.0, 1.0, 0.0, -1.0, 1.0, -1.0, 1.0],
    "vols": [0.0] * 11,
    "cores": [-1, -1, -1, -1, 1, 1, -1, -1, -1, -1, -1],
    "crowd_channels": [9, 10],
}
PARTS = {"guitar": True, "bass": True, "drum": True, "keys": False, "vocals": True}


def entry(meta, **kw):
    args = dict(layout=LAYOUT, song_length_ms=200_000, parts=PARTS, vocal_parts=1, hopo_threshold=170)
    args.update(kw)
    return dta.make_dta("ch_0123456789ab", 2_123_456_789, meta, **args)


def field(text, key):
    m = re.search(r"\(" + re.escape(key) + r" ([^()\n]*)\)", text)
    return m.group(1) if m else None


def balanced(text):
    depth = 0
    in_string = False
    for c in text:
        if c == '"':
            in_string = not in_string
        elif not in_string and c == "(":
            depth += 1
        elif not in_string and c == ")":
            depth -= 1
            if depth < 0:
                return False
    return depth == 0 and not in_string


class SongIniTest(unittest.TestCase):
    def test_sections_case_bom_and_blanks(self):
        data = "﻿[Song]\r\nName = Hello\r\nARTIST=World\r\n; a comment\r\nalbum =\r\nDelay = -150\r\n".encode()
        meta = ini.read_song_ini(data)
        self.assertEqual(meta, {"name": "Hello", "artist": "World", "album": "", "delay": "-150"})

    def test_other_encodings(self):
        self.assertEqual(ini.read_song_ini("[song]\nname = Café\n".encode("cp1252"))["name"], "Café")
        self.assertEqual(ini.read_song_ini("[song]\nname = 音\n".encode("utf-16"))["name"], "音")

    def test_song_section_preferred_and_last_nonblank_wins(self):
        meta = ini.read_song_ini(b"[other]\nname = X\n[SONG]\nname = A\nname =\nyear = 1999\n")
        self.assertEqual(meta, {"name": "A", "year": "1999"})
        self.assertEqual(ini.read_song_ini(b"name = Loose\n"), {"name": "Loose"})

    def test_chart_metadata_fills_blanks(self):
        chart = ini.chart_metadata({"Name": "Chart Name", "Year": ", 2002", "PreviewStart": "45.5", "Offset": "0"})
        merged = ini.merge_metadata({"name": "", "artist": "Ini Artist"}, chart)
        self.assertEqual(merged["name"], "Chart Name")
        self.assertEqual(merged["artist"], "Ini Artist")
        self.assertEqual(merged["year"], "2002")
        self.assertEqual(merged["preview_start_time"], "45500")

    def test_delay_sign(self):
        self.assertEqual(ini.delay_ms({"delay": "250"}, -2.0), 250.0)
        self.assertEqual(ini.delay_ms({"delay": "0"}, -2.0), -2000.0)
        self.assertEqual(ini.delay_ms({}, 0.5), 500.0)
        self.assertEqual(ini.delay_ms({}), 0.0)

    def test_hopo_thresholds(self):
        self.assertEqual(ini.hopo_threshold({}, chart_format="mid", resolution=480), 161)
        self.assertEqual(ini.hopo_threshold({}, chart_format="chart", resolution=192), 65)
        self.assertEqual(ini.hopo_threshold({}, chart_format="chart", resolution=480), 162)
        self.assertEqual(ini.hopo_threshold({"hopo_frequency": "170"}, chart_format="mid", resolution=192), 170)
        self.assertEqual(ini.hopo_threshold({"eighthnote_hopo": "1"}, chart_format="mid", resolution=480), 241)
        self.assertEqual(ini.to_480(170, 192), 425)
        self.assertEqual(ini.to_480(161, 480), 161)


class DtaTest(unittest.TestCase):
    META = {"name": 'Say "Hi" <color=#FF0000>Now</color>', "artist": "Band", "album": "Record",
            "genre": "Progressive Metal", "year": "Released 1998", "album_track": "3",
            "diff_guitar": "0", "diff_bass": "6", "diff_drums": "-1", "diff_vocals": "3", "diff_band": "4",
            "preview_start_time": "45000", "rating": "2", "vocal_gender": "female"}

    def test_entry_fields(self):
        text = entry(self.META, audio_shift_ms=2000.0, solos=["guitar", "drum"], average_bpm=170)
        self.assertTrue(balanced(text), text)
        self.assertTrue(text.startswith("(ch_0123456789ab\n"))
        self.assertIn('(name "Say \\qHi\\q Now")', text)
        self.assertEqual(field(text, "song_id"), "2123456789")
        self.assertIn('(name "songs/ch_0123456789ab/ch_0123456789ab")', text)
        self.assertIn("((drum (0 1))\n          (bass (2 3))\n          (guitar (4 5))\n          (vocals (6))))", text)
        self.assertNotIn("(keys", text.split("(rank")[0])
        self.assertEqual(field(text, "crowd_channels"), "9 10")
        self.assertEqual(field(text, "hopo_threshold"), "170")
        self.assertEqual(field(text, "vocal_parts"), "1")
        self.assertEqual(field(text, "preview"), "47000 77000")
        self.assertEqual(field(text, "song_length"), "200000")
        self.assertEqual(field(text, "genre"), "prog")
        self.assertEqual(field(text, "year_released"), "1998")
        self.assertEqual(field(text, "album_track_number"), "3")
        self.assertEqual(field(text, "game_origin"), "clonehero")
        self.assertEqual(field(text, "encoding"), "utf8")
        self.assertEqual(field(text, "rating"), "2")
        self.assertEqual(field(text, "vocal_gender"), "female")
        self.assertEqual(field(text, "anim_tempo"), "kTempoFast")
        self.assertEqual(field(text, "drum_bank"), "sfx/kit01_bank.milo")
        self.assertIn("(solo (guitar drum))", text)
        self.assertIn('(album_name "Record")', text)

    def test_autochart_origin(self):
        def origin(**meta):
            return field(entry(meta={**self.META, **meta}), "game_origin")
        self.assertEqual(origin(autochart_ai_generated="true"), "autochart")
        self.assertEqual(origin(charter="Autochart"), "autochart")
        self.assertEqual(origin(charter="Autochart (AI-generated)"), "autochart")
        self.assertEqual(origin(charter="Someone; Autochart"), "autochart")
        self.assertEqual(origin(charter="Autocharter"), "clonehero")
        # exported by Autochart, but charted by hand
        self.assertEqual(origin(charter="Someone", autochart_export="1"), "clonehero")

    def test_ranks(self):
        r = dta.ranks(self.META, PARTS)
        self.assertEqual(r["drum"], 0)                                     # -1: no part
        self.assertEqual(r["keys"], 0)                                     # no notes
        self.assertLess(r["guitar"], dta.RANK_TIERS["guitar"][0])          # 0: Warmup
        self.assertGreater(r["guitar"], 0)
        self.assertGreaterEqual(r["bass"], dta.RANK_TIERS["bass"][5])      # 6: Impossible
        lo, hi = dta.RANK_TIERS["vocals"][2], dta.RANK_TIERS["vocals"][3]  # 3: Moderate
        self.assertTrue(lo <= r["vocals"] < hi)
        lo, hi = dta.RANK_TIERS["band"][3], dta.RANK_TIERS["band"][4]
        self.assertTrue(lo <= r["band"] < hi)
        for part in ("real_guitar", "real_bass", "real_keys"):
            self.assertEqual(r[part], 0)
        # a part with notes and no diff_* takes diff_band
        r = dta.ranks({"diff_band": "5"}, {"guitar": True})
        self.assertTrue(dta.RANK_TIERS["guitar"][4] <= r["guitar"] < dta.RANK_TIERS["guitar"][5])
        self.assertTrue(dta.RANK_TIERS["band"][4] <= r["band"] < dta.RANK_TIERS["band"][5])

    def test_every_tier_lands_in_its_range(self):
        for part, bounds in dta.RANK_TIERS.items():
            edges = (1,) + bounds + (10_000,)
            for tier in range(7):
                value = dta.rank_for(part, tier)
                self.assertTrue(edges[tier] <= value < edges[tier + 1], (part, tier, value))

    def test_preview_defaults(self):
        text = entry({"name": "x", "preview_start_time": "0"})
        self.assertEqual(field(text, "preview"), "70000 100000")
        text = entry({"name": "x", "preview_start_time": "10000", "preview_end_time": "20000"}, audio_shift_ms=-500)
        self.assertEqual(field(text, "preview"), "9500 19500")
        text = entry({"name": "x"}, song_length_ms=20_000)
        start, end = map(int, field(text, "preview").split())
        self.assertLessEqual(end, 20_000)
        self.assertLess(start, end)

    def test_genres(self):
        cases = {"J-Pop": "jrock", "Anime": "jrock", "Pop Punk": "punk", "Pop": "popdanceelectronic",
                 "Pop Rock": "poprock", "Hard Rock": "rock", "Nu Metal": "numetal", "Metalcore": "metal",
                 "Hip-Hop": "hiphoprap", "Alternative Rock": "alternative", "Indie Rock": "indierock",
                 "Electronic": "popdanceelectronic", "Dubstep": "popdanceelectronic", "Ska": "reggaeska",
                 "Classic Rock": "classicrock", "Southern Rock": "southernrock", "": "other",
                 "Video Game": "popdanceelectronic", "Polka": "other", "Demo": "other"}
        for text, genre in cases.items():
            self.assertEqual(dta.map_genre(text), genre, text)

    def test_defaults_for_a_bare_ini(self):
        text = entry({}, parts={"guitar": True})
        self.assertTrue(balanced(text))
        self.assertIn('(name "ch_0123456789ab")', text)
        self.assertIn('(artist "Unknown Artist")', text)
        self.assertEqual(field(text, "year_released"), "0")
        self.assertEqual(field(text, "rating"), "4")
        self.assertNotIn("album_name", text)
        self.assertNotIn("(solo", text)

    def test_no_crowd_no_tracks(self):
        text = entry({"name": "x"}, layout={"tracks": {}, "pans": [-1, 1], "vols": [0, 0], "cores": [-1, -1]})
        self.assertTrue(balanced(text))
        self.assertNotIn("crowd_channels", text)
        self.assertIn("(tracks\n         ())", text)


class IdsTest(unittest.TestCase):
    META = {"name": "Song", "artist": "Band", "album": "Record", "charter": "Someone"}

    def test_stable_and_in_range(self):
        shortname, song_id = ids.song_identity(b"chart bytes", self.META)
        self.assertEqual((shortname, song_id), ids.song_identity(b"chart bytes", dict(self.META)))
        self.assertRegex(shortname, r"^ch_[0-9a-f]{12}$")
        self.assertTrue(ids.SONG_ID_MIN <= song_id <= ids.SONG_ID_MAX)
        # pinned, so a change to the hash (which would orphan players' scores) shows up here
        self.assertEqual((shortname, song_id), ("ch_58a16dcf96e9", 2137426260))

    def test_normalized_metadata(self):
        same = {"name": "  <b>SONG</b> ", "artist": "band", "album": "Record", "charter": "someone"}
        self.assertEqual(ids.song_identity(b"chart bytes", self.META), ids.song_identity(b"chart bytes", same))
        self.assertNotEqual(ids.song_identity(b"chart bytes", self.META),
                            ids.song_identity(b"chart bytes!", self.META))
        self.assertNotEqual(ids.song_identity(b"chart bytes", self.META),
                            ids.song_identity(b"chart bytes", dict(self.META, name="Other")))
        # extra keys don't matter
        self.assertEqual(ids.song_identity(b"chart bytes", self.META),
                         ids.song_identity(b"chart bytes", dict(self.META, delay="10", genre="Rock")))

    def test_spread(self):
        found = {ids.song_identity(str(i).encode(), self.META)[1] for i in range(2000)}
        self.assertEqual(len(found), 2000)
        self.assertGreater(max(found) - min(found), 40_000_000)


if __name__ == "__main__":
    unittest.main()
