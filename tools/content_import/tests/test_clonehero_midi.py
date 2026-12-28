"""Clone Hero MIDI fixing (midi_fix), the RB3 checker (midi_check), and the
round trip through a Python port of src/Hooks/open_tap_model.h's Scan."""
from pathlib import Path
import struct
import sys
import unittest

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.clonehero import midi as m
from content_import.clonehero.midi_check import check_midi
from content_import.clonehero.midi_fix import fix_midi

# --- a port of open_tap_model.h (Scan, Decide) ------------------------------

K_NO_END = 0xFFFFFFFF
K_CHORD_TICKS = 10
K_OPEN, K_TAP = 1, 2


def _open_pitch_difficulty(pitch):
    return {71: 1, 83: 2, 95: 3}.get(pitch, -1)


def _range_open(ranges, tick):
    if ranges and ranges[-1][1] == K_NO_END:
        return
    ranges.append([tick, K_NO_END])


def _range_close(ranges, tick):
    if not ranges or ranges[-1][1] != K_NO_END:
        return
    if ranges[-1][0] >= tick:
        ranges.pop()
        return
    ranges[-1][1] = tick


def _vlq(data, pos):
    value = 0
    for _ in range(4):
        if pos >= len(data):
            raise IndexError
        b = data[pos]
        pos += 1
        value = (value << 7) | (b & 0x7F)
        if not b & 0x80:
            return value, pos
    raise IndexError


def _scan_track(body):
    track = {"name": "", "enhanced_opens": False, "open_notes": [[] for _ in range(4)],
             "open_ranges": [[] for _ in range(4)], "tap_ranges": [[] for _ in range(4)]}
    pos = tick = status = 0
    named = part = False
    while pos < len(body):
        delta, pos = _vlq(body, pos)
        tick += delta
        b = body[pos]
        pos += 1
        if b == 0xFF:
            kind = body[pos]
            size, pos = _vlq(body, pos + 1)
            text = body[pos:pos + size]
            pos += size
            status = 0
            if kind == 0x2F:
                break
            if kind == 0x03 and not named:
                track["name"] = text.decode("latin-1")
                named = True
                part = track["name"] in ("PART GUITAR", "PART BASS")
            elif part and kind == 0x01 and text.strip(b" \t") in (b"[ENHANCED_OPENS]", b"ENHANCED_OPENS"):
                track["enhanced_opens"] = True
            continue
        if b in (0xF0, 0xF7):
            size, pos = _vlq(body, pos)
            sysex = body[pos:pos + size]
            pos += size
            status = 0
            if part and len(sysex) >= 7 and sysex[:4] == b"\x50\x53\x00\x00":
                difficulty, kind, on = sysex[4], sysex[5], sysex[6] != 0
                if kind in (1, 4) and (difficulty < 4 or difficulty == 0xFF):
                    for d in range(4):
                        if difficulty != 0xFF and d != difficulty:
                            continue
                        ranges = track["open_ranges" if kind == 1 else "tap_ranges"][d]
                        (_range_open if on else _range_close)(ranges, tick)
            continue
        if b & 0x80:
            status = b
            first = body[pos]
            pos += 1
        else:
            first = b
        kind = status & 0xF0
        second = 0 if kind in (0xC0, 0xD0) else body[pos]
        pos += 0 if kind in (0xC0, 0xD0) else 1
        if not part or kind not in (0x80, 0x90):
            continue
        on = kind == 0x90 and second > 0
        if first == 104:
            for ranges in track["tap_ranges"]:
                (_range_open if on else _range_close)(ranges, tick)
        elif _open_pitch_difficulty(first) >= 0 and on:
            track["open_notes"][_open_pitch_difficulty(first)].append(tick)
    return track


def scan(data):
    """open_tap_model.h's Scan: the tracks, in MTrk order."""
    assert data[:4] == b"MThd"
    size = struct.unpack_from(">I", data, 4)[0]
    count = struct.unpack_from(">H", data, 10)[0]
    pos = 8 + size
    tracks = []
    while len(tracks) < count and pos < len(data):
        chunk, length = struct.unpack_from(">4sI", data, pos)
        pos += 8
        body = data[pos:pos + length]
        pos += length
        if chunk == b"MTrk":
            tracks.append(_scan_track(body))
    return tracks


def _in_ranges(ranges, tick):
    return any(start <= tick < end for start, end in ranges)


def decide(track, difficulty, tick, slots):
    """open_tap_model.h's Decide -> (slots, marks)."""
    marks = 0
    has_opens = difficulty > 0
    near = any(abs(t - tick) <= K_CHORD_TICKS for t in track["open_notes"][difficulty])
    if has_opens and track["enhanced_opens"] and near:
        if slots == 1:
            marks = K_OPEN
        else:
            slots &= ~1
    elif has_opens and slots == 1 and _in_ranges(track["open_ranges"][difficulty], tick):
        marks = K_OPEN
    if not marks & K_OPEN and _in_ranges(track["tap_ranges"][difficulty], tick):
        marks |= K_TAP
    return slots, marks


def game_gems(data, name):
    """The gems the game makes on a five-lane track (SongParser::PitchToSlot
    with band3's hook reading open pitches as green), chords within 10 ticks,
    each with Decide's marks: {difficulty: [(tick, slots, marks)]}."""
    midi = m.parse(data)
    track = midi.track(name)
    scanned = next(t for t in scan(data) if t["name"] == name)
    out = {}
    for d in range(4):
        base = 60 + 12 * d
        hits = []
        for n in track.notes:
            if base <= n.pitch <= base + 4:
                hits.append((n.start, 1 << (n.pitch - base)))
            elif d > 0 and n.pitch == base - 1 and scanned["enhanced_opens"]:
                hits.append((n.start, 1))
        hits.sort()
        gems = []
        for tick, slot in hits:
            if gems and tick - gems[-1][0] <= K_CHORD_TICKS:
                gems[-1][1] |= slot
            else:
                gems.append([tick, slot])
        out[d] = [(t, *decide(scanned, d, t, s)) for t, s in gems]
    return out


def marks_count(gems, mark):
    return sum(1 for _, _, marks in gems if marks & mark)


# --- building CH-style MIDI files -------------------------------------------


def ch_midi(tpq=192, tracks=(), tempos=((0, 500_000),), sigs=((0, 4, 2),)):
    tempo = m.Track()
    for tick, us in tempos:
        tempo.events.append(m.tempo_event(tick, us))
    for tick, num, exp in sigs:
        tempo.events.append(m.time_signature_event(tick, num, exp))
    return m.serialize(m.Midi(tpq, [tempo] + list(tracks)))


def part(name, notes=(), texts=(), sysex=()):
    track = m.Track(name=name)
    for start, end, pitch in notes:
        track.notes.append(m.Note(start, end, pitch))
    for tick, text in texts:
        track.add_text(tick, text)
    for tick, d, kind, on in sysex:
        track.events.append(m.phase_shift_sysex(tick, d, kind, on))
    return track


def texts_of(data, name):
    return [(t, x) for t, x in m.parse(data).track(name).texts()]


def expert(notes):
    """Expert's notes (95-102) and the shared markers; the others are copies of it
    when a chart has Expert alone."""
    return [n for n in notes if n.pitch >= 95]


class RescaleTest(unittest.TestCase):
    def test_192_to_480_keeps_every_time(self):
        tempos = ((0, 500_000), (768, 400_000), (1153, 612_345))
        notes = [(t, t + 17, 96 + (i % 5)) for i, t in enumerate(range(5 * 192 + 1, 40 * 192, 193))]
        data = ch_midi(192, [part("PART GUITAR", notes)], tempos=tempos)
        before = m.parse(data)
        tb = m.TempoMap.from_track(192, before.tracks[0])
        fixed = fix_midi(data, min_lead_in_ms=0)
        after = m.parse(fixed.data)
        self.assertEqual(after.tpq, 480)
        self.assertEqual(after.format, 1)
        ta = m.TempoMap.from_track(480, after.tracks[0])
        src = sorted(before.track("PART GUITAR").notes, key=lambda n: n.start)
        dst = sorted(expert(after.track("PART GUITAR").notes), key=lambda n: n.start)
        self.assertEqual(len(src), len(dst))
        for a, b in zip(src, dst):
            self.assertEqual(a.pitch, b.pitch)
            self.assertAlmostEqual(tb.ms(a.start), ta.ms(b.start), delta=1.0)
        # the same tempos, give or take what keeps each change at its time
        got = sorted(us for _, us in m.tempo_changes(after.tracks[0]))
        for g, want in zip(got, sorted(us for _, us in tempos)):
            self.assertAlmostEqual(g / want, 1.0, delta=0.002)
        self.assertEqual(len(got), len(tempos))
        self.assertEqual(check_midi(fixed.data), [])

    def test_many_tempo_changes_at_odd_ticks_dont_drift(self):
        # 400 changes at odd 192nds, alternating 120 and 187.5 BPM: rounding each
        # change's tick on its own (the old way) drifts by many milliseconds
        tempos = [(0, 500_000)] + [(1 + 97 * i, 500_000 if i % 2 else 320_000) for i in range(1, 401)]
        last = 1 + 97 * 401
        data = ch_midi(192, [part("PART GUITAR", [(last, last + 10, 96)])], tempos=tempos)
        fixed = fix_midi(data, min_lead_in_ms=0)
        before = m.TempoMap(192, tempos)
        after = m.parse(fixed.data)
        ta = m.TempoMap.from_track(480, after.tracks[0])
        note = expert(after.track("PART GUITAR").notes)[0]
        self.assertAlmostEqual(ta.ms(note.start), before.ms(last), delta=0.5)
        # and every change lands where it was, in time
        for tick, _ in tempos:
            self.assertAlmostEqual(ta.ms((tick * 960 + 192) // 384), before.ms(tick), delta=0.5)
        rounded = m.TempoMap(480, [((t * 960 + 192) // 384, us) for t, us in tempos])
        self.assertGreater(abs(rounded.ms(note.start) - before.ms(last)), 5.0)  # what this fixes

    def test_480_input_is_unchanged_in_ticks(self):
        notes = [(4800, 4900, 96), (5280, 5300, 98)]
        fixed = fix_midi(ch_midi(480, [part("PART BASS", notes)]), min_lead_in_ms=0)
        got = [(n.start, n.pitch) for n in expert(m.parse(fixed.data).track("PART BASS").notes)]
        self.assertEqual(got, [(4800, 96), (5280, 98)])


class BeatAndEventsTest(unittest.TestCase):
    def test_beat_from_time_signatures_and_events(self):
        # 4/4 for two bars, then 3/4; notes until bar 5
        sigs = ((0, 4, 2), (3840, 3, 2))
        notes = [(1920, 2000, 96), (3840 + 1440 * 2, 3840 + 1440 * 2 + 100, 97)]
        events = part("EVENTS", texts=[(1920, "[section Verse 1]"), (2400, "prc_chorus"), (2880, "section_Guitar Solo"),
                                       (100_000, "[end]")])
        fixed = fix_midi(ch_midi(480, [part("PART GUITAR", notes), events], sigs=sigs), min_lead_in_ms=0)
        self.assertEqual(check_midi(fixed.data), [])
        midi = m.parse(fixed.data)
        beat = midi.track("BEAT").notes
        texts = dict((x, t) for t, x in midi.track("EVENTS").texts())
        end = texts["[end]"]
        self.assertEqual(end, 100_000 + (-100_000) % 480)  # the chart's [end], on a beat
        starts = [(n.start, n.pitch) for n in beat]
        self.assertEqual(starts[:9], [(0, 12), (480, 13), (960, 13), (1440, 13), (1920, 12), (2400, 13),
                                      (2880, 13), (3360, 13), (3840, 12)])
        self.assertEqual(starts[9:12], [(4320, 13), (4800, 13), (5280, 12)])
        self.assertEqual(beat[-1].start, end - 480)
        self.assertIn("[music_start]", texts)
        self.assertEqual(texts["[prc_verse_1]"], 1920)
        self.assertEqual(texts["[prc_chorus]"], 2400)
        self.assertEqual(texts["[prc_guitar_solo]"], 2880)
        self.assertEqual(sum(1 for _, x in midi.track("EVENTS").texts() if x == "[end]"), 1)
        self.assertEqual(fixed.song_length_ms, round(m.TempoMap.from_track(480, midi.tracks[0]).ms(end)))

    def test_end_follows_audio(self):
        notes = [(1920, 2000, 96)]
        fixed = fix_midi(ch_midi(480, [part("PART GUITAR", notes)]), min_lead_in_ms=0, audio_length_ms=60_000)
        self.assertGreaterEqual(fixed.song_length_ms, 60_000)
        self.assertLess(fixed.song_length_ms, 60_000 + 500)

    def test_coda_only_with_a_big_rock_ending(self):
        g = [(1920, 2000, 96), (9600, 9700, 96)]
        fills = [(4800, 9000, p) for p in range(120, 125)]
        with_bre = fix_midi(ch_midi(480, [part("PART DRUMS", g + fills), part("EVENTS", texts=[(4800, "[coda]")])]),
                            min_lead_in_ms=0)
        self.assertIn("[coda]", [x for _, x in texts_of(with_bre.data, "EVENTS")])
        without = fix_midi(ch_midi(480, [part("PART DRUMS", g), part("EVENTS", texts=[(4800, "[coda]")])]),
                           min_lead_in_ms=0)
        self.assertNotIn("[coda]", [x for _, x in texts_of(without.data, "EVENTS")])


class TracksTest(unittest.TestCase):
    def test_drops_tracks_rb3_cannot_use_and_copies_harmonies(self):
        tracks = [part("PART GUITAR", [(1920, 2000, 96)]), part("PART RHYTHM", [(1920, 2000, 96)]),
                  part("PART GUITAR COOP", [(1920, 2000, 96)]), part("PART GUITAR GHL", [(1920, 2000, 96)]),
                  part("HARM1", [(1920, 2000, 60), (1800, 2100, 105)]), part("HARM2", [(1920, 2000, 64)]),
                  part("BEAT", [(0, 100, 12)])]
        fixed = fix_midi(ch_midi(480, tracks), min_lead_in_ms=0)
        names = [t.name for t in m.parse(fixed.data).tracks]
        self.assertEqual(names[0], None)
        # VENUE: venue_gen's, the chart having none
        self.assertEqual(set(names[1:]), {"PART GUITAR", "PART VOCALS", "HARM1", "HARM2", "EVENTS", "VENUE",
                                          "BEAT"})
        self.assertEqual(names[-1], "BEAT")
        self.assertIn("PART RHYTHM", fixed.dropped_tracks)
        self.assertIn("PART GUITAR COOP", fixed.dropped_tracks)
        self.assertEqual(fixed.vocal_parts, 2)
        self.assertTrue(fixed.parts["vocals"])
        self.assertEqual(check_midi(fixed.data), [])

    def test_no_playable_part_is_an_error(self):
        with self.assertRaises(ValueError):
            fix_midi(ch_midi(480, [part("PART RHYTHM", [(1920, 2000, 96)])]))

    def test_mix_events_made_drums0(self):
        drums = part("PART DRUMS", [(1920, 2000, 96), (1920, 2000, 98)], texts=[(0, "[mix 3 drums2d]"), (3840, "[mix 3 drums2]")])
        fixed = fix_midi(ch_midi(480, [drums]), min_lead_in_ms=0)
        texts = texts_of(fixed.data, "PART DRUMS")
        self.assertIn((0, "[mix 3 drums0d]"), texts)
        self.assertIn((3840, "[mix 3 drums0]"), texts)
        for d in range(3):
            self.assertIn((0, f"[mix {d} drums0]"), texts)
        self.assertEqual(check_midi(fixed.data), [])

    def test_multiplier_note_103(self):
        notes = [(1920, 2000, 96), (1900, 2400, 103)]
        fixed = fix_midi(ch_midi(480, [part("PART GUITAR", notes)]), {"multiplier_note": "103"}, min_lead_in_ms=0)
        pitches = {n.pitch for n in m.parse(fixed.data).track("PART GUITAR").notes}
        self.assertIn(116, pitches)
        self.assertNotIn(103, pitches)
        kept = fix_midi(ch_midi(480, [part("PART GUITAR", notes + [(3000, 3100, 116)])]), min_lead_in_ms=0)
        pitches = {n.pitch for n in m.parse(kept.data).track("PART GUITAR").notes}
        self.assertEqual({103, 116} & pitches, {103, 116})
        self.assertEqual(kept.solos, ["guitar"])

    def test_five_lane_drums_fold(self):
        # yellow, blue, orange, green, orange+green on expert
        notes = [(1920, 1980, 98), (2400, 2460, 99), (2880, 2940, 100), (3360, 3420, 101),
                 (3840, 3900, 100), (3840, 3900, 101), (1920, 1980, 96)]
        fixed = fix_midi(ch_midi(480, [part("PART DRUMS", notes)]), {"five_lane_drums": "True"}, min_lead_in_ms=0)
        self.assertEqual(fixed.drum_kind, "5lane")
        drums = m.parse(fixed.data).track("PART DRUMS")
        at = {}
        for n in drums.notes:
            if 95 <= n.pitch < 110:
                at.setdefault(n.start, set()).add(n.pitch)
        for n in drums.notes:  # a tom marker covers a run of its lane's notes
            if n.pitch >= 110:
                for t, pitches in at.items():
                    if n.start <= t < n.end and n.pitch - 12 in pitches:
                        pitches.add(n.pitch)
        self.assertEqual(at[1920], {96, 98})            # yellow cymbal: no 110
        self.assertEqual(at[2400], {99, 111})           # blue tom
        self.assertEqual(at[2880], {100})               # orange -> green cymbal
        self.assertEqual(at[3360], {100, 112})          # green -> green tom
        self.assertEqual(at[3840], {100, 99, 111})      # O+G -> G cymbal + B tom
        self.assertFalse(any(n.pitch == 101 for n in drums.notes))
        self.assertEqual(check_midi(fixed.data), [])

    def test_overlapping_notes_are_fixed(self):
        notes = [(1920, 2500, 96), (2400, 2600, 96), (2400, 2450, 97), (2400, 2700, 97)]
        fixed = fix_midi(ch_midi(480, [part("PART GUITAR", notes)]), min_lead_in_ms=0)
        self.assertEqual(check_midi(fixed.data), [])
        got = sorted((n.start, n.end, n.pitch) for n in expert(m.parse(fixed.data).track("PART GUITAR").notes))
        # as a MIDI reader pairs them: a re-strike ends the note that is on,
        # and a note-off ends the oldest note of its pitch
        self.assertEqual(got, [(1920, 2400, 96), (2400, 2450, 97), (2400, 2500, 96)])


class LeadInTest(unittest.TestCase):
    def test_early_notes_get_whole_bars_and_the_audio_moves(self):
        # 120 BPM: a 4/4 bar is 2 s; first note at 0.5 s
        notes = [(480, 560, 96), (960, 1000, 97)]
        fixed = fix_midi(ch_midi(480, [part("PART GUITAR", notes)]), delay_ms=-300.0)
        midi = m.parse(fixed.data)
        self.assertEqual(fixed.lead_in_ms, 2000.0)
        self.assertEqual(fixed.audio_shift_ms, 2300.0)
        self.assertEqual([n.start for n in expert(midi.track("PART GUITAR").notes)], [480 + 1920, 960 + 1920])
        self.assertAlmostEqual(fixed.first_note_ms, 2500.0)
        self.assertEqual(check_midi(fixed.data), [])

    def test_no_lead_in_when_notes_start_late_enough(self):
        fixed = fix_midi(ch_midi(480, [part("PART GUITAR", [(4800, 4900, 96)])]), delay_ms=150.0)
        self.assertEqual(fixed.lead_in_ms, 0.0)
        self.assertEqual(fixed.audio_shift_ms, -150.0)


class OpenTapRoundTripTest(unittest.TestCase):
    def test_ch_midi_opens_and_taps_survive(self):
        # expert: open, green, tap (note 104); hard: sysex taps on hard only; easy open 59 -> green
        notes = [(1920, 1980, 95), (2400, 2460, 96), (2880, 2940, 98), (2880, 2900, 104),
                 (1920, 1980, 83), (2400, 2460, 86),
                 (1920, 1980, 59)]
        guitar = part("PART GUITAR", notes, texts=[(0, "[ENHANCED_OPENS]")], sysex=[(2400, 2, 4, True), (2410, 2, 4, False)])
        data = ch_midi(480, [guitar])
        fixed = fix_midi(data, min_lead_in_ms=0)
        self.assertEqual(check_midi(fixed.data), [])
        gems = game_gems(fixed.data, "PART GUITAR")
        self.assertEqual(marks_count(gems[3], K_OPEN), 1)
        self.assertEqual(marks_count(gems[3], K_TAP), 1)
        self.assertEqual(marks_count(gems[2], K_OPEN), 1)
        self.assertEqual(marks_count(gems[2], K_TAP), 1)
        self.assertEqual(gems[0], [(1920, 1, 0)])  # Easy's open is a plain green

    def test_ch_midi_at_192_keeps_sysex_spans(self):
        guitar = part("PART GUITAR", [(768, 790, 96), (960, 980, 97)],
                      sysex=[(768, 3, 1, True), (800, 3, 1, False), (960, 0xFF, 4, True), (970, 0xFF, 4, False)])
        fixed = fix_midi(ch_midi(192, [guitar]), min_lead_in_ms=0)
        gems = game_gems(fixed.data, "PART GUITAR")
        self.assertEqual([marks for _, _, marks in gems[3]], [K_OPEN, K_TAP])


class ReviewFixesTest(unittest.TestCase):
    def test_expert_alone_is_copied_to_the_empty_difficulties(self):
        notes = [(1920, 1980, 95), (2400, 2460, 96), (2400, 2460, 101), (2880, 2940, 100)]
        guitar = part("PART GUITAR", notes, texts=[(0, "[ENHANCED_OPENS]")])
        fixed = fix_midi(ch_midi(480, [guitar]), min_lead_in_ms=0)
        self.assertEqual(check_midi(fixed.data), [])
        got = {(n.start, n.pitch) for n in m.parse(fixed.data).track("PART GUITAR").notes}
        for d in range(3):
            base = 60 + 12 * d
            # open (Easy's is a green), green with its force HOPO marker, orange
            self.assertIn((1920, base if d == 0 else base - 1), got)
            self.assertIn((2400, base), got)
            self.assertIn((2400, base + 5), got)
            self.assertIn((2880, base + 4), got)
        self.assertTrue(any("copied from the difficulty above" in x for x in fixed.notes))

    def test_a_charted_difficulty_is_kept_and_only_empty_ones_are_filled(self):
        notes = [(1920, 1980, 96), (1920, 1980, 72)]  # Expert green, Medium green; Hard and Easy empty
        fixed = fix_midi(ch_midi(480, [part("PART BASS", notes)]), min_lead_in_ms=0)
        got = sorted(n.pitch for n in m.parse(fixed.data).track("PART BASS").notes if n.pitch >= 60)
        self.assertEqual(got, [60, 72, 84, 96])  # Hard from Expert, Easy from Medium

    def test_drums_copy_pads_not_the_double_kick(self):
        notes = [(1920, 1980, 96), (1920, 1980, 97), (2400, 2460, 95)]
        fixed = fix_midi(ch_midi(480, [part("PART DRUMS", notes)]), {"pro_drums": "True"}, min_lead_in_ms=0)
        got = {n.pitch for n in m.parse(fixed.data).track("PART DRUMS").notes if 60 <= n.pitch < 110}
        self.assertEqual(got, {95, 96, 97, 84, 85, 72, 73, 60, 61})

    def test_4lane_notes_mid_drums_are_toms(self):
        notes = [(1920, 1980, 96), (1920, 1980, 98), (2400, 2460, 99), (2880, 2940, 100)]
        fixed = fix_midi(ch_midi(480, [part("PART DRUMS", notes)]), min_lead_in_ms=0)
        self.assertEqual(fixed.drum_kind, "4lane")
        drums = m.parse(fixed.data).track("PART DRUMS")
        markers = {n.pitch: (n.start, n.end) for n in drums.notes if n.pitch in (110, 111, 112)}
        self.assertEqual(set(markers), {110, 111, 112})
        self.assertLessEqual(markers[110][0], 1920)
        self.assertGreater(markers[110][1], 1920)
        self.assertLessEqual(markers[112][0], 2880)
        self.assertGreater(markers[112][1], 2880)
        self.assertEqual(check_midi(fixed.data), [])
        # a pro chart (tom markers of its own, or pro_drums) is left as it is
        pro = fix_midi(ch_midi(480, [part("PART DRUMS", notes)]), {"pro_drums": "True"}, min_lead_in_ms=0)
        self.assertFalse(any(n.pitch in (110, 111, 112) for n in m.parse(pro.data).track("PART DRUMS").notes))

    def test_a_song_of_hours_is_refused_before_beat_is_made(self):
        notes = [(1920, 1980, 96), (480 * 2 * 60 * 60 * 3, 480 * 2 * 60 * 60 * 3 + 10, 96)]  # 3 h at 120 BPM
        with self.assertRaises(ValueError) as ctx:
            fix_midi(ch_midi(480, [part("PART GUITAR", notes)]), min_lead_in_ms=0)
        self.assertIn("hours", str(ctx.exception))
        # a tempo too fast to be a song: few hours, too many beats
        fast = ch_midi(480, [part("PART GUITAR", [(1920, 1980, 96), (480 * 300_000, 480 * 300_000 + 10, 96)])],
                       tempos=((0, 1000),))
        with self.assertRaises(ValueError) as ctx:
            fix_midi(fast, min_lead_in_ms=0)
        self.assertIn("broken", str(ctx.exception))

    def test_lead_in_moves_lyrics_but_not_track_setup(self):
        vocals = part("PART VOCALS", [(480, 560, 60), (480, 700, 105)])
        vocals.events.append(m.meta_event(0, m.META_LYRIC, m.encode_text("First")))
        guitar = part("PART GUITAR", [(480, 560, 96)], texts=[(0, "[ENHANCED_OPENS]"), (0, "[idle]")])
        drums = part("PART DRUMS", [(480, 560, 96)], texts=[(0, "[mix 3 drums0]")])
        fixed = fix_midi(ch_midi(480, [guitar, drums, vocals]))
        self.assertEqual(fixed.lead_in_ms, 2000.0)
        midi = m.parse(fixed.data)
        lyrics = [e.tick for e in midi.track("PART VOCALS").events if e.meta_type == m.META_LYRIC]
        self.assertEqual(lyrics, [1920])
        gtexts = dict((x, t) for t, x in midi.track("PART GUITAR").texts())
        self.assertEqual(gtexts["[ENHANCED_OPENS]"], 0)
        self.assertEqual(gtexts["[idle]"], 1920)
        self.assertIn((0, "[mix 3 drums0]"), texts_of(fixed.data, "PART DRUMS"))

    def test_vocal_percussion_is_the_solo_word(self):
        vocals = part("PART VOCALS", [(1920, 2000, 60), (2400, 2410, 96), (2880, 3000, 103)])
        fixed = fix_midi(ch_midi(480, [part("PART GUITAR", [(1920, 1980, 96), (1900, 2400, 103)]), vocals]),
                         {"multiplier_note": "116"}, min_lead_in_ms=0)
        self.assertEqual(fixed.solos, ["guitar", "vocal_percussion"])
        plain = fix_midi(ch_midi(480, [part("PART VOCALS", [(1920, 2000, 60), (2880, 3000, 103)])]),
                         min_lead_in_ms=0)
        self.assertEqual(plain.solos, [])


B = 480  # a beat at the fixed file's division


def sung(words, phrases=(), star=()):
    """PART VOCALS from (beat, length in beats, lyric) and phrase/Star Power
    spans in beats."""
    track = m.Track(name="PART VOCALS")
    for beat, length, word in words:
        track.notes.append(m.Note(int(beat * B), int((beat + length) * B), 60))
        track.events.append(m.meta_event(int(beat * B), m.META_LYRIC, m.encode_text(word)))
    for pitch, spans in ((105, phrases), (116, star)):
        for a, b in spans:
            track.notes.append(m.Note(int(a * B), int(b * B), pitch))
    return track


def spans_of(data, pitch, name="PART VOCALS"):
    return sorted((n.start / B, n.end / B) for n in m.parse(data).track(name).notes if n.pitch == pitch)


class VocalPhrasesTest(unittest.TestCase):
    def fix(self, vocals):
        return fix_midi(ch_midi(480, [vocals]), min_lead_in_ms=0)

    def test_a_phrase_over_several_lines_is_split_at_its_rests(self):
        line1 = [(8, 0.5, "Come"), (8.5, 0.5, "on"), (9, 1, "down")]
        line2 = [(12, 0.5, "Driv-"), (12.5, 0.5, "ing"), (13, 1, "home")]
        line3 = [(20, 1, "Late")]
        fixed = self.fix(sung(line1 + line2 + line3, phrases=[(8, 21)], star=[(12, 14)]))
        self.assertEqual(spans_of(fixed.data, 105), [(8, 10), (12, 14), (20, 21)])
        self.assertEqual(spans_of(fixed.data, 116), [(12, 14)])
        self.assertTrue(any("1 phrase(s) spanning several lines given 3" in x for x in fixed.notes))
        self.assertEqual(check_midi(fixed.data), [])

    def test_a_long_line_is_split_at_a_line_break_not_before_a_slide(self):
        # 11 beats with no phrase and no rest of a beat: split where a line ends,
        # never before "+" (an 11-beat phrase of the chart's own would be kept)
        words = [(4 + 0.75 * i, 0.5, w) for i, w in enumerate(
            "Down the road we go, and + the night is young + to- night yeah".split())]
        fixed = self.fix(sung(words))
        starts = [a for a, _ in spans_of(fixed.data, 105)]
        lyric_at = {4 + 0.75 * i: w for i, w in enumerate(
            "Down the road we go, and + the night is young + to- night yeah".split())}
        self.assertGreater(len(starts), 1)
        self.assertIn(4 + 0.75 * 5, starts)  # after "go,"
        for s in starts:
            self.assertFalse(lyric_at[s].startswith("+"))
        for a, b in spans_of(fixed.data, 105):
            self.assertLessEqual(b - a, 8)

    def test_sound_phrases_are_kept(self):
        words = [(8, 1, "One"), (9, 1, "two"), (16, 1, "Three")]
        vocals = sung(words, phrases=[(8, 10), (16, 17)], star=[(16, 17)])
        fixed = self.fix(vocals)
        self.assertEqual(spans_of(fixed.data, 105), [(8, 10), (16, 17)])
        self.assertEqual(spans_of(fixed.data, 116), [(16, 17)])
        self.assertFalse(any("PART VOCALS" in x for x in fixed.notes))

    def test_loose_notes_get_phrases_that_dont_cross_the_next(self):
        words = [(4, 1, "Hey"), (5, 0.5, "you"), (8, 1, "Here"), (9, 1, "now")]
        fixed = self.fix(sung(words, phrases=[(8, 10)]))
        self.assertEqual(spans_of(fixed.data, 105), [(4, 5.5), (8, 10)])
        self.assertTrue(any("2 sung note(s) outside every phrase" in x for x in fixed.notes))
        # no phrases at all
        bare = self.fix(sung(words))
        self.assertEqual(spans_of(bare.data, 105), [(4, 5.5), (8, 10)])


class DrumFillsTest(unittest.TestCase):
    def test_a_fill_on_120_alone_is_kept_as_it_is(self):
        # Rock Band 3 plays it (seen in game, 2026-12-13): no lanes added
        notes = [(1920, 1980, 96), (3840, 5760, 120), (5760, 5800, 97)]
        fixed = fix_midi(ch_midi(480, [part("PART DRUMS", notes)]), {"pro_drums": "True"}, min_lead_in_ms=0)
        fills = [(n.pitch, n.start, n.end) for n in m.parse(fixed.data).track("PART DRUMS").notes if n.pitch >= 120]
        self.assertEqual(fills, [(120, 3840, 5760)])


class MidiCheckTest(unittest.TestCase):
    def good(self):
        return fix_midi(ch_midi(480, [part("PART GUITAR", [(1920, 2000, 96)])]), min_lead_in_ms=0).data

    def test_good_file_passes(self):
        self.assertEqual(check_midi(self.good()), [])

    def test_wrong_division_and_format(self):
        data = bytearray(self.good())
        struct.pack_into(">HHH", data, 8, 0, struct.unpack_from(">H", data, 10)[0], 192)
        problems = check_midi(bytes(data))
        self.assertTrue(any("format 0" in p for p in problems))
        self.assertTrue(any("192 ticks" in p for p in problems))

    def test_missing_beat_end_and_overlaps(self):
        tempo = m.Track(events=[m.tempo_event(0, 500_000)])
        events = m.Track(name="EVENTS")
        events.add_text(0, "[music_start]")
        # a guitar track with a note struck twice and never released
        body = (m.write_vlq(0) + b"\xff\x03\x0bPART GUITAR" + m.write_vlq(10) + b"\x90\x60\x64"
                + m.write_vlq(10) + b"\x90\x60\x64" + m.write_vlq(0) + b"\xff\x2f\x00")
        data = (b"MThd" + struct.pack(">IHHH", 6, 1, 3, 480)
                + m.serialize(m.Midi(480, [tempo]))[14:]
                + struct.pack(">4sI", b"MTrk", len(body)) + body
                + m.serialize(m.Midi(480, [events]))[14:])
        joined = "\n".join(check_midi(data))
        self.assertIn("no BEAT track", joined)
        self.assertIn("0 [end] events", joined)
        self.assertIn("struck again", joined)
        self.assertIn("never ends", joined)

    def test_unknown_track_name(self):
        midi = m.parse(self.good())
        midi.tracks.insert(1, m.Track(name="PART RHYTHM", notes=[m.Note(10, 20, 96)]))
        problems = check_midi(m.serialize(midi))
        self.assertTrue(any("PART RHYTHM" in p for p in problems))


if __name__ == "__main__":
    unittest.main()
