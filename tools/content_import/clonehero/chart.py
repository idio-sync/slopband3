"""notes.chart -> standard MIDI, in Rock Band's track layout (pure stdlib).

Written from TheNathannator's GuitarGame_ChartFormats docs (CC0): the .chart
core format, 5-Fret Guitar, Drums and Lyrics pages, and the .mid/Rock Band
pages for where each thing goes in a MIDI file.

What becomes what (the MIDI is written at 480 ticks per quarter; .chart ticks
are rescaled with the tempo map kept, so every time is the same):

- [SyncTrack] `B` (milli-BPM) -> tempo, `TS n [log2 d]` -> time signature.
  `A` anchors are editor-only and ignored.
- [Events]: `section x` / `prc_x` -> EVENTS `[section x]` / `[prc_x]`
  (midi_fix turns both into Rock Band practice sections), `end`, `coda` and
  the rest bracketed as they are. `lyric`/`phrase_start`/`phrase_end` are
  read (ChartConversion.lyrics) but not written: .chart lyrics have no
  pitches, so they make no vocal part.
- Single -> PART GUITAR, DoubleBass (or SingleBass when it's missing) ->
  PART BASS, Keyboard -> PART KEYS, Drums -> PART DRUMS. DoubleGuitar,
  DoubleRhythm and the GHL tracks have no Rock Band 3 part and are skipped.
- Guitar/bass/keys frets 0-4 -> the difficulty's gems (60/72/84/96 + lane).
  Open (N 7) -> 71/83/95 on Medium/Hard/Expert with `[ENHANCED_OPENS]` at the
  start of the track (src/Hooks/open_tap_model.h reads no open notes on Easy,
  so an Easy open becomes a green gem; on PART KEYS opens are green gems too).
- HOPOs: Clone Hero's intended state per note is its natural HOPO rule (a
  single note within the threshold of the previous note, not on a lane the
  previous note had; open notes a lane of their own) flipped by N 5. Rock
  Band's own rule (GameGemList::WillBeNoStrum, the same rule over the
  rescaled ticks and the DTA's hopo_threshold) is run too, and where the two
  differ the note gets the difficulty's force HOPO (base+5) or force strum
  (base+6) marker. PART KEYS has no forcing in Rock Band and gets none.
- Taps (N 6, which beat N 5): note 104 where every difficulty with a note on
  that tick taps it, since note 104 marks every difficulty; otherwise Phase
  Shift's per-difficulty tap sysex (F0 08 50 53 00 00 <d> 04 01/00 F7). An
  open note isn't also a tap (it is made a HOPO instead).
- Drums: N 0 kick, 1-4 pads (60/72/84/96 + lane), N 32 2x kick -> 95 on
  Expert. .chart marks cymbals (N 66-68 yellow/blue/green) and toms are the
  default, while Rock Band marks toms: every yellow/blue/green note without
  its cymbal flag gets a tom marker (110/111/112). A 5-lane chart
  (`five_lane_drums`, or N 5 notes without cymbal flags) is folded into
  4-lane pro as the docs suggest: yellow -> yellow cymbal, blue -> blue tom,
  orange -> green cymbal, green -> green tom, orange+green -> green cymbal +
  blue tom. Tom markers are shared by all difficulties; where difficulties
  disagree on a tick the highest one wins.
- S 2 Star Power -> 116, E solo/soloend -> 103 (soloend's tick included),
  drums S 64 activation phrase -> fills 120-124 (its last tick included),
  S 65/66 roll lanes -> 126/127. These Rock Band markers are shared by all
  difficulties, so they come from the highest difficulty that has any.
- Drum `mix` local events (any difficulty) -> `[mix <d> drums<c><flags>]`.
  Other local events of the highest difficulty pass through bracketed.

[Song] `Offset` (seconds) is returned as ChartConversion.offset_seconds and
not applied to the MIDI; see ini.delay_ms for its meaning.
"""
from __future__ import annotations

from dataclasses import dataclass, field
import re

from . import ini as ini_mod
from .midi import (
    MAX_TEMPO,
    Midi,
    Note,
    Track,
    fix_overlaps,
    phase_shift_sysex,
    rescaled_tempos,
    tempo_event,
    text_event,
    time_signature_event,
)

TPQ = 480
SHORT_NOTE = 60  # length of a gem with no sustain, and the longest marker per note
OPEN_LANE = 1 << 5

DIFFICULTIES = {"easy": 0, "medium": 1, "hard": 2, "expert": 3}
FIVE_FRET_TRACKS = {"single": "PART GUITAR", "doublebass": "PART BASS", "keyboard": "PART KEYS"}
FALLBACK_TRACKS = {"singlebass": "PART BASS"}
DRUM_TRACKS = {"drums": "PART DRUMS"}

OPEN_PITCH = {1: 71, 2: 83, 3: 95}
TAP_NOTE = 104
STAR_POWER = 116
SOLO = 103
FILLS = (120, 121, 122, 123, 124)
ROLL_SINGLE = 126
ROLL_DOUBLE = 127
TOM_MARKER = {2: 110, 3: 111, 4: 112}
DOUBLE_KICK = 95
SYSEX_TAP = 0x04


def base_pitch(difficulty: int) -> int:
    return 60 + 12 * difficulty


@dataclass
class ChartFile:
    resolution: int
    song: dict[str, str] = field(default_factory=dict)
    sync: list[tuple[int, str, list[str]]] = field(default_factory=list)
    events: list[tuple[int, str]] = field(default_factory=list)
    # instrument sections by name as written: (tick, type code, values)
    sections: dict[str, list[tuple[int, str, list[str]]]] = field(default_factory=dict)


@dataclass
class ChartConversion:
    midi: Midi
    resolution: int
    offset_seconds: float
    metadata: dict[str, str]           # the [Song] block as song.ini keys
    hopo_threshold: int                # Rock Band ticks (480) the forcing was worked out for
    lyrics: list[tuple[int, str]] = field(default_factory=list)  # 480-tick lyric/phrase events
    stats: dict[str, dict[str, int]] = field(default_factory=dict)
    skipped_sections: list[str] = field(default_factory=list)
    drum_kind: str | None = None       # "4lane", "pro", "5lane" or None


# --- parsing -----------------------------------------------------------------

_SECTION = re.compile(r"^\s*\[(.+?)\]\s*$")
# ticks past ten digits (days of song at any resolution) are no chart's: such a line is skipped
_EVENT = re.compile(r"^\s*(\d{1,10})\s*=\s*([A-Za-z]+)\s*(.*?)\s*$")
_NAMED = re.compile(r"^\s*([^=]+?)\s*=\s*(.*?)\s*$")


def _unquote(value: str) -> str:
    value = value.strip()
    if len(value) >= 2 and value[0] == '"' and value[-1] == '"':
        return value[1:-1]
    if value.startswith('"'):
        return value[1:]
    return value


def parse_chart(data: bytes) -> ChartFile:
    text = ini_mod.decode_text(data)
    chart = ChartFile(resolution=192)
    current: str | None = None
    lines = text.replace("\x00", "").splitlines()
    for raw in lines:
        line = raw.strip().lstrip("﻿")
        if not line or line in ("{", "}"):
            continue
        m = _SECTION.match(line)
        if m:
            current = m.group(1).strip()
            continue
        if current is None:
            continue
        lowered = current.lower()
        if lowered == "song":
            nm = _NAMED.match(line)
            if nm:
                chart.song[nm.group(1)] = _unquote(nm.group(2))
            continue
        em = _EVENT.match(line)
        if not em:
            continue
        tick = int(em.group(1))
        code = em.group(2).upper()
        rest = em.group(3)
        if lowered == "synctrack":
            chart.sync.append((tick, code, rest.split()))
        elif lowered == "events":
            if code == "E":
                chart.events.append((tick, _unquote(rest)))
        else:
            values = [_unquote(rest)] if code == "E" else rest.split()
            chart.sections.setdefault(current, []).append((tick, code, values))
    resolution = ini_mod.get_int({k.lower(): v for k, v in chart.song.items()}, "resolution", 192)
    chart.resolution = resolution if resolution and resolution > 0 else 192
    for events in chart.sections.values():
        events.sort(key=lambda e: e[0])
    chart.sync.sort(key=lambda e: e[0])
    chart.events.sort(key=lambda e: e[0])
    return chart


def _split_section(name: str) -> tuple[int, str] | None:
    lowered = name.lower()
    for diff, index in DIFFICULTIES.items():
        if lowered.startswith(diff):
            return index, lowered[len(diff):]
    return None


# --- conversion --------------------------------------------------------------


class _Scale:
    def __init__(self, resolution: int):
        self.resolution = resolution

    def __call__(self, tick: int) -> int:
        return (tick * TPQ * 2 + self.resolution) // (2 * self.resolution)


def _int(values: list[str], index: int, default: int = 0) -> int:
    try:
        return int(values[index])
    except (IndexError, ValueError):
        return default


def _marker_len(gap: int | None) -> int:
    if gap is None:
        return SHORT_NOTE
    return max(1, min(SHORT_NOTE, gap // 2))


def _gaps(ticks: list[int]) -> dict[int, int | None]:
    ordered = sorted(set(ticks))
    return {t: (ordered[i + 1] - t if i + 1 < len(ordered) else None) for i, t in enumerate(ordered)}


def _tempo_track(chart: ChartFile, scale: _Scale) -> Track:
    track = Track()
    tempos: dict[int, int] = {}
    sigs: dict[int, tuple[int, int]] = {}
    source_tempos: dict[int, int] = {}  # at the chart's own ticks
    for tick, code, values in chart.sync:
        if code == "B":
            milli_bpm = _int(values, 0)
            if milli_bpm > 0:
                source_tempos[tick] = max(1, min(MAX_TEMPO, round(60_000_000_000 / milli_bpm)))
        elif code == "TS":
            numerator = _int(values, 0, 4)
            exponent = _int(values, 1, 2) if len(values) > 1 else 2
            if numerator > 0:
                sigs[scale(tick)] = (min(numerator, 255), max(0, min(exponent, 6)))
    # each change keeps its time at 480 ticks, though its tick is rounded
    tempos.update(rescaled_tempos(sorted(source_tempos.items()), scale.resolution, TPQ, scale))
    tempos.setdefault(0, 500_000)
    sigs.setdefault(0, (4, 2))
    for tick, tempo in sorted(tempos.items()):
        track.events.append(tempo_event(tick, tempo))
    for tick, (numerator, exponent) in sorted(sigs.items()):
        track.events.append(time_signature_event(tick, numerator, exponent))
    return track


def _bracket(text: str) -> str:
    text = text.strip()
    return text if text.startswith("[") else f"[{text}]"


_MIX = re.compile(r"^\[?mix[ _](\d)[ _]drums(\d)(\w*)\]?$", re.IGNORECASE)


def _mix_event(text: str) -> str | None:
    m = _MIX.match(text.strip())
    if not m:
        return None
    return f"[mix {m.group(1)} drums{m.group(2)}{m.group(3).lower()}]"


def _events_track(chart: ChartFile, scale: _Scale) -> tuple[Track, list[tuple[int, str]]]:
    track = Track(name="EVENTS")
    lyrics: list[tuple[int, str]] = []
    for tick, text in chart.events:
        text = text.strip()
        if not text:
            continue
        lowered = text.lower().strip("[]")
        if lowered.startswith("lyric ") or lowered in ("phrase_start", "phrase_end") or lowered == "lyric":
            lyrics.append((scale(tick), text))
            continue
        track.events.append(text_event(scale(tick), _bracket(text)))
    return track, lyrics


@dataclass
class _Group:
    tick: int
    frets: dict[int, int] = field(default_factory=dict)  # lane -> length
    open_len: int | None = None
    force: bool = False
    tap: bool = False


def _five_fret_groups(events: list[tuple[int, str, list[str]]]) -> list[_Group]:
    groups: dict[int, _Group] = {}
    for tick, code, values in events:
        if code != "N":
            continue
        kind, length = _int(values, 0, -1), max(0, _int(values, 1))
        g = groups.setdefault(tick, _Group(tick))
        if 0 <= kind <= 4:
            g.frets[kind] = max(length, g.frets.get(kind, 0))
        elif kind == 7:
            g.open_len = max(length, g.open_len or 0)
        elif kind == 5:
            g.force = True
        elif kind == 6:
            g.tap = True
    return [g for _, g in sorted(groups.items()) if g.frets or g.open_len is not None]


def _phrases(events, code: str, kinds: tuple[int, ...]) -> list[tuple[int, int, int]]:
    out = []
    for tick, c, values in events:
        if c == code and _int(values, 0, -1) in kinds:
            out.append((tick, _int(values, 0), max(0, _int(values, 1))))
    return out


def _solos(events) -> list[tuple[int, int]]:
    """(start, end) chart ticks of solo/soloend, soloend's tick included."""
    spans = []
    start = None
    last = 0
    for tick, code, values in events:
        last = max(last, tick)
        if code != "E":
            continue
        text = values[0].strip().strip("[]").lower() if values else ""
        if text == "solo" and start is None:
            start = tick
        elif text == "soloend" and start is not None:
            spans.append((start, tick))
            start = None
    if start is not None:
        spans.append((start, last))
    return spans


def _add_span(track: Track, start: int, end: int, pitch: int, velocity: int = 100) -> None:
    track.notes.append(_note(start, max(end, start + 1), pitch, velocity))


def _note(start: int, end: int, pitch: int, velocity: int = 100) -> Note:
    return Note(start, max(end, start + 1), pitch, velocity)


def _rb_natural(prev, lanes: int, tick: int, threshold: int) -> bool:
    """GameGemList::WillBeNoStrum as open_tap_model.h has it."""
    if prev is None:
        return False
    prev_tick, prev_lanes = prev
    if tick - prev_tick > threshold:
        return False
    return not (lanes & prev_lanes) and bin(lanes).count("1") == 1


def _convert_five_fret(
    name: str,
    by_difficulty: dict[int, list[tuple[int, str, list[str]]]],
    scale: _Scale,
    ch_threshold: int,
    rb_threshold: int,
) -> tuple[Track, dict[str, int]]:
    track = Track(name=name)
    keys = name == "PART KEYS"
    stats = {"notes": 0, "opens": 0, "taps": 0, "forced": 0, "force_hopo": 0, "force_strum": 0,
             "tap_note_spans": 0, "tap_sysex_spans": 0, "easy_opens_as_green": 0}
    any_open = False
    gem_ticks: dict[int, set[int]] = {}
    taps: dict[int, set[int]] = {}
    for d, events in sorted(by_difficulty.items()):
        base = base_pitch(d)
        groups = _five_fret_groups(events)
        ticks480 = [scale(g.tick) for g in groups]
        gaps = _gaps(ticks480)
        gem_ticks[d] = set(ticks480)
        taps[d] = set()
        prev_ch = None
        prev_rb = None
        for g, t in zip(groups, ticks480):
            stats["notes"] += 1
            is_open = not g.frets
            ch_lanes = OPEN_LANE if is_open else sum(1 << lane for lane in g.frets)
            if is_open:
                stats["opens"] += 1
            if g.force:
                stats["forced"] += 1
            # what Clone Hero plays
            natural = (
                prev_ch is not None
                and g.tick - prev_ch[0] <= ch_threshold
                and bin(ch_lanes).count("1") == 1
                and not (ch_lanes & prev_ch[1])
            )
            tap = g.tap and not is_open
            intended_hopo = True if (g.tap and is_open) else (natural != g.force)
            # the gems
            open_as_note = is_open and d >= 1 and not keys
            if is_open:
                end = t + (scale(g.tick + g.open_len) - t if g.open_len else SHORT_NOTE)
                if open_as_note:
                    track.notes.append(_note(t, end, OPEN_PITCH[d]))
                    any_open = True
                else:
                    track.notes.append(_note(t, end, base))
                    if d == 0 and not keys:
                        stats["easy_opens_as_green"] += 1
            for lane, length in sorted(g.frets.items()):
                end = t + (scale(g.tick + length) - t if length else SHORT_NOTE)
                track.notes.append(_note(t, end, base + lane))
            rb_lanes = OPEN_LANE if open_as_note else (1 if is_open else ch_lanes)
            if tap:
                taps[d].add(t)
                stats["taps"] += 1
            elif not keys:
                rb_hopo = _rb_natural(prev_rb, rb_lanes, t, rb_threshold)
                if intended_hopo != rb_hopo:
                    span = _marker_len(gaps[t])
                    if intended_hopo:
                        track.notes.append(_note(t, t + span, base + 5))
                        stats["force_hopo"] += 1
                    else:
                        track.notes.append(_note(t, t + span, base + 6))
                        stats["force_strum"] += 1
            prev_ch = (g.tick, ch_lanes)
            prev_rb = (t, rb_lanes)
    if any_open:
        track.events.append(text_event(0, "[ENHANCED_OPENS]"))
    # taps: note 104 where every difficulty with a gem there taps it
    all_ticks = sorted(set().union(*gem_ticks.values())) if gem_ticks else []
    gaps_all = _gaps(all_ticks)
    for t in sorted(set().union(*taps.values()) if taps else ()):
        with_gem = [d for d in gem_ticks if t in gem_ticks[d]]
        span = _marker_len(gaps_all.get(t))
        if all(t in taps[d] for d in with_gem):
            track.notes.append(_note(t, t + span, TAP_NOTE))
            stats["tap_note_spans"] += 1
        else:
            for d in with_gem:
                if t in taps[d]:
                    track.events.append(phase_shift_sysex(t, d, SYSEX_TAP, True))
                    track.events.append(phase_shift_sysex(t + span, d, SYSEX_TAP, False))
                    stats["tap_sysex_spans"] += 1
    _shared_markers(track, by_difficulty, scale, drums=False)
    fix_overlaps(track)
    return track, stats


def _highest(by_difficulty, predicate):
    for d in sorted(by_difficulty, reverse=True):
        found = predicate(by_difficulty[d])
        if found:
            return d, found
    return None, []


def _shared_markers(track: Track, by_difficulty, scale: _Scale, *, drums: bool) -> None:
    """Star Power, solos, fills, rolls and local text events, which Rock Band
    shares across difficulties: from the highest difficulty that has them."""
    _, star = _highest(by_difficulty, lambda ev: _phrases(ev, "S", (2,)))
    for tick, _, length in star:
        _add_span(track, scale(tick), scale(tick + length), STAR_POWER)
    _, solos = _highest(by_difficulty, _solos)
    for start, end in solos:
        _add_span(track, scale(start), scale(end) + 1, SOLO)
    if drums:
        _, fills = _highest(by_difficulty, lambda ev: _phrases(ev, "S", (64,)))
        for tick, _, length in fills:
            for pitch in FILLS:
                _add_span(track, scale(tick), scale(tick + length) + 1, pitch)
        _, rolls = _highest(by_difficulty, lambda ev: _phrases(ev, "S", (65, 66)))
        for tick, kind, length in rolls:
            _add_span(track, scale(tick), scale(tick + length), ROLL_SINGLE if kind == 65 else ROLL_DOUBLE)
    # local text events
    seen_mix = set()
    top = max(by_difficulty) if by_difficulty else None
    for d, events in sorted(by_difficulty.items()):
        for tick, code, values in events:
            if code != "E" or not values:
                continue
            text = values[0].strip()
            lowered = text.strip("[]").lower()
            if lowered in ("solo", "soloend", "enhanced_opens"):
                continue
            mix = _mix_event(text)
            if mix is not None:
                if drums and (tick, mix) not in seen_mix:
                    seen_mix.add((tick, mix))
                    track.events.append(text_event(scale(tick), mix))
                continue
            if d == top and text:
                track.events.append(text_event(scale(tick), _bracket(text)))


def tom_marker_spans(decisions: dict[int, dict[int, bool]]) -> list[tuple[int, int, int]]:
    """Tom marker notes (pitch, start, end) from {lane 2-4: {tick: is tom}}:
    one span per run of tom ticks in a lane, ending before the lane's next
    (cymbal) note."""
    spans = []
    for lane, ticks in sorted(decisions.items()):
        ordered = sorted(ticks)
        run_start = None
        for i, t in enumerate(ordered):
            if not ticks[t]:
                continue
            if run_start is None:
                run_start = t
            nxt = ordered[i + 1] if i + 1 < len(ordered) else None
            if nxt is None or not ticks[nxt]:
                spans.append((TOM_MARKER[lane], run_start, t + _marker_len(nxt - t if nxt is not None else None)))
                run_start = None
    return spans


def _drum_kind(sections: dict[int, list], meta: dict[str, str]) -> str:
    if ini_mod.get_bool(meta, "pro_drums"):
        return "pro"
    if ini_mod.get_bool(meta, "five_lane_drums"):
        return "5lane"
    cymbals = five = False
    for events in sections.values():
        for _, code, values in events:
            if code != "N":
                continue
            kind = _int(values, 0, -1)
            if kind in (66, 67, 68):
                cymbals = True
            elif kind == 5:
                five = True
    if cymbals:
        return "pro"
    if five:
        return "5lane"
    return "4lane"


def _convert_drums(
    by_difficulty: dict[int, list[tuple[int, str, list[str]]]],
    scale: _Scale,
    kind: str,
) -> tuple[Track, dict[str, int]]:
    track = Track(name="PART DRUMS")
    stats = {"notes": 0, "toms": 0, "cymbals": 0, "double_kicks": 0, "tom_marker_spans": 0}
    decisions: dict[int, dict[int, bool]] = {2: {}, 3: {}, 4: {}}  # lane -> tick -> is tom
    for d, events in sorted(by_difficulty.items()):
        base = base_pitch(d)
        pads: dict[int, set[int]] = {}
        flags: dict[int, set[int]] = {}
        for tick, code, values in events:
            if code != "N":
                continue
            n = _int(values, 0, -1)
            if 0 <= n <= 5 or n == 32:
                pads.setdefault(tick, set()).add(n)
            elif n in (66, 67, 68):
                flags.setdefault(tick, set()).add(n)
        for tick in sorted(pads):
            t = scale(tick)
            notes = pads[tick]
            cym = flags.get(tick, set())
            stats["notes"] += 1
            hits: dict[int, bool] = {}  # lane 2-4 -> is tom
            if kind == "5lane":
                if 2 in notes:
                    hits[2] = False
                if 3 in notes:
                    hits[3] = True
                if 4 in notes and 5 in notes:
                    hits[4] = False
                    hits[3] = True
                elif 4 in notes:
                    hits[4] = False
                elif 5 in notes:
                    hits[4] = True
            else:
                for lane, flag in ((2, 66), (3, 67), (4, 68)):
                    if lane in notes:
                        hits[lane] = flag not in cym
            if 0 in notes:
                track.notes.append(_note(t, t + SHORT_NOTE, base))
            elif 32 in notes and d == 3:
                track.notes.append(_note(t, t + SHORT_NOTE, DOUBLE_KICK))
                stats["double_kicks"] += 1
            if 1 in notes:
                track.notes.append(_note(t, t + SHORT_NOTE, base + 1))
            for lane, tom in sorted(hits.items()):
                track.notes.append(_note(t, t + SHORT_NOTE, base + lane))
                decisions[lane][t] = tom  # higher difficulties come later and win
                stats["toms" if tom else "cymbals"] += 1
    for pitch, start, end in tom_marker_spans(decisions):
        _add_span(track, start, end, pitch)
        stats["tom_marker_spans"] += 1
    _shared_markers(track, by_difficulty, scale, drums=True)
    fix_overlaps(track)
    return track, stats


def chart_to_midi(chart: ChartFile, meta: dict[str, str] | None = None) -> ChartConversion:
    """Convert a parsed .chart. `meta` is the song.ini (for pro_drums,
    five_lane_drums, hopo_frequency, eighthnote_hopo)."""
    meta = meta or {}
    res = chart.resolution
    scale = _Scale(res)
    ch_threshold = ini_mod.hopo_threshold(meta, chart_format="chart", resolution=res)
    rb_threshold = ini_mod.to_480(ch_threshold, res)
    midi = Midi(tpq=TPQ)
    midi.tracks.append(_tempo_track(chart, scale))

    grouped: dict[str, dict[int, list]] = {}
    skipped: list[str] = []
    for section, events in chart.sections.items():
        split = _split_section(section)
        if split is None:
            skipped.append(section)
            continue
        d, instrument = split
        target = FIVE_FRET_TRACKS.get(instrument) or DRUM_TRACKS.get(instrument)
        if target is None and instrument in FALLBACK_TRACKS:
            target = "fallback:" + FALLBACK_TRACKS[instrument]
        if target is None:
            skipped.append(section)
            continue
        grouped.setdefault(target, {})[d] = events
    for key in list(grouped):
        if key.startswith("fallback:"):
            real = key.split(":", 1)[1]
            if real in grouped:
                skipped.extend(f"{d}:{key}" for d in grouped[key])
            else:
                grouped[real] = grouped[key]
            del grouped[key]

    stats: dict[str, dict[str, int]] = {}
    drum_kind = None
    for name in ("PART GUITAR", "PART BASS", "PART DRUMS", "PART KEYS"):
        by_difficulty = grouped.get(name)
        if not by_difficulty:
            continue
        if name == "PART DRUMS":
            drum_kind = _drum_kind(by_difficulty, meta)
            track, st = _convert_drums(by_difficulty, scale, drum_kind)
        else:
            track, st = _convert_five_fret(name, by_difficulty, scale, ch_threshold, rb_threshold)
        if track.notes:
            midi.tracks.append(track)
            stats[name] = st

    events_track, lyrics = _events_track(chart, scale)
    midi.tracks.append(events_track)

    lowered = {k.lower(): v for k, v in chart.song.items()}
    offset = ini_mod.get_float(lowered, "offset", 0.0) or 0.0
    return ChartConversion(
        midi=midi,
        resolution=res,
        offset_seconds=offset,
        metadata=ini_mod.chart_metadata(chart.song),
        hopo_threshold=rb_threshold,
        lyrics=lyrics,
        stats=stats,
        skipped_sections=skipped,
        drum_kind=drum_kind,
    )


def convert_chart(data: bytes, meta: dict[str, str] | None = None) -> ChartConversion:
    """notes.chart bytes -> ChartConversion (its `midi` at 480 ticks)."""
    return chart_to_midi(parse_chart(data), meta)
