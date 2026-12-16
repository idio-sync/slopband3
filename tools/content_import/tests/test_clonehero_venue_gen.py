"""Generated venues, performer and crowd moods (venue_gen), through fix_midi."""
from pathlib import Path
import random
import re
import sys
import unittest
from unittest import mock

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.clonehero import midi as m
from content_import.clonehero import venue_gen as G
from content_import.clonehero import venue_names as V
from content_import.clonehero.midi_check import check_midi
from content_import.clonehero.midi_fix import fix_midi
from content_import.clonehero.venue_compare import venue_keys
from content_import.clonehero.venue_measure import Song as MeasuredSong

Q = 480
BAR = 4 * Q
SECTIONS = ["Intro 1", "Verse 1", "Chorus 1", "Verse 2", "Chorus 2", "Bridge 1", "Solo 1",
            "Chorus 3", "Outro 1"]
SECTION_BARS = 8
SONG_BARS = 1 + SECTION_BARS * len(SECTIONS)
# A converted song is version 30 (clonehero/dta.py), and Rock Band 3 Deluxe reads a version-30
# custom's VENUE in the RB3 authoring forms (midi_parsers.dtb's *_rbn3 parsers): camera,
# post-procs and keyframes as text events. Only the spotlights are notes.
ALLOWED_NOTES = set(V.SPOTLIGHT_NOTES.values())
POSTPROC_NAMES = set(V.RBN3_POSTPROCS)


def _tempo(us=500_000):
    t = m.Track()
    t.events.append(m.tempo_event(0, us))
    t.events.append(m.time_signature_event(0, 4, 2))
    return t


def _part(name, notes=(), texts=()):
    tr = m.Track(name=name)
    for s, e, p in notes:
        tr.notes.append(m.Note(s, e, p))
    for t, x in texts:
        tr.add_text(t, x)
    return tr


def song_tracks(sections=True, guitar_rest=(), vocal_bars=None, extra=()):
    """A 4/4 song at 120 BPM: guitar, bass and drums on every beat after the first bar
    (guitar resting over the bars in `guitar_rest`), vocals over `vocal_bars`, Clone Hero
    sections every 8 bars, overdrive on the choruses."""
    guitar, bass, drums, vocals = [], [], [], []
    vocal_bars = vocal_bars if vocal_bars is not None else set(range(9, 25)) | set(range(33, 49))
    for bar in range(1, SONG_BARS):
        for beat in range(4):
            t = bar * BAR + beat * Q
            if bar not in guitar_rest:
                guitar.append((t, t + Q // 2, 96 + beat % 3))
            bass.append((t, t + Q // 2, 96 + beat % 2))
            drums.append((t, t + Q // 4, 96 if beat % 2 == 0 else 97))
            if bar in vocal_bars:
                vocals.append((t, t + Q // 2, 60 + beat))
    od = [(1 + SECTION_BARS * i) * BAR for i, s in enumerate(SECTIONS) if s.startswith("Chorus")]
    guitar += [(t, t + 2 * BAR, 116) for t in od]
    events = [((1 + SECTION_BARS * i) * BAR, f"[section {s}]") for i, s in enumerate(SECTIONS)] \
        if sections else []
    vocal_tr = _part("PART VOCALS", vocals + [((b0 := min(vocal_bars)) * BAR, (b0 + 16) * BAR, 105)]
                     if vocal_bars else [])
    return [_part("PART GUITAR", guitar), _part("PART BASS", bass), _part("PART DRUMS", drums),
            vocal_tr, _part("EVENTS", texts=events)] + list(extra)


def chart(tracks):
    return m.serialize(m.Midi(Q, [_tempo()] + list(tracks)))


def fixed(tracks=None, **kw):
    return fix_midi(chart(tracks if tracks is not None else song_tracks()), min_lead_in_ms=0, **kw)


def texts(data, name):
    tr = m.parse(data).track(name)
    return [] if tr is None else tr.texts()


class FormatsTest(unittest.TestCase):
    def test_generated_venue_uses_the_rb3_forms(self):
        f = fixed()
        self.assertEqual(check_midi(f.data), [])
        self.assertTrue(any(n.startswith("VENUE: generated") for n in f.notes), f.notes)
        venue = m.parse(f.data).track("VENUE")
        self.assertIsNotNone(venue)
        pitches = {n.pitch for n in venue.notes}
        self.assertLessEqual(pitches, ALLOWED_NOTES)
        kinds = set()
        shots = []
        for t, x in venue.texts():
            if (mt := re.fullmatch(r"\[lighting \((\w+)\)\]", x)):
                self.assertIn(mt.group(1), V.LIGHTING_PRESETS)
                kinds.add("lighting")
            elif (mt := re.fullmatch(r"\[(coop_\w+)\]", x)):
                self.assertIn(mt.group(1), V.COOP_SHOTS)
                kinds.add("shot")
                shots.append(t)
            elif (mt := re.fullmatch(r"\[(directed_\w+)\]", x)):
                self.assertIn(mt.group(1), V.DIRECTED_SHOTS)
                kinds.add("directed")
                shots.append(t)
            elif x == "[next]":
                kinds.add("keyframe")
            elif (mt := re.fullmatch(r"\[(\S+\.pp)\]", x)):
                self.assertIn(mt.group(1), POSTPROC_NAMES)
                kinds.add("postproc")
            else:
                self.assertIn(x, ("[bonusfx]", "[FogOn]", "[FogOff]"))
        self.assertEqual(kinds, {"lighting", "shot", "directed", "keyframe", "postproc"})
        # one shot at a time, from the song's start, cut on the quarter-beat grid
        self.assertEqual(shots[0], 0)
        self.assertEqual(len(shots), len(set(shots)))
        self.assertTrue(all(t % (Q // 4) == 0 for t in shots))

    def test_no_legacy_camera_forms(self):
        """Deluxe's version-30 path ignores note 60 cuts, and takes any text with "directed_"
        in it for a shot, so `[do_directed_cut x]` would make a shot named do_directed_cut."""
        venue = m.parse(fixed().data).track("VENUE")
        self.assertFalse([n for n in venue.notes if n.pitch == V.CUT_NOTE])
        self.assertFalse([x for _, x in venue.texts() if "do_directed_cut" in x or "do_optional_cut" in x])

    def test_moods_and_crowd_forms(self):
        f = fixed()
        for name, part in (("PART GUITAR", "guitar"), ("PART BASS", "bass"), ("PART DRUMS", "drums"),
                           ("PART VOCALS", "vocals")):
            moods = [x for _, x in texts(f.data, name) if x.strip("[]") in V.PERFORMER_EVENTS_BY_PART[part]]
            self.assertTrue(moods, name)
            self.assertTrue(all(re.fullmatch(r"\[\w+\]", x) for x in moods))
        crowd = [x.strip("[]") for _, x in texts(f.data, "EVENTS") if x.startswith("[crowd_")]
        self.assertTrue(set(crowd) & set(V.CROWD_EVENTS))
        self.assertTrue(set(crowd) & set(V.CROWD_CLAP_EVENTS))
        self.assertLessEqual(set(crowd), set(V.CROWD_EVENTS) | set(V.CROWD_CLAP_EVENTS))

    def test_a_chart_without_sections_still_gets_a_venue(self):
        f = fixed(song_tracks(sections=False))
        self.assertEqual(check_midi(f.data), [])
        self.assertTrue(any("sections made every 8 bars" in n for n in f.notes), f.notes)

    def test_switched_off(self):
        f = fixed(generate_venue=False)
        self.assertIsNone(m.parse(f.data).track("VENUE"))
        self.assertFalse(any(x.startswith("[crowd_") for _, x in texts(f.data, "EVENTS")))


class GatingTest(unittest.TestCase):
    def test_an_authored_venue_is_kept_whole(self):
        venue = _part("VENUE", [(4 * BAR, 6 * BAR, 39)],
                      [(4 * BAR, "[coop_g_near]"), (5 * BAR, "[lighting (verse)]")])
        f = fixed(song_tracks(extra=[venue]))
        out = m.parse(f.data).track("VENUE")
        self.assertEqual([(n.start, n.end, n.pitch) for n in out.notes], [(4 * BAR, 6 * BAR, 39)])
        self.assertEqual(out.texts(), [(4 * BAR, "[coop_g_near]"), (5 * BAR, "[lighting (verse)]")])
        self.assertIn("VENUE: the chart's own kept", f.notes)

    def test_an_authored_rb3_form_venue_is_kept(self):
        for cue in ("[coop_all_far]", "[directed_crowd]", "[ProFilm_b.pp]", "[next]"):
            venue = _part("VENUE", texts=[(9 * BAR, cue)])
            f = fixed(song_tracks(extra=[venue]))
            self.assertEqual(texts(f.data, "VENUE"), [(9 * BAR, cue)], cue)

    def test_a_venue_with_one_text_cue_is_kept(self):
        venue = _part("VENUE", texts=[(9 * BAR, "[FogOn]")])
        f = fixed(song_tracks(extra=[venue]))
        self.assertEqual(texts(f.data, "VENUE"), [(9 * BAR, "[FogOn]")])

    def test_an_empty_venue_is_replaced(self):
        for venue in (_part("VENUE"), _part("VENUE", texts=[(BAR, "[not a cue]")])):
            f = fixed(song_tracks(extra=[venue]))
            self.assertTrue(any(n.startswith("VENUE: generated") for n in f.notes))
            self.assertTrue(any(x.startswith("[coop_") for _, x in texts(f.data, "VENUE")))

    def test_authored_moods_are_kept_per_part(self):
        tracks = song_tracks()
        tracks[0].add_text(BAR, "[play]")  # PART GUITAR
        f = fixed(tracks)
        guitar = [x for _, x in texts(f.data, "PART GUITAR")]
        self.assertEqual([x for x in guitar if x.strip("[]") in V.PERFORMER_EVENTS_BY_PART["guitar"]],
                         ["[play]"])
        bass = [x for _, x in texts(f.data, "PART BASS") if x.strip("[]") in V.PERFORMER_EVENTS]
        self.assertTrue(bass)
        self.assertTrue(any("kept on guitar" in n for n in f.notes), f.notes)

    def test_crowd_claps_alone_still_get_moods_and_keep_their_claps(self):
        tracks = song_tracks()
        tracks[4].add_text(BAR, "[crowd_clap]")  # EVENTS
        f = fixed(tracks)
        crowd = [x for _, x in texts(f.data, "EVENTS") if x.startswith("[crowd_")]
        self.assertEqual([x for x in crowd if x.strip("[]") in V.CROWD_CLAP_EVENTS], ["[crowd_clap]"])
        self.assertTrue(any(x.strip("[]") in V.CROWD_EVENTS for x in crowd))

    def test_crowd_moods_and_claps_are_kept(self):
        tracks = song_tracks()
        tracks[4].add_text(BAR, "[crowd_intense]")
        tracks[4].add_text(BAR, "[crowd_noclap]")
        f = fixed(tracks)
        crowd = [x for _, x in texts(f.data, "EVENTS") if x.startswith("[crowd_")]
        self.assertEqual(crowd, ["[crowd_intense]", "[crowd_noclap]"])
        self.assertIn("crowd: the chart's own kept", f.notes)


class DeterminismTest(unittest.TestCase):
    def test_same_chart_same_venue(self):
        a, b = fixed(), fixed()
        self.assertEqual(a.data, b.data)
        self.assertEqual(a.notes, b.notes)

    def test_another_chart_another_venue(self):
        a = m.parse(fixed().data).track("VENUE")
        b = m.parse(fixed(song_tracks(guitar_rest={30})).data).track("VENUE")
        self.assertNotEqual(a.texts(), b.texts())

    def test_seeding_doesnt_use_pythons_salted_hash(self):
        with mock.patch("builtins.hash", side_effect=AssertionError("hash() used")):
            fixed()


class HardRulesTest(unittest.TestCase):
    """The rules over many seeds of one song, from the venue as the game reads it."""

    @classmethod
    def setUpClass(cls):
        # guitar rests a whole section and half of another; vocals sing only in some bars
        cls.tracks = song_tracks(guitar_rest=set(range(9, 17)) | set(range(41, 45)),
                                 vocal_bars=set(range(9, 25)) | set(range(41, 49)))
        base = fix_midi(chart(cls.tracks), min_lead_in_ms=0, generate_venue=False)
        cls.parsed = m.parse(base.data)
        cls.tracks_by_name = {t.name: t for t in cls.parsed.tracks if t.name}
        cls.end_tick = next(t for t, x in cls.tracks_by_name["EVENTS"].texts() if x == "[end]")
        cls.stats = G.load_stats()
        cls.song = G.Song(cls.tracks_by_name, cls.parsed.tracks[0], cls.end_tick)
        cls.venues = []
        for seed in range(25):
            v = G.make_venue(cls.song, cls.stats, lambda what, s=seed: random.Random(f"{s}:{what}"))
            midi = m.Midi(Q, [cls.parsed.tracks[0]] + [t for t in cls.parsed.tracks[1:]]
                          + [G.venue_track(v, cls.end_tick)])
            cls.venues.append((v, m.serialize(midi)))

    def test_no_shot_favours_a_silent_part(self):
        for _, data in self.venues:
            song = MeasuredSong(data)
            keys = sorted((song.beat_of_frame(f), v) for f, v in venue_keys(data)["shot_bg"])
            for i, (b, v) in enumerate(keys):
                if v.startswith("directed_"):
                    continue
                e = keys[i + 1][0] if i + 1 < len(keys) else song.end
                playing = song.playing(b, e)
                for p in V.shot_parts(v) or ():
                    self.assertIn(p, playing, f"{v} at beat {b:.2f}-{e:.2f}")

    def test_every_shot_is_a_camera_category(self):
        """The game cuts to a shot of the written category: a name the venues don't have
        (say coop_dg_behind) leaves the camera where it was."""
        for _, data in self.venues:
            for _, v in venue_keys(data)["shot_bg"]:
                self.assertIn(v, V.COOP_SHOTS + V.DIRECTED_SHOTS)

    def test_directed_cuts_need_their_parts(self):
        for v, _ in self.venues:
            for sh in v.shots:
                if sh.directed:
                    playing = self.song.playing(sh.start, sh.end)
                    self.assertTrue(all(p in playing for p in G.DIRECTED_NEEDS[sh.directed]), sh)

    def test_cuts_never_closer_than_the_measured_minimum(self):
        cam, bands = self.stats["camera"], self.stats["tempo_bands_bpm"]
        for v, _ in self.venues:
            starts = [s.start for s in v.shots]
            for a, b in zip(starts, starts[1:]):
                self.assertGreaterEqual(b - a, G._min_shot(self.song, cam, bands, a) - 1e-6, (a, b))

    def test_strobes_and_blackouts_only_where_the_disc_used_them(self):
        sb = self.stats["lighting"]["strobe_and_blackout"]
        seen = 0
        for v, _ in self.venues:
            for t, p in v.presets:
                if p in sb:
                    seen += 1
                    self.assertGreater(sb[p]["by_section"].get(self.song.section_kind(t), 0), 0, (t, p))
        self.assertGreater(seen, 0)  # the rule was tried

    def test_first_preset_no_earlier_than_beat_5(self):
        for v, data in self.venues:
            self.assertGreaterEqual(v.presets[0][0], G.FIRST_PRESET_BEAT)
            first = min(t for t, x in m.parse(data).track("VENUE").texts() if x.startswith("[lighting"))
            self.assertGreaterEqual(first, 5 * Q)

    def test_effect_budgets(self):
        minutes = self.song.minutes() * len(self.venues)
        sb = self.stats["lighting"]["strobe_and_blackout"]
        for preset in V.STROBE_PRESETS + V.BLACKOUT_PRESETS:
            n = sum(1 for v, _ in self.venues for i, (_, p) in enumerate(v.presets) if p == preset)
            self.assertLessEqual(n / minutes, sb[preset]["per_minute"], preset)
        harsh = self.stats["postproc"]["harsh"]
        for effect in V.HARSH_POSTPROCS:
            n = sum(1 for v, _ in self.venues for _, _, e in v.postprocs if e == effect)
            self.assertLessEqual(n / minutes, harsh[effect]["per_minute"], effect)

    def test_every_venue_passes_midi_check(self):
        for _, data in self.venues:
            self.assertEqual(check_midi(data), [])


class ShotCategoryTest(unittest.TestCase):
    """venue_names.midi_shot_cat_shots: BandDirector::OnMidiShotCategory's choices."""

    def cats(self, *notes):
        flags = 0
        for n in notes:
            flags |= V.CAM_BITS[n - (61 if n < 70 else 66)]
        return {name for name, w in V.midi_shot_cat_shots(flags) if w > 0}

    def test_rules(self):
        self.assertEqual(self.cats(63), {"coop_g_near", "coop_g_behind", "coop_g_closeup_hand",
                                         "coop_g_closeup_head"})
        self.assertEqual(self.cats(64), {"coop_v_near", "coop_v_behind", "coop_v_closeup"})
        self.assertEqual(self.cats(63, 73), {"coop_g_near", "coop_g_behind"})
        self.assertEqual(self.cats(64, 72, 70), {"coop_v_closeup"})
        self.assertEqual(self.cats(61, 62), {"coop_bd_near"})            # a pair with drums: no behind
        self.assertEqual(self.cats(61, 62, 63), {"coop_bg_near", "coop_bg_behind"})  # drums dropped
        self.assertEqual(self.cats(61, 63, 64, 70), {"coop_front_near"})
        self.assertEqual(self.cats(61, 62, 63, 64), {"coop_all_far", "coop_all_behind"})
        self.assertEqual(self.cats(63, 71, 70), {"coop_all_far"})       # forced far is the band
        self.assertEqual(self.cats(61, 63, 72), {"coop_bg_near", "coop_bg_behind"})  # close-up needs one

    def test_every_choice_is_a_camera_category(self):
        for flags in range(1, 256):
            if not flags & 0xF:
                continue  # no focus: midi_shot_cat_pick draws one first
            for name, _ in V.midi_shot_cat_shots(flags):
                self.assertIn(name, V.COOP_SHOTS, flags)

    def test_no_focus_draws_one(self):
        rnd = random.Random(1)
        got = {V.midi_shot_cat_pick(V.CAM_NO_BEHIND, rnd) for _ in range(300)}
        self.assertTrue({"coop_b_near", "coop_d_near", "coop_g_near", "coop_v_near"} & got)
        self.assertLessEqual(got, set(V.COOP_SHOTS))


class Rb2VenueTest(unittest.TestCase):
    """A chart's own venue in the RB2 note forms, rewritten into RB3's text forms."""

    @classmethod
    def setUpClass(cls):
        held = 4 * Q
        notes = [
            (4 * BAR, 4 * BAR + 60, 60), (4 * BAR, 4 * BAR + held, 61), (4 * BAR, 4 * BAR + held, 62),
            (5 * BAR, 5 * BAR + 60, 60), (5 * BAR, 5 * BAR + held, 64), (5 * BAR, 5 * BAR + held, 72),
            (5 * BAR, 5 * BAR + held, 70),
            (6 * BAR, 6 * BAR + 60, 60), (6 * BAR, 7 * BAR, 61), (6 * BAR, 7 * BAR, 63),
            (6 * BAR, 7 * BAR, 64), (6 * BAR, 7 * BAR, 70),
            (8 * BAR, 8 * BAR + 60, 60),                     # no flag held: a random focus
            (9 * BAR, 9 * BAR + 60, 97),                     # a cut to contrast_a
            (12 * BAR, 13 * BAR, 104),                       # a blend to ProFilm_b over a bar
            (10 * BAR, 10 * BAR + 60, 48), (11 * BAR, 11 * BAR + 60, 49),
            (10 * BAR, 12 * BAR, 39),                        # a spotlight: kept
            (14 * BAR, 14 * BAR + 60, 60), (14 * BAR, 16 * BAR, 61), (14 * BAR, 16 * BAR, 62),
        ]
        texts = [(7 * BAR, "[do_directed_cut directed_guitar_cam]"), (9 * BAR, "[verse]"),
                 (12 * BAR, "[lighting (chorus)]"), (12 * BAR, "[bonusfx]")]
        cls.f = fixed(song_tracks(extra=[_part("VENUE", notes, texts)]))
        cls.venue = m.parse(cls.f.data).track("VENUE")
        cls.texts = cls.venue.texts()

    def at(self, tick):
        return [x for t, x in self.texts if t == tick]

    def test_cuts_become_shots_a_little_after_the_cut(self):
        off = Q // 8                                         # CAMERA_OFFSET, 0.125 beats
        self.assertEqual(self.at(4 * BAR + off), ["[coop_bd_near]"])
        self.assertEqual(self.at(5 * BAR + off), ["[coop_v_closeup]"])
        self.assertEqual(self.at(6 * BAR + off), ["[coop_front_near]"])
        self.assertEqual(len(self.at(8 * BAR + off)), 1)
        self.assertRegex(self.at(8 * BAR + off)[0], r"^\[coop_\w+\]$")
        self.assertEqual(self.at(14 * BAR + off), ["[coop_bd_near]"])

    def test_a_directed_cut_keeps_its_time_and_gets_a_variant_and_a_pad(self):
        self.assertIn(self.at(7 * BAR)[0], ("[directed_guitar_cam_pr]", "[directed_guitar_cam_pt]"))
        # the pad: the flags' shot 0.125 s later (0.25 beats at 120 BPM); bass, guitar and
        # vocals end at bar 7, so none is held: a random focus
        pad = self.at(7 * BAR + Q // 4)
        self.assertEqual(len(pad), 1)
        self.assertRegex(pad[0], r"^\[coop_\w+\]$")

    def test_post_procs_keyframes_and_legacy_presets(self):
        early = int(0.15 * Q)
        self.assertEqual(self.at(9 * BAR - early), ["[contrast_a.pp]"])
        # the blend: the effect in force named again where it starts, the new one where it ends
        self.assertEqual(self.at(12 * BAR - early), ["[contrast_a.pp]"])
        self.assertEqual(self.at(13 * BAR - early), ["[ProFilm_b.pp]"])
        self.assertEqual(self.at(10 * BAR), ["[next]"])
        self.assertEqual(self.at(11 * BAR), ["[prev]"])
        self.assertEqual(self.at(9 * BAR), ["[lighting (verse)]"])

    def test_the_rest_is_kept_and_nothing_is_generated(self):
        self.assertEqual([(n.start, n.end, n.pitch) for n in self.venue.notes], [(10 * BAR, 12 * BAR, 39)])
        self.assertIn("[lighting (chorus)]", self.at(12 * BAR))
        self.assertIn("[bonusfx]", self.at(12 * BAR))
        self.assertFalse([x for _, x in self.texts if "do_directed_cut" in x])
        presets = [x for _, x in self.texts if x.startswith("[lighting")]
        self.assertEqual(presets, ["[lighting (verse)]", "[lighting (chorus)]"])
        self.assertTrue(any(n.startswith("VENUE: the chart's own kept, its RB2 forms") for n in self.f.notes),
                        self.f.notes)
        self.assertEqual(check_midi(self.f.data), [])

    def test_deterministic(self):
        self.assertEqual(fixed(song_tracks(extra=[m.parse(self.f.data).track("VENUE")])).data,
                         fixed(song_tracks(extra=[m.parse(self.f.data).track("VENUE")])).data)

    def test_the_game_reads_every_rewritten_cue(self):
        keys = venue_keys(self.f.data)
        self.assertTrue(all(v in V.COOP_SHOTS + V.DIRECTED_SHOTS for _, v in keys["shot_bg"]))
        self.assertEqual(len(keys["postproc"]), 3)
        self.assertEqual(len(keys["lightpreset_keyframe"]), 2)


class PostProcBlendTest(unittest.TestCase):
    def test_postproc_texts(self):
        tr = m.Track()
        tr.events = G.postproc_texts([(0.0, 0.0, "ProFilm_a.pp"), (16.0, 2.0, "bloom.pp"),
                                      (24.0, 0.0, "ProFilm_a.pp"), (24.5, 4.0, "video_a.pp")])
        self.assertEqual(tr.texts(), [(0, "[ProFilm_a.pp]"), (14 * Q, "[ProFilm_a.pp]"),
                                      (16 * Q, "[bloom.pp]"), (24 * Q, "[ProFilm_a.pp]"),
                                      (int(24.5 * Q), "[video_a.pp]")])  # no room to blend: a cut

    def test_generated_venues_blend_some_changes_and_use_the_disc_names(self):
        tracks = song_tracks()
        base = fix_midi(chart(tracks), min_lead_in_ms=0, generate_venue=False)
        parsed = m.parse(base.data)
        by_name = {t.name: t for t in parsed.tracks if t.name}
        end = next(t for t, x in by_name["EVENTS"].texts() if x == "[end]")
        song = G.Song(by_name, parsed.tracks[0], end)
        changes = blends = 0
        names = set()
        for seed in range(30):
            v = G.make_venue(song, G.load_stats(), lambda what, s=seed: random.Random(f"{s}:{what}"))
            for _, blend, name in v.postprocs[1:]:
                changes += 1
                blends += blend >= 0.5
                names.add(name)
        self.assertGreater(changes, 50)
        share = blends / changes
        self.assertTrue(0.15 < share < 0.45, share)       # the disc blends 29% of its changes
        self.assertTrue(names - set(V.POSTPROC_NOTES.values()), names)  # names no note has
        self.assertLessEqual(names, set(V.RBN3_POSTPROCS))


class FallbackTest(unittest.TestCase):
    def test_a_venue_error_ships_the_song_without_one(self):
        with mock.patch.object(G, "make_venue", side_effect=RuntimeError("boom")):
            f = fixed()
        self.assertIsNone(m.parse(f.data).track("VENUE"))
        self.assertIn("VENUE: not generated (RuntimeError: boom)", f.notes)
        self.assertEqual(check_midi(f.data), [])
        # the other steps still ran
        self.assertTrue(any(n.startswith("moods: generated") for n in f.notes))

    def test_a_mood_error_adds_no_moods_at_all(self):
        calls = []

        def flaky(song, part, st, rng):
            calls.append(part)
            if len(calls) == 3:
                raise ValueError("bad part")
            return [(4.0, "play")]

        with mock.patch.object(G, "performer_moods", side_effect=flaky):
            f = fixed()
        for name in ("PART GUITAR", "PART BASS", "PART DRUMS", "PART VOCALS"):
            self.assertFalse([x for _, x in texts(f.data, name) if x.strip("[]") in V.PERFORMER_EVENTS], name)
        self.assertIn("moods: not generated (ValueError: bad part)", f.notes)

    def test_missing_stats_ship_the_song_without(self):
        with mock.patch.object(G, "load_stats", side_effect=OSError("no table")):
            f = fixed()
        self.assertIsNone(m.parse(f.data).track("VENUE"))
        self.assertTrue(any(n.startswith("venue, moods: not generated") for n in f.notes))
        self.assertEqual(check_midi(f.data), [])


if __name__ == "__main__":
    unittest.main()
