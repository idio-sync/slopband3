"""The drummer's animation notes (drum_anim), alone and through fix_midi."""
from pathlib import Path
import sys
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.clonehero import drum_anim
from content_import.clonehero import midi as m
from content_import.clonehero.midi_check import check_midi
from content_import.clonehero.midi_fix import fix_midi

KICK, RED, YELLOW, BLUE, GREEN = range(96, 101)
TOM_Y, TOM_B, TOM_G = 110, 111, 112


def animate(hits, toms=(), texts=(), own=(), bpm=120):
    """{tick: sorted animation notes} for [(tick, pitch)] at 480 ticks a beat."""
    drums = m.Track(name="PART DRUMS")
    for tick, pitch in list(hits) + list(own):
        drums.add_note(tick, tick + 30, pitch)
    for start, end, pitch in toms:
        drums.add_note(start, end, pitch)
    for tick, text in texts:
        drums.add_text(tick, text)
    tempo_track = m.Track(events=[m.tempo_event(0, round(60_000_000 / bpm))])
    drum_anim.generate(drums, m.TempoMap.from_track(480, tempo_track), list(range(0, 480 * 32, 480)), 480)
    out = {}
    for n in drums.notes:
        if n.pitch in drum_anim.ANIM_NOTES:
            out.setdefault(n.start, []).append(n.pitch)
    return {t: sorted(ps) for t, ps in out.items()}


class DrumAnimTest(unittest.TestCase):
    def test_rock_beat(self):
        hits = [(t, YELLOW) for t in range(0, 1920, 240)] + [(0, KICK), (960, KICK), (480, RED), (1440, RED)]
        got = animate(hits)
        self.assertEqual(got[0], [24, 31])      # kick, right hand on the hi-hat
        self.assertEqual(got[240], [31])
        self.assertEqual(got[480], [26, 31])    # snare with the left
        self.assertFalse(any(25 in ps for ps in got.values()))  # the foot holds the hi-hat shut

    def test_ride_beat_closes_the_hihat_on_the_beat(self):
        got = animate([(t, BLUE) for t in range(480, 2400, 240)])
        self.assertEqual(got[960], [25, 42] if 25 in got[960] else [42])
        self.assertIn(25, got[720])             # opens half a beat before beat 960

    def test_fast_hits_change_hands(self):
        self.assertEqual([p for t, p in sorted(animate([(t, RED) for t in range(0, 480, 120)]).items())],
                         [[26], [27], [26], [27]])
        # the same sixteenths, slow enough for one hand
        self.assertEqual([p for t, p in sorted(animate([(t, RED) for t in range(0, 480, 120)], bpm=60).items())],
                         [[26]] * 4)

    def test_toms_and_pairs(self):
        toms = [(480, 2000, TOM_Y), (480, 2000, TOM_B), (480, 2000, TOM_G)]
        got = animate([(0, YELLOW), (0, GREEN), (480, YELLOW), (480, GREEN), (960, BLUE), (1440, GREEN),
                       (2400, RED), (2400, BLUE)], toms)
        hands = {t: [p for p in ps if p > 25] for t, ps in got.items()}
        self.assertEqual(hands[0], [34, 38])    # both crashes
        self.assertEqual(hands[480], [46, 51])
        self.assertEqual(hands[960], [49])
        self.assertEqual(hands[1440], [51])
        self.assertEqual(hands[2400], [26, 42])

    def test_disco_flip(self):
        texts = [(0, "[mix 3 drums0d]"), (960, "[mix 3 drums0]")]
        got = animate([(0, RED), (480, YELLOW), (960, RED), (1440, YELLOW)], texts=texts)
        self.assertEqual([got[t] for t in (0, 480, 960, 1440)], [[31], [26], [26], [31]])

    def test_unmarked_cymbals_are_told_from_fills(self):
        beat = [(t, YELLOW) for t in range(0, 1920, 240)] + [(0, KICK), (480, RED), (960, KICK), (1440, RED)]
        fill = [(3840, YELLOW), (3960, YELLOW), (4080, BLUE), (4200, GREEN)]
        toms = [(0, 4300, p) for p in (TOM_Y, TOM_B, TOM_G)]  # every hit marked, as 4-lane drums are
        got = animate(beat + fill, toms)
        self.assertEqual(got[240], [31])
        self.assertTrue(set(got[3840]) <= {46, 47, 25})
        self.assertTrue(set(got[4200]) <= {50, 51})

    def test_own_notes_kept(self):
        self.assertEqual(animate([(0, RED), (480, RED)], own=[(0, 27)]), {0: [27]})
        # a stray kick note alone animates no hands
        self.assertEqual(animate([(0, RED)], own=[(0, 24)]), {0: [26]})

    def test_through_fix_midi(self):
        for tpq in (192, 480):
            drums = m.Track(name="PART DRUMS")
            for i in range(32):
                drums.add_note(i * tpq // 2, i * tpq // 2 + 10, YELLOW)
                drums.add_note(i * tpq // 2, i * tpq // 2 + 10, RED if i % 4 == 2 else KICK)
            source = m.serialize(m.Midi(tpq, [m.Track(events=[m.tempo_event(0, 500_000)]), drums]))
            fixed = fix_midi(source, {"pro_drums": "True"})
            self.assertEqual(check_midi(fixed.data), [])
            track = m.parse(fixed.data).track("PART DRUMS")
            gems = {n.start for n in track.notes if n.pitch == YELLOW}
            self.assertEqual({n.start for n in track.notes if n.pitch == 31}, gems)  # moved with the lead-in
            self.assertTrue(any(s.startswith("drummer animation: generated") for s in fixed.notes))


if __name__ == "__main__":
    unittest.main()
