"""The fretting hand's positions (fret_anim), alone and through fix_midi."""
from pathlib import Path
import sys
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.clonehero import fret_anim
from content_import.clonehero import midi as m
from content_import.clonehero.midi_check import check_midi
from content_import.clonehero.midi_fix import fix_midi

GREEN, RED, YELLOW, BLUE, ORANGE = range(96, 101)


def positions(gems, solos=(), own=(), name="PART GUITAR"):
    """[(start, end, pitch)] of the hand for [(tick, pitch, ...)] at 480 ticks a beat, 120 BPM."""
    track = m.Track(name=name)
    for tick, *pitches in gems:
        for pitch in pitches:
            track.add_note(tick, tick + 200, pitch)
    for start, end in solos:
        track.add_note(start, end, fret_anim.SOLO)
    for start, end, pitch in own:
        track.add_note(start, end, pitch)
    tempo_track = m.Track(events=[m.tempo_event(0, 500_000)])
    fret_anim.generate(track, m.TempoMap.from_track(480, tempo_track), 480)
    return sorted((n.start, n.end, n.pitch) for n in track.notes if n.pitch in fret_anim.POSITIONS)


class FretAnimTest(unittest.TestCase):
    def test_a_chord_keeps_its_place(self):
        got = positions([(0, GREEN, RED), (480, GREEN, RED), (960, BLUE, ORANGE), (1920, GREEN, RED)])
        self.assertEqual([(a, b) for a, b, _ in got], [(0, 680), (960, 1160), (1920, 2120)])
        self.assertEqual(got[0][2], got[2][2])
        self.assertLess(got[0][2], got[1][2])

    def test_a_phrase_of_single_notes_is_played_from_one_place(self):
        riff = [(t, p) for t, p in zip(range(0, 1920, 240), [GREEN, RED, YELLOW, RED] * 2)]
        self.assertEqual(len(positions(riff)), 1)
        # over and over, the hand never moves
        self.assertEqual(len(positions(riff + [(t + 1920, p) for t, p in riff])), 1)

    def test_solos_are_higher(self):
        got = positions([(0, YELLOW), (1920, YELLOW)], solos=[(1900, 2400)])
        self.assertEqual([p for _, _, p in got], [48, 48 + fret_anim.SOLO_FRETS])

    def test_no_place_is_left_too_soon(self):
        got = positions([(t, *((GREEN, RED) if i % 2 else (BLUE, ORANGE))) for i, t in enumerate(range(0, 1920, 60))])
        self.assertTrue(all(b[0] - a[0] >= 192 for a, b in zip(got, got[1:])))  # 200 ms

    def test_never_overlapping_nor_the_easy_open(self):
        got = positions([(t, p) for t, p in zip(range(0, 9600, 480), [GREEN, ORANGE, RED, BLUE] * 5)],
                        solos=[(0, 9600)])
        self.assertTrue(all(a[1] <= b[0] for a, b in zip(got, got[1:])))
        self.assertTrue(all(40 <= p < 59 for _, _, p in got))

    def test_own_positions_kept(self):
        self.assertEqual(positions([(0, GREEN), (480, ORANGE)], own=[(0, 480, 50)]), [(0, 480, 50)])

    def test_through_fix_midi(self):
        tracks = [m.Track(events=[m.tempo_event(0, 500_000)])]
        for name in ("PART GUITAR", "PART BASS", "PART KEYS"):
            track = m.Track(name=name)
            for i in range(32):
                track.add_note(i * 192, i * 192 + 90, GREEN if i % 16 < 8 else ORANGE)
            tracks.append(track)
        fixed = fix_midi(m.serialize(m.Midi(192, tracks)))
        self.assertEqual(check_midi(fixed.data), [])
        midi = m.parse(fixed.data)
        for name, moves in (("PART GUITAR", 4), ("PART BASS", 4), ("PART KEYS", 0)):
            track = midi.track(name)
            hand = [n for n in track.notes if n.pitch in fret_anim.POSITIONS]
            self.assertEqual(len(hand), moves, name)
            self.assertLessEqual({n.start for n in hand}, {n.start for n in track.notes if n.pitch >= 96})


if __name__ == "__main__":
    unittest.main()
