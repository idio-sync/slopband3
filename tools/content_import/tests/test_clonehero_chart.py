"""notes.chart -> MIDI (clonehero/chart.py), through the RB3 fix and checker."""
from pathlib import Path
import sys
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import import clonehero
from content_import.clonehero import chart as ch
from content_import.clonehero import midi as m
from content_import.clonehero.midi_check import check_midi
from content_import.clonehero.midi_fix import fix_midi
from content_import.tests.test_clonehero_midi import K_OPEN, K_TAP, game_gems, marks_count


def make_chart(sections: dict[str, list[str]], *, resolution=192, offset=None, sync=None, events=None,
               song=None) -> bytes:
    lines = ["[Song]", "{", f"  Resolution = {resolution}"]
    if offset is not None:
        lines.append(f"  Offset = {offset}")
    for key, value in (song or {}).items():
        lines.append(f'  {key} = "{value}"')
    lines += ["}", "[SyncTrack]", "{"]
    lines += ["  " + s for s in (sync or ["0 = TS 4", "0 = B 120000"])]
    lines += ["}", "[Events]", "{"]
    lines += ["  " + e for e in (events or [])]
    lines.append("}")
    for name, body in sections.items():
        lines += [f"[{name}]", "{"] + ["  " + b for b in body] + ["}"]
    return ("﻿" + "\r\n".join(lines) + "\r\n").encode("utf-8")


def s(tick):  # 192 -> 480 ticks
    return (tick * 960 + 192) // 384


def notes_at(track, tick):
    return {n.pitch for n in track.notes if n.start == tick}


def covered(track, tick, pitch):
    return any(n.pitch == pitch and n.start <= tick < n.end for n in track.notes)


# Expert guitar at 192 res (threshold 65 ticks):
#  1536 green              first note: strum
#  1632 red + N5           96 after: natural strum, forced -> HOPO -> 101
#  1696 yellow + N5        64 after, other lane: natural HOPO, forced -> strum -> 102
#  1760 open               64 after: natural HOPO, no marker -> 95
#  1824 blue + N6          tap -> 104
#  1920 green+red chord    96 after: strum
#  1984 green              64 after a chord with green: strum, no marker
#  2048 orange             64 after: natural HOPO, no marker
GUITAR = [
    "1536 = N 0 0", "1632 = N 1 0", "1632 = N 5 0", "1696 = N 2 0", "1696 = N 5 0",
    "1760 = N 7 0", "1824 = N 3 0", "1824 = N 6 0", "1920 = N 0 96", "1920 = N 1 96",
    "1984 = N 0 0", "2048 = N 4 0",
    "1536 = S 2 384", "1800 = E solo", "2048 = E soloend",
]


class GuitarTest(unittest.TestCase):
    def setUp(self):
        self.conv = ch.convert_chart(make_chart({
            "ExpertSingle": GUITAR,
            "HardSingle": ["1536 = N 0 0", "1760 = N 7 0", "1824 = N 3 0"],
            "EasySingle": ["1760 = N 7 0"],
        }, offset=-2))
        self.guitar = self.conv.midi.track("PART GUITAR")

    def test_gems_open_force_and_tap(self):
        g = self.guitar
        self.assertEqual(self.conv.midi.tpq, 480)
        self.assertEqual(notes_at(g, s(1536)) & set(range(60, 128)), {96, 116, 84})
        self.assertEqual(notes_at(g, s(1632)), {97, 101})
        self.assertEqual(notes_at(g, s(1696)), {98, 102})
        self.assertEqual(notes_at(g, s(1760)) - {72}, {95, 83, 60})   # expert, hard opens; easy's a green
        self.assertTrue(covered(g, s(1824), 104) is False)             # hard has an untapped note there
        self.assertEqual(notes_at(g, s(1920)), {96, 97})
        self.assertEqual(notes_at(g, s(1984)), {96})
        self.assertEqual(notes_at(g, s(2048)), {100})
        self.assertIn((0, "[ENHANCED_OPENS]"), g.texts())
        self.assertTrue(covered(g, s(1800), 103) and covered(g, s(2048), 103))
        self.assertTrue(covered(g, s(1536), 116) and not covered(g, s(1536 + 384), 116))
        # the chord's red sustain is kept; its green ends where the next green starts
        lengths = {n.pitch: n.end - n.start for n in g.notes if n.start == s(1920)}
        self.assertEqual(lengths, {97: s(1920 + 96) - s(1920), 96: s(1984) - s(1920)})
        st = self.conv.stats["PART GUITAR"]
        self.assertEqual((st["opens"], st["taps"], st["forced"]), (3, 1, 2))
        self.assertEqual(st["easy_opens_as_green"], 1)
        self.assertEqual((st["force_hopo"], st["force_strum"]), (1, 1))
        self.assertEqual(st["tap_sysex_spans"], 1)

    def test_round_trip_through_open_tap_scan(self):
        fixed = fix_midi(self.conv.midi, min_lead_in_ms=0)
        self.assertEqual(check_midi(fixed.data), [])
        gems = game_gems(fixed.data, "PART GUITAR")
        self.assertEqual(marks_count(gems[3], K_OPEN), 1)
        self.assertEqual(marks_count(gems[3], K_TAP), 1)
        self.assertEqual(marks_count(gems[2], K_OPEN), 1)
        self.assertEqual(marks_count(gems[2], K_TAP), 0)
        self.assertEqual(marks_count(gems[0], K_OPEN), 0)

    def test_offset_and_threshold(self):
        self.assertEqual(self.conv.offset_seconds, -2.0)
        self.assertEqual(self.conv.hopo_threshold, s(65))

    def test_tap_on_every_difficulty_uses_note_104(self):
        conv = ch.convert_chart(make_chart({"ExpertSingle": ["768 = N 1 0", "768 = N 6 0"],
                                            "HardSingle": ["768 = N 1 0", "768 = N 6 0"]}))
        g = conv.midi.track("PART GUITAR")
        self.assertTrue(covered(g, s(768), 104))
        self.assertFalse(any(e.is_sysex for e in g.events))
        fixed = fix_midi(conv.midi, min_lead_in_ms=0)
        gems = game_gems(fixed.data, "PART GUITAR")
        self.assertEqual([marks_count(gems[d], K_TAP) for d in (2, 3)], [1, 1])

    def test_hopo_frequency_rescaled(self):
        conv = ch.convert_chart(make_chart({"ExpertSingle": ["768 = N 0 0", "868 = N 1 0", "969 = N 2 0"]}),
                                {"hopo_frequency": "100"})
        g = conv.midi.track("PART GUITAR")
        self.assertEqual(conv.hopo_threshold, 250)
        self.assertEqual(notes_at(g, s(868)), {97})          # both rules: HOPO, no marker
        self.assertEqual(notes_at(g, s(969)), {98})          # both rules: strum (101 > 100)

    def test_rock_band_rule_disagreeing_gets_a_marker(self):
        # Easy's open is a green gem: Clone Hero's open-after-green HOPO is a
        # green-after-green strum in Rock Band, so it is forced
        conv = ch.convert_chart(make_chart({"EasySingle": ["768 = N 0 0", "800 = N 7 0"]}))
        g = conv.midi.track("PART GUITAR")
        self.assertEqual(notes_at(g, s(800)), {60, 65})
        self.assertEqual(conv.stats["PART GUITAR"]["force_hopo"], 1)


class DrumsTest(unittest.TestCase):
    def test_pro_drums_cymbals_become_tom_markers(self):
        conv = ch.convert_chart(make_chart({"ExpertDrums": [
            "768 = N 0 0", "768 = N 2 0", "768 = N 66 0",     # kick + yellow cymbal
            "864 = N 1 0",                                     # red
            "960 = N 3 0",                                     # blue tom
            "1056 = N 4 0", "1056 = N 68 0",                   # green cymbal
            "1152 = N 4 0",                                    # green tom
            "1248 = N 32 0", "1248 = N 2 0",                   # 2x kick + yellow tom
            "768 = S 64 480", "768 = S 2 192", "1300 = S 65 100",
            "0 = E mix_3_drums2d",
        ]}))
        self.assertEqual(conv.drum_kind, "pro")
        d = conv.midi.track("PART DRUMS")
        self.assertEqual(notes_at(d, s(768)) & set(range(90, 101)), {96, 98})
        self.assertFalse(covered(d, s(768), 110))
        self.assertEqual(notes_at(d, s(864)) & set(range(90, 101)), {97})
        self.assertTrue(covered(d, s(960), 111))
        self.assertFalse(covered(d, s(1056), 112))
        self.assertTrue(covered(d, s(1152), 112))
        self.assertEqual(notes_at(d, s(1248)) & set(range(90, 101)), {95, 98})
        self.assertTrue(covered(d, s(1248), 110))
        for pitch in range(120, 125):
            self.assertTrue(covered(d, s(768 + 480), pitch))   # the fill's last tick is in it
        self.assertTrue(covered(d, s(768), 116))
        self.assertTrue(covered(d, s(1300), 126))
        self.assertIn((0, "[mix 3 drums2d]"), d.texts())
        fixed = fix_midi(conv.midi, min_lead_in_ms=0)
        self.assertEqual(check_midi(fixed.data), [])
        self.assertIn((0, "[mix 3 drums0d]"), m.parse(fixed.data).track("PART DRUMS").texts())

    def test_plain_four_lane_is_all_toms(self):
        conv = ch.convert_chart(make_chart({"ExpertDrums": ["768 = N 2 0", "864 = N 3 0", "960 = N 4 0"]}))
        self.assertEqual(conv.drum_kind, "4lane")
        d = conv.midi.track("PART DRUMS")
        self.assertTrue(covered(d, s(768), 110) and covered(d, s(864), 111) and covered(d, s(960), 112))

    def test_five_lane_folds(self):
        conv = ch.convert_chart(make_chart({"ExpertDrums": [
            "768 = N 2 0", "864 = N 3 0", "960 = N 4 0", "1056 = N 5 0", "1152 = N 4 0", "1152 = N 5 0",
        ]}))
        self.assertEqual(conv.drum_kind, "5lane")
        d = conv.midi.track("PART DRUMS")
        self.assertFalse(covered(d, s(768), 110))                 # yellow cymbal
        self.assertTrue(covered(d, s(864), 111))                  # blue tom
        self.assertEqual(notes_at(d, s(960)) & {99, 100}, {100})
        self.assertFalse(covered(d, s(960), 112))                 # orange -> green cymbal
        self.assertTrue(covered(d, s(1056), 112))                 # green -> green tom
        self.assertEqual(notes_at(d, s(1152)) & {99, 100}, {99, 100})
        self.assertFalse(covered(d, s(1152), 112))
        self.assertTrue(covered(d, s(1152), 111))                 # O+G: blue tom


class TracksAndEventsTest(unittest.TestCase):
    def test_parts_skipped_and_fallbacks(self):
        conv = ch.convert_chart(make_chart({
            "ExpertSingle": ["768 = N 0 0"], "ExpertDoubleRhythm": ["768 = N 0 0"],
            "ExpertDoubleGuitar": ["768 = N 0 0"], "ExpertGHLGuitar": ["768 = N 0 0"],
            "ExpertSingleBass": ["768 = N 1 0"], "ExpertKeyboard": ["768 = N 2 0", "800 = N 7 0", "830 = N 1 0",
                                                                   "830 = N 5 0"],
        }))
        names = [t.name for t in conv.midi.tracks]
        self.assertEqual(names, [None, "PART GUITAR", "PART BASS", "PART KEYS", "EVENTS"])
        self.assertEqual(set(conv.skipped_sections), {"ExpertDoubleRhythm", "ExpertDoubleGuitar", "ExpertGHLGuitar"})
        keys = conv.midi.track("PART KEYS")
        self.assertEqual(notes_at(keys, s(800)), {96})            # keys open -> green
        self.assertFalse(any(101 <= n.pitch <= 102 for n in keys.notes))   # no forcing on keys

    def test_tempo_signatures_events_and_lyrics(self):
        conv = ch.convert_chart(make_chart(
            {"ExpertSingle": ["768 = N 0 0", "3000 = N 1 0"]},
            sync=["0 = TS 4", "0 = B 120000", "768 = B 60000", "1536 = TS 7 3", "1600 = A 123"],
            events=['768 = E "section Verse 1"', '960 = E "lyric Hel-"', '980 = E "phrase_start"',
                    '1536 = E "prc_chorus"', '4000 = E "end"']))
        tempo = conv.midi.tracks[0]
        self.assertEqual(m.tempo_changes(tempo), [(0, 500_000), (s(768), 1_000_000)])
        self.assertEqual(m.time_signatures(tempo), [(0, 4, 2), (s(1536), 7, 3)])
        texts = conv.midi.track("EVENTS").texts()
        self.assertIn((s(768), "[section Verse 1]"), texts)
        self.assertIn((s(1536), "[prc_chorus]"), texts)
        self.assertIn((s(4000), "[end]"), texts)
        self.assertEqual([t for t, _ in conv.lyrics], [s(960), s(980)])
        fixed = fix_midi(conv.midi, min_lead_in_ms=0)
        self.assertEqual(check_midi(fixed.data), [])
        texts = m.parse(fixed.data).track("EVENTS").texts()
        self.assertIn((s(768), "[prc_verse_1]"), texts)
        tempo_map = m.TempoMap.from_track(480, m.parse(fixed.data).tracks[0])
        # 768 ticks at 120 BPM (2 s), then 60 BPM: 3000 is 2 + (3000-768)/192 s
        start = min(n.start for n in m.parse(fixed.data).track("PART GUITAR").notes if n.pitch == 97)
        self.assertAlmostEqual(tempo_map.ms(start), 2000 + (3000 - 768) / 192 * 1000, delta=1)

    def test_resolution_480_and_text_encodings(self):
        data = make_chart({"ExpertSingle": ["960 = N 0 0"]}, resolution=480, song={"Name": "Café"})
        conv = ch.convert_chart(data.decode("utf-8-sig").encode("cp1252"))
        self.assertEqual(conv.resolution, 480)
        self.assertEqual(conv.metadata["name"], "Café")
        self.assertEqual([n.start for n in conv.midi.track("PART GUITAR").notes], [960])


class BrokenTicksTest(unittest.TestCase):
    def test_ticks_past_ten_digits_are_skipped(self):
        chart = ch.parse_chart(make_chart({"ExpertSingle": ["768 = N 0 0", "123456789012345 = N 1 0"]}))
        self.assertEqual([t for t, _, _ in chart.sections["ExpertSingle"]], [768])

    def test_a_chart_of_days_is_refused_with_a_reason(self):
        data = make_chart({"ExpertSingle": ["768 = N 0 0", "9999999999 = N 1 0"]})
        with self.assertRaises(ValueError) as ctx:
            clonehero.prepare_chart("notes.chart", data, {})
        self.assertIn("hours", str(ctx.exception))

    def test_tempo_changes_at_odd_ticks_keep_their_times(self):
        sync = ["0 = TS 4", "0 = B 120000"] + [f"{1 + 97 * i} = B {120000 if i % 2 else 187500}" for i in range(1, 301)]
        last = 1 + 97 * 301
        conv = ch.convert_chart(make_chart({"ExpertSingle": [f"{last} = N 0 0"]}, sync=sync))
        tm = m.TempoMap.from_track(480, conv.midi.tracks[0])
        exact = m.TempoMap(192, [(0, 500_000)] + [(1 + 97 * i, 500_000 if i % 2 else 320_000) for i in range(1, 301)])
        note = conv.midi.track("PART GUITAR").notes[0]
        self.assertAlmostEqual(tm.ms(note.start), exact.ms(last), delta=0.5)


class PrepareTest(unittest.TestCase):
    def test_prepare_chart_end_to_end(self):
        data = make_chart({"ExpertSingle": GUITAR, "ExpertDoubleBass": ["1536 = N 0 0"]}, offset=-2,
                          song={"Name": "From Chart", "Artist": "Band", "Year": ", 2001"})
        p = clonehero.prepare_chart("notes.chart", data, {"name": "", "diff_guitar": "5"})
        self.assertEqual(p.metadata["name"], "From Chart")
        self.assertEqual(p.metadata["year"], "2001")
        self.assertEqual(p.delay_ms, -2000.0)
        self.assertEqual(p.audio_shift_ms, p.lead_in_ms + 2000.0)
        self.assertEqual(p.parts, {"guitar": True, "bass": True, "drum": False, "keys": False, "vocals": False})
        self.assertEqual(p.hopo_threshold, s(65))
        self.assertTrue(p.shortname.startswith("ch_") and len(p.shortname) == 15)
        self.assertEqual(check_midi(p.midi), [])
        again = clonehero.prepare_chart("notes.chart", data, {"name": "", "diff_guitar": "5"})
        self.assertEqual((again.midi, again.shortname, again.song_id), (p.midi, p.shortname, p.song_id))

    def test_find_chart(self):
        self.assertEqual(clonehero.find_chart(["song.ini", "Notes.chart", "notes.mid"]), "notes.mid")
        self.assertEqual(clonehero.find_chart(["Song [N].chart", "Song [Y].chart"]), "Song [Y].chart")
        self.assertIsNone(clonehero.find_chart(["song.ini", "song.ogg"]))

    def test_unplayable_chart_is_a_value_error(self):
        with self.assertRaises(ValueError):
            clonehero.prepare_chart("notes.chart", make_chart({"ExpertDoubleRhythm": ["768 = N 0 0"]}), {})
        with self.assertRaises(ValueError):
            clonehero.prepare_chart("notes.mid", b"MThd\x00\x00", {})


if __name__ == "__main__":
    unittest.main()
