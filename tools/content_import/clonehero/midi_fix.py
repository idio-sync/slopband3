"""Make a Clone Hero / YARG chart's MIDI one Rock Band 3 reads (pure stdlib).

`fix_midi` takes a notes.mid as it is, or chart.py's conversion of a
notes.chart, and returns an RB3-ready file (FixedMidi.data):

- 480 ticks per quarter, format 1, the tempo map (tempo, time signatures)
  alone in the first track. Rescaling keeps every time: tempos are in
  microseconds per quarter, so only tick positions change (rounded to the
  nearest 480th tick).
- Only the tracks Rock Band 3 plays: PART GUITAR (or GH1's T1 GEMS), PART
  BASS, PART DRUMS, PART KEYS, PART VOCALS, HARM1-3, EVENTS, VENUE (kept when
  there is one, `keep_venue`), and a BEAT made here. PART RHYTHM, PART GUITAR
  COOP, the GHL, Pro and animation tracks and anything else are dropped
  (FixedMidi.dropped_tracks). PART VOCALS is copied from HARM1 when a chart
  has only harmonies.
- Lead-in: when the first note comes sooner than `min_lead_in_ms`, whole
  bars at the first tempo and time signature are put before the chart, so
  the tempo map stays exact, and the audio must move by the same amount
  (audio_shift_ms below).
- EVENTS: `[music_start]` (the chart's, else the second bar's start, or 0
  when a note comes before it), one `[end]` on a beat after every note (and
  after the audio when `audio_length_ms` is given), `[coda]` only when a Big
  Rock Ending follows it (fill notes 120-124 after it with a note after
  them), and Clone Hero's `[section x]` / `[prc_x]` as Rock Band practice
  sections `[prc_<x as lowercase_words>]`.
- BEAT: note 12 on each bar's first beat, 13 on the others, from the time
  signatures (a beat is the signature's denominator), the last one a beat
  before `[end]`, as Rock Band wants.
- PART DRUMS: `[mix <d> drums0]` for each difficulty at the start, and the
  chart's own mix events made drums0 (the audio has one stereo drum pair),
  keeping their flags (disco flip `d`, `dnoflip`, ...). A 5-lane chart
  (`five_lane_drums`, or 5th-lane notes 65/77/89/101 without tom markers) is
  folded into 4-lane pro as chart.py does; stray 5th-lane notes on a pro
  chart are dropped.
- `multiplier_note = 103` (or `star_power_note`), or a five-fret track with
  103 and no 116 when neither is set (GH1/2 charts), moves 103 to 116.
- On PART GUITAR/BASS with `[ENHANCED_OPENS]`, Easy opens (59) become green
  (60): band3's open notes (src/Hooks/open_tap_model.h) have none on Easy.
  Open notes 71/83/95, tap note 104, Phase Shift sysex and every other event
  are kept as they are.
- PART VOCALS phrases (105, and 106 on its own): a phrase that runs past
  8 bars or holds a rest of 4 beats or more spans several lines, and sung
  notes outside every phrase have none; those notes get phrases made from
  their rests (a new phrase at every rest of a beat or more, then a phrase
  over 2 bars split at its longest rest, never before a `+` slide), and
  vocal Star Power (116) is set again to cover exactly the phrases whose
  notes it covered. Charts with sound phrases are left as they are.
  (Drum fills need nothing: Rock Band 3 plays a fill marked on 120 alone, as
  Clone Hero charts mark them.)
- Same-pitch notes never overlap, every note-on has its note-off.
- Last (`generate_venue`), venue_gen.py: a VENUE (camera, lighting, post-processing, Stage
  Kit fog ...) when the chart has none with a cue in it, performer moods on each part's
  track without any, and crowd moods on EVENTS without any. Seeded from the chart, so a song
  always gets the same; on an error the song goes without and FixedMidi.notes says why.
- drum_anim.py: the drummer's animation notes (PART DRUMS 24-51) from the drum chart, when it
  has none for the hands: Rock Band 3 moves the drummer from these alone.
- fret_anim.py: the fretting hand's positions (PART GUITAR and PART BASS 40-59) from the
  gems, on a part without any.
- Then (`song_milo_name`), venue_milo.py: the VENUE (generated or the chart's own) compiled
  into the song milo's song.anim, as the disc songs carry theirs, so vanilla Rock Band 3
  plays it too; the MIDI then has no VENUE (moods and crowd events stay in it, as the game's
  parsers key them into the anim again). If the milo can't be built, the VENUE stays in the
  MIDI (Deluxe still reads it) and FixedMidi.notes says why.

Times: MIDI time 0 is the start of the song's mogg. `delay_ms` (from
ini.delay_ms: chart time t plays at audio time t + delay_ms) and the lead-in
both go into FixedMidi.audio_shift_ms = lead_in_ms - delay_ms: put that many
milliseconds of silence before every stem (a negative value: cut that many
from the start) and the audio lines up with the notes.
"""
from __future__ import annotations

import copy
from dataclasses import dataclass, field
import hashlib
import math
import re

from . import ini as ini_mod
from . import drum_anim, fret_anim, venue_gen, venue_milo
from .chart import TOM_MARKER, tom_marker_spans
from .midi import (
    META_LYRIC,
    META_TEMPO,
    META_TEXT,
    META_TIME_SIGNATURE,
    Midi,
    Note,
    TempoMap,
    Track,
    bar_ticks,
    beat_count,
    beat_grid,
    fix_overlaps,
    next_beat,
    parse,
    rescaled_tempos,
    serialize,
    tempo_event,
    text_event,
    time_signature_event,
    time_signatures,
    tempo_changes,
)

TPQ = 480
MIN_LEAD_IN_MS = 2450.0
MAX_SONG_MS = 2 * 3_600_000  # longer is refused: a broken chart, not a song
MAX_BEATS = 200_000          # two hours at 1,600 beats a minute
END_PAD_TICKS = TPQ  # [end] at least a beat after the last note ends

FIVE_FRET = ("PART GUITAR", "PART BASS", "PART KEYS")
OPEN_TAP_PARTS = ("PART GUITAR", "PART BASS")
KEPT = ("PART DRUMS", "PART BASS", "PART GUITAR", "PART VOCALS", "HARM1", "HARM2", "HARM3",
        "PART KEYS", "EVENTS", "VENUE")
ALIASES = {"T1 GEMS": "PART GUITAR", "PART DRUM": "PART DRUMS", "HARM 1": "HARM1",
           "HARM 2": "HARM2", "HARM 3": "HARM3"}
INSTRUMENT_TRACKS = ("PART DRUMS", "PART BASS", "PART GUITAR", "PART VOCALS", "HARM1", "HARM2",
                     "HARM3", "PART KEYS")
DTA_PART = {"PART GUITAR": "guitar", "PART BASS": "bass", "PART DRUMS": "drum", "PART KEYS": "keys",
            "PART VOCALS": "vocals"}

SOLO = 103
STAR_POWER = 116
VOCAL_PERCUSSION = (96, 97)  # PART VOCALS' percussion notes, shown and hidden
FILLS = range(120, 125)
PHRASES = (105, 106)
SUNG = range(36, 85)
PHRASE_MAX_REST = 4 * TPQ     # a rest this long inside a phrase: it spans several lines
PHRASE_MAX_LENGTH = 32 * TPQ  # 8 bars of 4/4
PHRASE_BREAK = TPQ            # a rest of a beat ends a phrase made here
PHRASE_TARGET = 8 * TPQ       # a phrase made here longer than 2 bars is split
PHRASE_MIN_SPLIT = TPQ // 8   # at a rest at least this long


@dataclass
class FixedMidi:
    data: bytes
    song_length_ms: int        # time of [end]
    audio_shift_ms: float      # silence to put before every stem (negative: cut from the start)
    lead_in_ms: float          # MIDI time put before the chart (included in audio_shift_ms)
    delay_ms: float            # the delay this was fixed for
    parts: dict[str, bool]     # DTA part name (guitar, bass, drum, keys, vocals) -> has notes
    vocal_parts: int           # 0 none, 1 PART VOCALS, 2-3 harmonies
    solos: list[str]           # DTA parts with solo markers
    first_note_ms: float
    last_note_ms: float
    average_bpm: float
    drum_kind: str | None = None
    dropped_tracks: list[str] = field(default_factory=list)
    notes: list[str] = field(default_factory=list)
    milo: bytes | None = None  # songs/<s>/gen/<s>.milo_xbox holding the venue, or None


# --- helpers -----------------------------------------------------------------


def _rescale(midi: Midi, tpq: int = TPQ) -> None:
    src = midi.tpq
    if src == tpq:
        return

    def scale(tick: int) -> int:
        return (tick * tpq * 2 + src) // (2 * src)

    # the tempo map (in any track), its tempos set again so each change keeps its time
    tempos = [(e.tick, int.from_bytes(e.body()[:3], "big")) for t in midi.tracks for e in t.events
              if e.meta_type == META_TEMPO and len(e.body()) >= 3]
    tempos = [(tick, us) for tick, us in tempos if us > 0]
    exact = dict(rescaled_tempos(tempos, src, tpq, scale))
    first_tempo_track = None
    for track in midi.tracks:
        for note in track.notes:
            start = scale(note.start)
            note.end = max(start + 1, scale(note.end))
            note.start = start
        events = []
        for event in track.events:
            if event.meta_type == META_TEMPO:
                if first_tempo_track is None:
                    first_tempo_track = track
                continue  # made again below
            event.tick = scale(event.tick)
            events.append(event)
        track.events = events
    if first_tempo_track is None and midi.tracks:
        first_tempo_track = midi.tracks[0]
    if first_tempo_track is not None:
        # one per new tick (0 too: the first span's tempo may have been set again)
        for tick, us in sorted(exact.items()):
            first_tempo_track.events.append(tempo_event(tick, us))
    midi.tpq = tpq


def _track_key(track: Track) -> str:
    name = (track.name or "").strip().upper()
    return ALIASES.get(name, name)


def _is_tempo_event(event) -> bool:
    return event.meta_type in (META_TEMPO, META_TIME_SIGNATURE)


def _gem_notes(track: Track, low: int = 59, high: int = 101) -> list[Note]:
    return [n for n in track.notes if low <= n.pitch <= high]


def _slug(name: str) -> str:
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")


_SECTION = re.compile(r"^\[?\s*(?:section[ _]|prc_)(.*?)\s*\]?$", re.IGNORECASE)
_MIX = re.compile(r"^\[?\s*mix[ _](\d)[ _]drums(\d)(\w*)\s*\]?$", re.IGNORECASE)


_PRONOUN_I = re.compile(r"^I(?:'\w*)?[-=#^$,.!?]*$")


def _plain(text: str) -> str:
    return text.strip().strip("[]").strip().lower()


# --- the steps ---------------------------------------------------------------


def _tempo_track(midi: Midi) -> Track:
    first = midi.tracks[0] if midi.tracks else Track()
    sources = [first] if any(_is_tempo_event(e) for e in first.events) else midi.tracks
    tempos: dict[int, int] = {}
    for track in sources:
        for tick, tempo in tempo_changes(track):
            if tempo > 0:
                tempos[tick] = tempo
    sig_track = Track(events=[e for t in sources for e in t.events if e.meta_type == META_TIME_SIGNATURE])
    out = Track()
    tempos.setdefault(0, 500_000)
    for tick, tempo in sorted(tempos.items()):
        out.events.append(tempo_event(tick, tempo))
    for tick, numerator, exponent in time_signatures(sig_track):
        out.events.append(time_signature_event(tick, numerator, exponent))
    return out


def _fold_five_lane(drums: Track, notes: list[str]) -> None:
    decisions: dict[int, dict[int, bool]] = {2: {}, 3: {}, 4: {}}
    kept: list[Note] = []
    by_tick: dict[tuple[int, int], dict[int, Note]] = {}
    for n in drums.notes:
        if n.pitch in TOM_MARKER.values():
            continue  # rebuilt below
        d = (n.pitch - 60) // 12 if 60 <= n.pitch <= 101 else -1
        lane = (n.pitch - 60) % 12 if d >= 0 else -1
        if d < 0 or lane > 5 or lane < 2:
            kept.append(n)
            continue
        by_tick.setdefault((d, n.start), {})[lane] = n
    for (d, tick), lanes in sorted(by_tick.items()):
        base = 60 + 12 * d
        hits: dict[int, tuple[bool, Note]] = {}
        if 2 in lanes:
            hits[2] = (False, lanes[2])
        if 3 in lanes:
            hits[3] = (True, lanes[3])
        if 4 in lanes and 5 in lanes:
            hits[4] = (False, lanes[4])
            hits.setdefault(3, (True, lanes[5]))
        elif 4 in lanes:
            hits[4] = (False, lanes[4])
        elif 5 in lanes:
            hits[4] = (True, lanes[5])
        for lane, (tom, note) in hits.items():
            kept.append(Note(tick, note.end, base + lane, note.velocity, note.channel))
            # by_tick is in difficulty order, so the highest difficulty wins
            decisions[lane][tick] = tom
    drums.notes = kept
    for pitch, start, end in tom_marker_spans(decisions):
        drums.notes.append(Note(start, end, pitch))
    notes.append("5-lane drums folded into 4-lane pro")


def _fix_drums(drums: Track, meta: dict[str, str], notes: list[str]) -> str:
    fifth = [n for n in drums.notes if n.pitch in (65, 77, 89, 101)]
    toms = any(n.pitch in TOM_MARKER.values() for n in drums.notes)
    pro = ini_mod.get_bool(meta, "pro_drums")
    five = ini_mod.get_bool(meta, "five_lane_drums") or (fifth and not toms and not pro)
    if five and not pro:
        _fold_five_lane(drums, notes)
        kind = "5lane"
    else:
        if fifth:
            drums.notes = [n for n in drums.notes if n.pitch not in (65, 77, 89, 101)]
            notes.append(f"dropped {len(fifth)} 5th-lane drum notes on a 4-lane chart")
        kind = "pro" if (toms or pro) else "4lane"
        if kind == "4lane":
            # Clone Hero's 4-lane drums are all pads; Rock Band 3 reads yellow, blue
            # and green without tom markers as cymbals on pro drums
            decisions: dict[int, dict[int, bool]] = {2: {}, 3: {}, 4: {}}
            for n in drums.notes:
                if 60 <= n.pitch <= 100 and (n.pitch - 60) % 12 in decisions:
                    decisions[(n.pitch - 60) % 12][n.start] = True
            for pitch, start, end in tom_marker_spans(decisions):
                drums.notes.append(Note(start, end, pitch))
            if any(decisions.values()):
                notes.append("4-lane drums: yellow, blue and green marked as toms")
    # mix events: one stereo drum pair
    have_start: set[int] = set()
    events = []
    for event in drums.events:
        text = event.text
        m = _MIX.match(text.strip()) if text is not None else None
        if not m:
            events.append(event)
            continue
        d = int(m.group(1))
        if d > 3:
            continue
        flags = m.group(3).lower()
        events.append(text_event(event.tick, f"[mix {d} drums0{flags}]"))
        if event.tick == 0:
            have_start.add(d)
    for d in range(4):
        if d not in have_start:
            events.append(text_event(0, f"[mix {d} drums0]"))
    drums.events = events
    return kind


def _fix_star_power(track: Track, meta: dict[str, str], notes: list[str]) -> None:
    setting = ini_mod.get_int(meta, "multiplier_note")
    if setting is None:
        setting = ini_mod.get_int(meta, "star_power_note")
    has_solo = any(n.pitch == SOLO for n in track.notes)
    has_sp = any(n.pitch == STAR_POWER for n in track.notes)
    if setting == 103 or (setting is None and has_solo and not has_sp):
        if has_solo:
            for n in track.notes:
                if n.pitch == SOLO:
                    n.pitch = STAR_POWER
            notes.append(f"{track.name}: 103 read as Star Power")


def _fill_difficulties(track: Track, notes: list[str]) -> None:
    """A difficulty with no gems gets the next one up's, as they are (no reduction):
    Rock Band 3 offers every difficulty of a part, and an empty one plays no notes.
    Gems, opens and forcing markers are copied; drums take the four pads and kick."""
    drums = track.name == "PART DRUMS"
    # offsets from a difficulty's base pitch that belong to it
    offsets = range(0, 5) if drums else range(-1, 7)
    by_d: dict[int, list[Note]] = {}
    for n in track.notes:
        for d in range(4):
            if n.pitch - (60 + 12 * d) in offsets:
                by_d.setdefault(d, []).append(n)
                break
    lowest = 0 if drums else -1  # an open note is a gem too
    has_gems = {d for d, ns in by_d.items() if any(lowest <= n.pitch - (60 + 12 * d) <= 4 for n in ns)}
    if not has_gems:
        return
    filled = []
    for d in (2, 1, 0):
        if d in has_gems:
            continue
        src = min((s for s in has_gems if s > d), default=None)
        if src is None:
            continue
        shift = 12 * (src - d)
        for n in by_d.get(src, []):
            if not drums or 0 <= n.pitch - (60 + 12 * src) <= 4:
                track.notes.append(Note(n.start, n.end, n.pitch - shift, n.velocity, n.channel))
        by_d[d] = [Note(n.start, n.end, n.pitch - shift) for n in by_d.get(src, [])]
        has_gems.add(d)
        filled.append(d)
    if filled:
        names = {0: "Easy", 1: "Medium", 2: "Hard", 3: "Expert"}
        notes.append(f"{track.name}: no notes on {', '.join(names[d] for d in sorted(filled))}, "
                     "copied from the difficulty above")


def _fix_easy_opens(track: Track) -> None:
    if not any(_plain(text) == "enhanced_opens" for _, text in track.texts()):
        return
    greens = {n.start for n in track.notes if n.pitch == 60}
    kept = []
    for n in track.notes:
        if n.pitch == 59:
            if n.start in greens:
                continue
            n.pitch = 60
        kept.append(n)
    track.notes = kept


def _phrase_split(group: list[Note], lyrics: dict[int, str]) -> list[list[Note]]:
    """A run of sung notes as phrases: a new one at every rest of a beat or
    more, then any longer than PHRASE_TARGET split at its longest rest."""
    def slide(n: Note) -> bool:
        return lyrics.get(n.start, "").startswith("+")

    def mid_word(n: Note) -> bool:
        return lyrics.get(n.start, "").endswith(("-", "="))

    def line_break(before: Note, after: Note) -> bool:
        # punctuation ends a line; a capital starts one ("I" and its forms aside)
        prev = lyrics.get(before.start, "").rstrip("#^$")
        word = lyrics.get(after.start, "").lstrip("\"'(")
        return prev.endswith((",", ".", "!", "?", ";", ":")) or (
            word[:1].isupper() and not _PRONOUN_I.match(word))

    def cap(g: list[Note]) -> list[list[Note]]:
        if max(n.end for n in g) - g[0].start <= PHRASE_TARGET:
            return [g]
        best = None
        end = g[0].end
        for i in range(1, len(g)):
            rest = g[i].start - end
            end = max(end, g[i].end)
            if rest < PHRASE_MIN_SPLIT or slide(g[i]):
                continue
            # a word's end, then a line's, then the longer rest, then the middle
            key = (not mid_word(g[i - 1]), line_break(g[i - 1], g[i]), rest, -abs(2 * i - len(g)))
            if best is None or key > best[0]:
                best = (key, i)
        if best is None:
            return [g]
        return cap(g[:best[1]]) + cap(g[best[1]:])

    out: list[list[Note]] = []
    run = [group[0]]
    end = group[0].end
    for n in group[1:]:
        if n.start - end >= PHRASE_BREAK and not slide(n):
            out += cap(run)
            run = []
        run.append(n)
        end = max(end, n.end)
    return out + cap(run)


def _fix_vocal_phrases(track: Track, notes: list[str]) -> None:
    sung = sorted((n for n in track.notes if n.pitch in SUNG), key=lambda n: (n.start, n.end))
    if not sung:
        return
    lyrics = {e.tick: e.text.strip() for e in track.events if e.meta_type == META_LYRIC and e.text}
    present = [p for p in PHRASES if any(n.pitch == p for n in track.notes)]
    # 106 alone is a chart's only phrasing; with 105 it is the second player's,
    # rebuilt the same way when it needs it
    rebuilt_any = False
    for pitch in present or [PHRASES[0]]:
        phrases = sorted((n for n in track.notes if n.pitch == pitch), key=lambda n: n.start)
        owner: list[Note | None] = []
        for n in sung:
            owner.append(next((p for p in phrases if p.start <= n.start < p.end), None))
        bad = []
        for p in phrases:
            inside = [n for n, o in zip(sung, owner) if o is p]
            end = inside[0].end if inside else 0
            long_rest = False
            for n in inside[1:]:
                long_rest |= n.start - end >= PHRASE_MAX_REST
                end = max(end, n.end)
            if inside and (long_rest or p.end - p.start > PHRASE_MAX_LENGTH):
                bad.append(p)
        loose = sum(o is None for o in owner)
        if not bad and not loose:
            continue
        bad_ids = {id(p) for p in bad}
        # runs of sung notes that need phrases: those of each bad phrase, and
        # loose notes with no phrased note between them
        runs: list[list[Note]] = []
        last_key = object()
        for n, o in zip(sung, owner):
            key = o if id(o) in bad_ids else (None if o is None else False)
            if key is False:
                last_key = False
                continue
            if key is last_key and runs:
                runs[-1].append(n)
            else:
                runs.append([n])
            last_key = key
        made = [g for run in runs for g in _phrase_split(run, lyrics)]
        kept = [p for p in phrases if id(p) not in bad_ids]
        new = [Note(g[0].start, max(n.end for n in g), pitch) for g in made]
        # a loose run's last phrase stops where the next phrase starts
        starts = sorted(p.start for p in kept + new)
        for p in new:
            later = [s for s in starts if s > p.start]
            if later and p.end > later[0]:
                p.end = max(p.start + 1, later[0])
        track.notes = [n for n in track.notes if n.pitch != pitch] + kept + new
        what = []
        if bad:
            what.append(f"{len(bad)} phrase(s) spanning several lines")
        if loose:
            what.append(f"{loose} sung note(s) outside every phrase")
        notes.append(f"{track.name}: {' and '.join(what)} given {len(new)} phrase(s) (note {pitch})")
        rebuilt_any = True
    if not rebuilt_any:
        return
    # Star Power: the phrases holding a note it covered, exactly
    star = [n for n in track.notes if n.pitch == STAR_POWER]
    if not star:
        return
    pitch = present[0] if present else PHRASES[0]
    phrases = sorted((n for n in track.notes if n.pitch == pitch), key=lambda n: n.start)
    lit = [p for p in phrases
           if any(p.start <= n.start < p.end and any(s.start <= n.start < s.end for s in star) for n in sung)]
    track.notes = [n for n in track.notes if n.pitch != STAR_POWER] + [Note(p.start, p.end, STAR_POWER)
                                                                         for p in lit]
    notes.append(f"{track.name}: Star Power set on {len(lit)} phrase(s) ({len(star)} before)")


# meta events that set a track up rather than happen in the music: they stay at
# tick 0 when the lead-in moves everything else (text ones only when they're one
# of _SETUP_TEXT)
_SETUP_META = (0x00, 0x02, 0x04, 0x20, 0x21, 0x54, 0x59, 0x7F)
_SETUP_TEXT = re.compile(r"^\[?\s*(mix[ _]\d[ _]drums\d\w*|enhanced_opens|enable_chart_dynamics)\s*\]?$",
                         re.IGNORECASE)


def _stays_at_zero(event) -> bool:
    if event.tick != 0 or not event.is_meta:
        return False
    if event.meta_type in _SETUP_META:
        return True
    if event.meta_type == META_TEXT:
        return bool(_SETUP_TEXT.match((event.text or "").strip()))
    return False  # lyrics, markers, cues and other text happen in the music


def _insert_lead_in(midi: Midi, tempo_track: Track, ticks: int) -> None:
    for event in tempo_track.events:
        if event.tick > 0:
            event.tick += ticks
    for track in midi.tracks:
        if track is tempo_track:
            continue
        for note in track.notes:
            note.start += ticks
            note.end += ticks
        for event in track.events:
            if not _stays_at_zero(event):
                event.tick += ticks


def _fix_events(events: Track, parts: list[Track], first_tick: int, end_tick: int,
                sigs, notes: list[str]) -> None:
    kept = []
    music_start = None
    coda = None
    for event in events.events:
        text = event.text
        if text is None:
            kept.append(event)
            continue
        plain = _plain(text)
        if plain == "end":
            continue
        if plain == "music_start":
            if music_start is None:
                music_start = event.tick
            continue
        if plain == "coda":
            if coda is None:
                coda = event.tick
            continue
        m = _SECTION.match(text.strip())
        if m:
            slug = _slug(m.group(1))
            if slug:
                kept.append(text_event(event.tick, f"[prc_{slug}]"))
            continue
        if event.meta_type == META_LYRIC:
            continue  # lyrics belong on PART VOCALS
        kept.append(text_event(event.tick, text.strip()) if event.meta_type != META_TEXT else event)
    if music_start is None:
        bar2 = bar_ticks(TPQ, sigs[0][1], sigs[0][2])
        if len(sigs) > 1 and sigs[1][0] < bar2:
            bar2 = sigs[1][0]
        music_start = bar2 if bar2 <= first_tick else 0
    kept.append(text_event(music_start, "[music_start]"))
    if coda is not None:
        if _has_big_rock_ending(parts, coda):
            kept.append(text_event(coda, "[coda]"))
        else:
            notes.append("[coda] dropped: no Big Rock Ending after it")
    kept.append(text_event(end_tick, "[end]"))
    events.events = kept


def _has_big_rock_ending(parts: list[Track], coda: int) -> bool:
    for track in parts:
        fills = [n for n in track.notes if n.pitch in FILLS and n.start >= coda]
        if not fills:
            continue
        fill_end = max(n.end for n in fills)
        if any(60 <= n.pitch <= 100 and n.start >= fill_end for n in track.notes):
            return True
    return False


def _beat_track(sigs, end_tick: int) -> Track:
    beat = Track(name="BEAT")
    for tick, downbeat in beat_grid(TPQ, sigs, end_tick):
        beat.notes.append(Note(tick, tick + 120 if tick + 120 < end_tick else max(tick + 1, end_tick - 1), 12 if downbeat else 13))
    fix_overlaps(beat)
    return beat


# --- the song milo ------------------------------------------------------------


def _song_milo(name: str, kept: dict[str, Track], tempo_track: Track, end_tick: int, info: dict,
               seed: str, notes: list[str]) -> bytes | None:
    """The song milo holding kept["VENUE"] (and the moods) as its song.anim; None, with a
    note, when it can't be built."""
    try:
        stats = info.get("stats") or venue_gen.load_stats()
        song = info.get("song") or venue_gen.Song(kept, tempo_track, end_tick)
        venue = info.get("venue")
        pads = {venue_gen._tick(sh.start): sh.name for sh in venue.shots if sh.directed} if venue else None

        def playing(a: int, b: int) -> str:
            return song.playing(a / TPQ, b / TPQ, parts="bdgkv")

        milo, keys = venue_milo.build(name, kept, tempo_track, end_tick, seed=seed, stats=stats,
                                      pads=pads, playing=playing)
    except Exception as exc:  # noqa: BLE001
        notes.append(f"song milo: not built, the VENUE stays in the MIDI ({type(exc).__name__}: {exc})")
        return None
    notes.append(
        f"song milo: the VENUE compiled into song.anim ({len(keys['shot_bg'])} shot_bg keys, "
        f"{len(keys['lightpreset'])} lighting, {len(keys['postproc'])} post-proc keys) and taken "
        f"out of the MIDI")
    return milo


# --- the whole fix -----------------------------------------------------------


def fix_midi(
    source: bytes | Midi,
    meta: dict[str, str] | None = None,
    *,
    delay_ms: float = 0.0,
    audio_length_ms: float | None = None,
    min_lead_in_ms: float = MIN_LEAD_IN_MS,
    keep_venue: bool = True,
    generate_venue: bool = True,
    song_milo_name: str | None = None,
) -> FixedMidi:
    """Fix a notes.mid (bytes) or chart.py's Midi for Rock Band 3.

    meta: the song.ini (pro_drums, five_lane_drums, multiplier_note).
    delay_ms: ini.delay_ms(...): how much later than the audio the notes play.
    audio_length_ms: the longest stem's length as decoded (before any shift),
        to keep the song going to the audio's end; None to end after the notes.
    generate_venue: venue_gen's venue, performer and crowd moods where the chart has none.
    song_milo_name: the song's shortname, to compile its venue into FixedMidi.milo (the song
        milo's dir is named for the song) and take the VENUE out of the MIDI; None keeps the
        VENUE in the MIDI and makes no milo.
    Raises ValueError when the file has no part Rock Band 3 can play.
    """
    meta = meta or {}
    midi = parse(source) if isinstance(source, (bytes, bytearray)) else copy.deepcopy(source)
    notes: list[str] = []
    _rescale(midi)

    tempo_track = _tempo_track(midi)
    kept: dict[str, Track] = {}
    dropped: list[str] = []
    for index, track in enumerate(midi.tracks):
        key = _track_key(track)
        track.events = [e for e in track.events if not _is_tempo_event(e)]
        if key in KEPT and (key != "VENUE" or keep_venue):
            if key in kept:
                dropped.append(f"{track.name} (a second one)")
                continue
            track.name = key
            kept[key] = track
        elif index == 0 and not track.notes:
            continue  # the tempo track
        elif track.name or track.notes:
            dropped.append(track.name or f"track {index}")
    if "PART VOCALS" not in kept and "HARM1" in kept and kept["HARM1"].notes:
        vocals = copy.deepcopy(kept["HARM1"])
        vocals.name = "PART VOCALS"
        kept["PART VOCALS"] = vocals
        notes.append("PART VOCALS copied from HARM1")

    drum_kind = None
    if "PART DRUMS" in kept:
        drum_kind = _fix_drums(kept["PART DRUMS"], meta, notes)
    if "PART VOCALS" in kept:
        _fix_vocal_phrases(kept["PART VOCALS"], notes)
    for name in FIVE_FRET:
        if name in kept:
            _fix_star_power(kept[name], meta, notes)
    for name in FIVE_FRET + ("PART DRUMS",):
        if name in kept:
            _fill_difficulties(kept[name], notes)
    for name in OPEN_TAP_PARTS:
        if name in kept:
            _fix_easy_opens(kept[name])

    parts = [kept[n] for n in INSTRUMENT_TRACKS if n in kept]
    playable = [t for t in parts if t.name != "PART VOCALS" and not t.name.startswith("HARM") and _gem_notes(t)]
    vocal_notes = "PART VOCALS" in kept and any(36 <= n.pitch <= 84 for n in kept["PART VOCALS"].notes)
    if not playable and not vocal_notes:
        raise ValueError("the chart has no part Rock Band 3 can play")
    all_notes = [n for t in parts for n in t.notes]
    if not all_notes:
        raise ValueError("the chart has no notes")

    # lead-in
    tempo = TempoMap.from_track(TPQ, tempo_track)
    sigs = time_signatures(tempo_track)
    first_tick = min(n.start for n in all_notes)
    lead_ticks = 0
    first_ms = tempo.ms(first_tick)
    if first_ms < min_lead_in_ms:
        bar = bar_ticks(TPQ, sigs[0][1], sigs[0][2])
        bar_ms = bar * tempo.tempo_at(0) / TPQ / 1000.0
        bars = math.ceil((min_lead_in_ms - first_ms) / bar_ms - 1e-9)
        lead_ticks = bars * bar
        _insert_lead_in(Midi(TPQ, [tempo_track] + list(kept.values())), tempo_track, lead_ticks)
        tempo = TempoMap.from_track(TPQ, tempo_track)
        sigs = time_signatures(tempo_track)
        notes.append(f"{bars} bar(s) of lead-in put before the chart")
    lead_in_ms = lead_ticks * tempo.tempo_at(0) / TPQ / 1000.0
    audio_shift_ms = lead_in_ms - delay_ms

    for track in kept.values():
        fix_overlaps(track)

    # [end]
    all_notes = [n for t in parts for n in t.notes]
    first_tick = min(n.start for n in all_notes)
    last_end = max(n.end for n in all_notes)
    desired = last_end + END_PAD_TICKS
    events = kept.get("EVENTS")
    if events is None:
        events = Track(name="EVENTS")
        kept["EVENTS"] = events
    for tick, text in events.texts():
        if _plain(text) == "end" and tick > desired:
            desired = tick
    if audio_length_ms is not None:
        audio_end = tempo.tick(audio_length_ms + audio_shift_ms)
        desired = max(desired, math.ceil(audio_end))
    end_tick = next_beat(TPQ, sigs, desired)
    # a broken tempo map or tick can make a song of days; refused before BEAT is made
    if tempo.ms(end_tick) > MAX_SONG_MS:
        raise ValueError(f"the chart runs {tempo.ms(end_tick) / 3_600_000:.1f} hours (more than "
                         f"{MAX_SONG_MS // 3_600_000}): its notes or tempos are broken")
    if beat_count(TPQ, sigs, end_tick) > MAX_BEATS:
        raise ValueError("the chart's tempo map is broken (too many beats)")
    _fix_events(events, parts, first_tick, end_tick, sigs, notes)
    beat = _beat_track(sigs, end_tick)

    tempo_track.name = None

    def assemble() -> Midi:
        return Midi(TPQ, [tempo_track] + [kept[n] for n in KEPT if n in kept and n not in ("EVENTS", "VENUE")]
                    + [kept["EVENTS"]] + ([kept["VENUE"]] if "VENUE" in kept else []) + [beat])

    data = serialize(assemble())
    # seeded from the chart as fixed so far: a song always gets the same venue
    seed = hashlib.sha256(data).hexdigest()[:20]
    info: dict = {}
    if generate_venue:
        venue_gen.generate(kept, tempo_track, end_tick, notes, seed=seed, out=info)
    # after the seed: a song's venue doesn't depend on the animation notes
    if "PART DRUMS" in kept:
        done = drum_anim.generate(kept["PART DRUMS"], tempo, [n.start for n in beat.notes], TPQ)
        if done:
            notes.append(done)
    for name in fret_anim.HOME:
        if name in kept:
            done = fret_anim.generate(kept[name], tempo, TPQ)
            if done:
                notes.append(done)
    data = serialize(assemble())
    milo = None
    if song_milo_name is not None and venue_gen.venue_has_cue(kept.get("VENUE")):
        milo = _song_milo(song_milo_name, kept, tempo_track, end_tick, info, seed, notes)
        if milo is not None:
            del kept["VENUE"]
            data = serialize(assemble())

    has = {}
    for name, dta_name in DTA_PART.items():
        track = kept.get(name)
        if name == "PART VOCALS":
            has[dta_name] = bool(vocal_notes)
        else:
            has[dta_name] = bool(track is not None and _gem_notes(track))
    harm2 = "HARM2" in kept and any(36 <= n.pitch <= 84 for n in kept["HARM2"].notes)
    harm3 = "HARM3" in kept and any(36 <= n.pitch <= 84 for n in kept["HARM3"].notes)
    vocal_parts = 0 if not vocal_notes else (3 if harm2 and harm3 else 2 if harm2 else 1)
    # songs.dta's solo list: the parts with solo markers, and vocal_percussion (Rock
    # Band's word for it) when the vocals have percussion notes, which count as a solo
    solos = [DTA_PART[n] for n in ("PART GUITAR", "PART BASS", "PART DRUMS", "PART KEYS")
             if n in kept and any(note.pitch == SOLO for note in kept[n].notes)]
    if vocal_notes and any(note.pitch in VOCAL_PERCUSSION for note in kept["PART VOCALS"].notes):
        solos.append("vocal_percussion")
    end_ms = tempo.ms(end_tick)
    beats = end_tick / TPQ
    return FixedMidi(
        data=data,
        song_length_ms=round(end_ms),
        audio_shift_ms=audio_shift_ms,
        lead_in_ms=lead_in_ms,
        delay_ms=delay_ms,
        parts=has,
        vocal_parts=vocal_parts,
        solos=solos,
        first_note_ms=tempo.ms(first_tick),
        last_note_ms=tempo.ms(last_end),
        average_bpm=beats / (end_ms / 60000.0) if end_ms > 0 else 120.0,
        drum_kind=drum_kind,
        dropped_tracks=dropped,
        notes=notes,
        milo=milo,
    )
