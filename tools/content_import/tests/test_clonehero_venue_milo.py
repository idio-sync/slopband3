"""The venue compiled into the song milo (venue_milo), through fix_midi."""
from pathlib import Path
import random
import struct
import sys
import unittest
from unittest import mock

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.clonehero import midi as m
from content_import.clonehero import venue_milo as VM
from content_import.clonehero.midi_check import check_midi
from content_import.clonehero.midi_fix import fix_midi
from content_import.rb12.miloinfo import decompress
from content_import.tests.test_clonehero_venue_gen import BAR, Q, _part, chart, song_tracks

NAME = "ch_0123456789ab"
REPO = Path(__file__).resolve().parents[3]
MAIN_HDR = REPO / "assets" / "gen" / "main_xbox.hdr"


def milo_fixed(tracks=None, **kw):
    return fix_midi(chart(tracks if tracks is not None else song_tracks()), min_lead_in_ms=0,
                    song_milo_name=NAME, **kw)


def runs(keys):
    return [v for _, v in keys]


class SongMiloTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fixed = milo_fixed()
        cls.keys = VM.read_milo_keys(cls.fixed.milo)

    def test_the_milo_holds_the_venue_and_the_midi_none(self):
        self.assertIsNotNone(self.fixed.milo)
        md = m.parse(self.fixed.data)
        self.assertIsNone(md.track("VENUE"))
        self.assertEqual(check_midi(self.fixed.data), [])
        self.assertTrue(any(n.startswith("song milo: the VENUE compiled") for n in self.fixed.notes))
        # moods and crowd events stay in the MIDI: the game's parsers key them again
        events = [x for _, x in md.track("EVENTS").texts()]
        self.assertTrue(any(x.startswith("[crowd_") for x in events))
        self.assertTrue(any(x in ("[play]", "[intense]", "[mellow]") for _, x in md.track("PART GUITAR").texts()))

    def test_the_disc_layout(self):
        milo = self.fixed.milo
        magic, start, nblocks, _ = struct.unpack_from("<IIII", milo, 0)
        self.assertEqual((magic, start), (VM.MAGIC_UNCOMPRESSED, VM.HEADER_SIZE))
        _, data = decompress(milo)
        self.assertEqual(struct.unpack_from(">I", data, 0)[0], 28)
        self.assertIn(VM._sym("ObjectDir") + VM._sym(NAME), data[:64])
        self.assertIn(VM._sym("PropAnim") + VM._sym("song.anim"), data[:128])
        self.assertIn(VM._sym(VM.DIRECTOR_SUBDIR), data)  # BandDirector is found through it
        self.assertEqual(set(self.keys), set(VM.PROPS))
        self.assertTrue(data.endswith(VM.MARKER))

    def test_round_trip(self):
        """What compile_keys made is what the disc reader reads back."""
        keys = VM.compile_keys(*self._model(), rng=random.Random(1), stats=self._stats())
        milo = VM.write_milo(NAME, keys, 1000.0)
        back = VM.read_milo_keys(milo)
        self.assertEqual(set(back), set(keys))
        for prop, ks in keys.items():
            self.assertEqual(runs(back[prop]), runs(ks), prop)
            for (fa, _), (fb, _) in zip(back[prop], ks):
                self.assertAlmostEqual(fa, fb, places=2)

    def _model(self):
        md = m.parse(self.fixed.data)
        tracks = {t.name: t for t in md.tracks[1:] if t.name}
        venue = _part("VENUE", notes=[(8 * BAR, 10 * BAR, 39)],
                      texts=[(0, "[coop_all_far]"), (4 * BAR, "[coop_g_near]"), (6 * BAR, "[directed_crowd]"),
                             (8 * BAR, "[coop_d_near]"), (BAR, "[lighting (verse)]"), (6 * BAR, "[lighting (chorus)]"),
                             (5 * BAR, "[next]"), (2 * BAR, "[film_16mm.pp]"), (7 * BAR, "[bonusfx]"),
                             (3 * BAR, "[FogOn]"), (5 * BAR, "[FogOff]")])
        tracks["VENUE"] = venue
        return tracks, md.tracks[0], 40 * BAR

    @staticmethod
    def _stats():
        from content_import.clonehero.venue_gen import load_stats
        return load_stats()

    def test_a_charts_own_venue_is_compiled(self):
        tracks, tempo, end = self._model()
        keys = VM.compile_keys(tracks, tempo, end, rng=random.Random(1), stats=self._stats())
        self.assertEqual(runs(keys["shot_bg"]), ["coop_all_far", "coop_g_near", "directed_crowd", "coop_d_near"])
        self.assertEqual(keys["shot_bg"][0][0], 0.0)
        self.assertEqual(runs(keys["lightpreset"])[0], "verse")
        self.assertEqual(keys["lightpreset"][0][0], 0.0)  # the first preset from the start
        self.assertEqual(runs(keys["lightpreset"])[-1], "chorus")
        self.assertEqual(runs(keys["postproc"]), ["ProFilm_a.pp", "film_16mm.pp"])
        self.assertEqual(runs(keys["world_event"]), ["none", "bonusfx"])
        self.assertEqual(runs(keys["stagekit_fog"]), ["on", "off"])
        self.assertEqual(runs(keys["spot_guitar"]), ["off", "on", "off"])
        self.assertEqual(runs(keys["lightpreset_keyframe"]), ["next"])
        # 120 BPM: a bar is 2 s, 60 frames
        self.assertAlmostEqual(keys["shot_bg"][1][0], 4 * 60.0, places=3)
        self.assertAlmostEqual(keys["stagekit_fog"][0][0], 3 * 60.0, places=3)

    def test_through_fix_midi_a_charts_own_venue_goes_into_the_milo(self):
        venue = _part("VENUE", texts=[(0, "[coop_all_far]"), (4 * BAR, "[coop_v_closeup]"),
                                      (BAR, "[lighting (manual_warm)]")])
        f = milo_fixed(song_tracks(extra=[venue]))
        self.assertIsNotNone(f.milo)
        keys = VM.read_milo_keys(f.milo)
        self.assertEqual(runs(keys["shot_bg"]), ["coop_all_far", "coop_v_closeup"])
        self.assertEqual(runs(keys["lightpreset"]), ["manual_warm"])
        self.assertIsNone(m.parse(f.data).track("VENUE"))

    def test_directed_cuts_get_a_coop_shot_after(self):
        shots = self.keys["shot_bg"]
        for i, (f, v) in enumerate(shots[:-1]):
            if v.startswith("directed_"):
                nf, nv = shots[i + 1]
                self.assertTrue(nv.startswith("coop_"), (v, nv))
                if nf - f < 5:
                    self.assertAlmostEqual(nf - f, VM.DIRECTED_PAD_FRAMES, places=3)
        self.assertTrue(any(v.startswith("directed_") for v in runs(shots)))

    def test_the_other_lineups(self):
        for prop, missing in (("shot_bk", "g"), ("shot_gk", "b")):
            names = runs(self.keys[prop])
            self.assertTrue(names)
            self.assertEqual(self.keys[prop][0], (0.0, self.keys[prop][0][1]))
            for name in names:
                self.assertNotIn(missing, VM.shot_needs(name), (prop, name))
        frames_bg = {round(f, 3) for f, _ in self.keys["shot_bg"]}
        for prop in VM.LINEUPS:
            self.assertTrue({round(f, 3) for f, _ in self.keys[prop]} <= frames_bg, prop)

    def test_blends_are_hold_and_change_pairs(self):
        """A value keyed twice running is a blend's hold: a different value comes next."""
        for prop in ("lightpreset",):
            vals = runs(self.keys[prop])
            for i in range(len(vals) - 2):
                if vals[i] == vals[i + 1]:
                    self.assertNotEqual(vals[i + 1], vals[i + 2], (prop, i))
            frames = [f for f, _ in self.keys[prop]]
            self.assertEqual(frames, sorted(frames))

    def test_shot_needs(self):
        self.assertEqual(VM.shot_needs("coop_bv_near"), "bv")
        self.assertEqual(VM.shot_needs("coop_all_far"), "")
        self.assertEqual(VM.shot_needs("directed_duo_kv"), "kv")
        self.assertEqual(VM.shot_needs("directed_duo_guitar"), "g")
        self.assertEqual(VM.shot_needs("directed_keys_cam"), "k")
        self.assertEqual(VM.shot_needs("directed_crowd_g"), "g")
        self.assertEqual(VM.shot_needs("directed_crowd"), "")
        self.assertEqual(VM.shot_needs("directed_all_cam"), "")

    def test_deterministic(self):
        self.assertEqual(milo_fixed().milo, self.fixed.milo)

    def test_no_name_no_milo(self):
        f = fix_midi(chart(song_tracks()), min_lead_in_ms=0)
        self.assertIsNone(f.milo)
        self.assertIsNotNone(m.parse(f.data).track("VENUE"))

    def test_no_venue_no_milo(self):
        f = milo_fixed(generate_venue=False)
        self.assertIsNone(f.milo)
        self.assertIsNone(m.parse(f.data).track("VENUE"))

    def test_a_milo_that_cant_be_built_leaves_the_venue_in_the_midi(self):
        with mock.patch.object(VM, "build", side_effect=RuntimeError("boom")):
            f = milo_fixed()
        self.assertIsNone(f.milo)
        self.assertIsNotNone(m.parse(f.data).track("VENUE"))
        self.assertTrue(any("song milo: not built" in n and "boom" in n for n in f.notes))
        self.assertEqual(check_midi(f.data), [])

    @unittest.skipUnless(MAIN_HDR.is_file(), "needs the game's main ark (assets/gen)")
    def test_same_structure_as_a_disc_song(self):
        """A disc song's milo and ours, read with the same reader: the same key lists, each
        with the same key type, target, property path and interpolation handler."""
        from content_import.clonehero.venue_measure import _Reader, disc_songs
        from content_import.sources.ark import DirArk
        ark = DirArk(MAIN_HDR.parents[1], MAIN_HDR)
        name = disc_songs(ark)[0]
        _, disc = decompress(ark.read(f"songs/{name}/gen/{name}.milo_xbox"))
        _, ours = decompress(self.fixed.milo)

        def headers(data):
            out = {}
            p = data.find(b"\x00\x00\x00\x0cBandDirector") - 12
            count = struct.unpack_from(">I", data, p)[0]
            r = _Reader(data, p + 4)
            for _ in range(count):
                kind, kind2, target = r.u32(), r.u32(), r.s()
                path = (r.u8(), r.u16(), r.u32(), r.u32())
                prop = r.s()
                interp, handler, x = r.u32(), r.s(), r.u32()
                r.u8()
                for _k in range(r.u32()):
                    if kind == VM.KEY_OBJECT:
                        r.s()
                    r.s()
                    r.f32()
                out[prop] = (kind, kind2, target, path, interp, handler, x)
            return count, out

        n_disc, h_disc = headers(disc)
        n_ours, h_ours = headers(ours)
        self.assertEqual(n_ours, n_disc)
        self.assertEqual(h_ours, h_disc)
        # the dir names the same director subdir
        self.assertIn(VM._sym(VM.DIRECTOR_SUBDIR), disc[:4096])
        self.assertEqual(struct.unpack_from(">I", disc, 0)[0], struct.unpack_from(">I", ours, 0)[0])


if __name__ == "__main__":
    unittest.main()
