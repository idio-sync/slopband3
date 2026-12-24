"""The guitarist's and bassist's fretting hand positions, made from the gems (pure stdlib).

Rock Band 3 slides the fretting hand along the neck from PART GUITAR and PART BASS notes
40-59 alone (config/midi_parsers.dta: guitar_fret_pos, bass_fret_pos), frets 1-20. The fingers
and the strumming come from the gems, so without these notes the hand plays in one place for
the whole song. Clone Hero and YARG charts seldom have them.

The gems don't say which frets are played, only whether the notes go up or down, so
`generate` places the hand as the disc songs' do (measured over all of them):

- a chord shape has one place on the neck, higher for shapes further up the lanes;
- single notes are played a phrase at a time from one place, leaning the way their lanes do;
- solos are played higher up;
- the hand stays where it is rather than move a single fret or jump about faster than
  HOLD_MS, and a note lasts from the first gem played there to the end of the last.
"""
from __future__ import annotations

from .midi import Note, TempoMap, Track, fix_overlaps

POSITIONS = range(40, 60)        # frets 1-20
FRET_1 = 40
LAST_FRET = 19                   # 59 is also Clone Hero's open note on Easy: never written
HOME = {"PART GUITAR": 9, "PART BASS": 7}  # the disc's median frets
SOLO_FRETS = 6                   # solos are this much higher
CHORD_FRETS_PER_LANE = 3.0
SINGLE_FRETS_PER_LANE = {"PART GUITAR": 2.0, "PART BASS": 3.0}
HOLD_MS = 200.0
PHRASE_REST_MS = 400.0           # a rest this long ends a phrase of single notes
PHRASE_BEATS = 4                 # and so do this many beats
SOLO = 103


def has_positions(track: Track) -> bool:
    return any(n.pitch in POSITIONS and n.pitch != POSITIONS[-1] for n in track.notes)


def _groups(gems: dict[int, set[int]], ends: dict[int, int], solos: list[tuple[int, int]],
            tempo: TempoMap, phrase: int) -> list[tuple[list[int], bool]]:
    """The gems' ticks in the groups played from one place, and whether each is in a solo:
    a chord struck over and over, or a phrase of single notes."""
    groups: list[tuple[list[int], bool]] = []
    for tick in sorted(gems):
        solo = any(a <= tick < b for a, b in solos)
        if groups:
            ticks, was_solo = groups[-1]
            last = ticks[-1]
            if solo == was_solo:
                if len(gems[tick]) > 1:
                    joins = gems[tick] == gems[last]
                else:
                    joins = (len(gems[last]) == 1 and tick - ticks[0] < phrase
                             and tempo.ms(tick) - tempo.ms(ends[last]) < PHRASE_REST_MS)
                if joins:
                    ticks.append(tick)
                    continue
        groups.append(([tick], solo))
    return groups


def generate(track: Track, tempo: TempoMap, tpq: int) -> str | None:
    """Add the hand positions to PART GUITAR or PART BASS; what was done in one line, None
    for a track with no gems. A chart with its own positions keeps them."""
    if has_positions(track):
        return f"{track.name} hand positions: the chart's own kept"
    difficulty = next((d for d in (3, 2, 1, 0)
                       if any(0 <= n.pitch - (60 + 12 * d) <= 4 for n in track.notes)), None)
    if difficulty is None:
        return None
    base = 60 + 12 * difficulty
    gems: dict[int, set[int]] = {}
    ends: dict[int, int] = {}
    for n in track.notes:
        if base <= n.pitch <= base + 4:
            gems.setdefault(n.start, set()).add(n.pitch - base)
            ends[n.start] = max(n.end, ends.get(n.start, 0))
    solos = [(n.start, n.end) for n in track.notes if n.pitch == SOLO]

    home = HOME[track.name]
    spots: list[list[int]] = []  # [start, end, fret]
    for ticks, solo in _groups(gems, ends, solos, tempo, PHRASE_BEATS * tpq):
        lanes = [sum(gems[t]) / len(gems[t]) for t in ticks]
        per_lane = CHORD_FRETS_PER_LANE if len(gems[ticks[0]]) > 1 else SINGLE_FRETS_PER_LANE[track.name]
        fret = round(home + (SOLO_FRETS if solo else 0) + per_lane * (sum(lanes) / len(lanes) - 2))
        fret = max(1, min(LAST_FRET, fret))
        start, end = ticks[0], max(ends[t] for t in ticks)
        if spots:
            here = spots[-1]
            if abs(fret - here[2]) < 2 or tempo.ms(start) - tempo.ms(here[0]) < HOLD_MS:
                here[1] = max(here[1], end)
                continue
            here[1] = min(here[1], start)
        spots.append([start, end, fret])

    track.notes = [n for n in track.notes if n.pitch not in POSITIONS]
    track.notes += [Note(a, b, FRET_1 + fret - 1) for a, b, fret in spots]
    fix_overlaps(track)
    return f"{track.name} hand positions: generated, {len(spots)}"
