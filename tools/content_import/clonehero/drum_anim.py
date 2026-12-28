"""The drummer's animation notes, made from the drum chart (pure stdlib).

Rock Band 3 moves the drummer from PART DRUMS notes 24-51 alone (config/midi_parsers.dta:
drums_left_hand, drums_right_hand, drums_left_foot, drums_right_foot and the kit pieces'
own parsers); the gems move nothing. Clone Hero and YARG charts seldom have those notes, and
without them the drummer sits with the sticks held up for the whole song.

`generate` writes them from the hardest charted difficulty, as the disc songs' are written
(measured over all of them):

- the right hand plays hi-hat, ride and crash, the left the snare; toms start on the right;
- hits closer than HAND_GAP_MS change hands (cymbals ride one hand to a faster speed, except
  the two-handed hi-hat of a disco beat);
- of two pieces hit together the left hand takes the leftmost; a yellow and a green cymbal
  together are the two crashes;
- the kick is the right foot; the left closes the hi-hat on each beat the hands are on ride,
  crash or toms, and rests while they play the hi-hat.

The parsers pick big, normal, soft and hover strokes from the time around each note, so
the hard-hit notes are the only ones written.
"""
from __future__ import annotations

import bisect
import re

from .chart import DOUBLE_KICK, TOM_MARKER
from .midi import Note, TempoMap, Track, fix_overlaps

ANIM_NOTES = range(24, 52)
HAND_NOTES = range(26, 52)
KICK, HIHAT_PEDAL = 24, 25

# kit pieces from the drummer's left to right: (left hand's note, right hand's note)
SNARE, HIHAT, TOM1, TOM2, FLOOR, RIDE, CRASH = range(7)
PIECE_NOTES = {SNARE: (26, 27), HIHAT: (30, 31), TOM1: (46, 47), TOM2: (48, 49),
               FLOOR: (50, 51), RIDE: (43, 42), CRASH: (44, 38)}
CRASH_LEFT = (34, 36)            # the crash on the drummer's left
CYMBAL = {2: HIHAT, 3: RIDE, 4: CRASH}
TOM = {2: TOM1, 3: TOM2, 4: FLOOR}
CYMBALS = (HIHAT, RIDE, CRASH)

HAND_GAP_MS = 150.0              # snare and toms: a hand's hits are at least this far apart
CYMBAL_GAP_MS = 112.0
DISCO_GAP_MS = 175.0
NOTE_BEATS = 1 / 8               # the disc's animation notes are mostly a 32nd long
PEDAL_BEATS = 1 / 2              # the hi-hat opens this long before the beat it closes on

_MIX = re.compile(r"^\[mix (\d) drums\d(\w*)\]$")


def has_hand_notes(drums: Track) -> bool:
    return any(n.pitch in HAND_NOTES for n in drums.notes)


def _inside(spans: list[tuple[int, int]], tick: int) -> bool:
    i = bisect.bisect_right(spans, (tick, float("inf"))) - 1
    return i >= 0 and spans[i][0] <= tick < spans[i][1]


def _pieces(drums: Track, difficulty: int, tpq: int) -> tuple[dict[int, set[int]], list[tuple[int, int]]]:
    """{tick: the kit pieces hit}, and the disco beat's (start, end) spans."""
    base = 60 + 12 * difficulty
    lanes: dict[int, set[int]] = {}
    for n in drums.notes:
        if base <= n.pitch <= base + 4:
            lanes.setdefault(n.start, set()).add(n.pitch - base)

    toms = {lane: sorted((n.start, n.end) for n in drums.notes if n.pitch == pitch)
            for lane, pitch in TOM_MARKER.items()}
    # 4-lane drums don't say which hits are cymbals, and come here with every one marked a tom
    # for the player: a lane struck with the kick or the snare is keeping time, so it and the
    # hits within a beat of it are a cymbal, and the rest are fills
    guess_cymbals = all(_inside(toms[lane], t) for t, ls in lanes.items() for lane in ls & set(CYMBAL))
    steady: dict[int, list[int]] = {}
    if guess_cymbals:
        steady = {lane: sorted(t for t, ls in lanes.items() if lane in ls and ls & {0, 1})
                  for lane in CYMBAL}

    def is_tom(lane: int, tick: int) -> bool:
        if guess_cymbals:
            i = bisect.bisect_left(steady[lane], tick - tpq)
            return not (i < len(steady[lane]) and steady[lane][i] <= tick + tpq)
        return _inside(toms[lane], tick)

    disco: list[tuple[int, int]] = []
    since = None
    for tick, text in sorted(drums.texts()):
        m = _MIX.match(text)
        if m is None or int(m.group(1)) != difficulty:
            continue
        flipped = m.group(2) == "d"
        if since is not None and not flipped:
            disco.append((since, tick))
            since = None
        elif since is None and flipped:
            since = tick
    if since is not None:
        disco.append((since, drums.last_tick() + 1))

    hits: dict[int, set[int]] = {}
    for tick, struck in lanes.items():
        flipped = _inside(disco, tick)
        out = set()
        for lane in struck - {0}:
            if lane == 1:
                out.add(HIHAT if flipped else SNARE)
            elif is_tom(lane, tick):
                out.add(TOM[lane])
            else:
                out.add(SNARE if flipped and lane == 2 else CYMBAL[lane])
        if out:
            hits[tick] = out
    return hits, disco


def _hands(hits: dict[int, set[int]], disco: list[tuple[int, int]], tempo: TempoMap, tpq: int) -> list[tuple[int, int]]:
    """[(tick, note)] for both hands."""
    out: list[tuple[int, int]] = []
    struck = [float("-inf"), float("-inf")]  # when the left and right hand last hit, in ms
    last_crash = None
    crash_left = True
    for tick in sorted(hits):
        ms = tempo.ms(tick)
        pieces = hits[tick]
        if CRASH in pieces:
            # crashes a beat or more apart take turns on the two cymbals
            if last_crash is None or tick - last_crash >= tpq:
                crash_left = not crash_left
            last_crash = tick
        if len(pieces) > 1:
            left, right = min(pieces), max(pieces)
            if left == HIHAT and right == CRASH:
                notes = (CRASH_LEFT[0], PIECE_NOTES[CRASH][1])
            else:
                notes = (PIECE_NOTES[left][0],
                         CRASH_LEFT[1] if right == CRASH and crash_left else PIECE_NOTES[right][1])
            out += [(tick, notes[0]), (tick, notes[1])]
            struck = [ms, ms]
            continue
        piece = next(iter(pieces))
        if piece not in CYMBALS:
            gap = HAND_GAP_MS
        elif piece == HIHAT and _inside(disco, tick):
            gap = DISCO_GAP_MS
        else:
            gap = CYMBAL_GAP_MS
        hand = 0 if piece == SNARE else 1
        if ms - struck[hand] < gap and struck[1 - hand] < struck[hand]:
            hand = 1 - hand
        notes = CRASH_LEFT if piece == CRASH and crash_left else PIECE_NOTES[piece]
        out.append((tick, notes[hand]))
        struck[hand] = ms
    return out


def _pedal(hits: dict[int, set[int]], beats: list[int], tpq: int) -> list[int]:
    """The beats the left foot closes the hi-hat on."""
    hihat = sorted(t for t, p in hits.items() if HIHAT in p)
    others = sorted(t for t, p in hits.items() if p & {TOM1, TOM2, FLOOR, RIDE, CRASH})

    def near(ticks: list[int], beat: int) -> bool:
        i = bisect.bisect_left(ticks, beat - tpq // 2)
        return i < len(ticks) and ticks[i] <= beat + tpq // 2

    return [b for b in beats if near(others, b) and not near(hihat, b)]


def generate(drums: Track, tempo: TempoMap, beats: list[int], tpq: int) -> str | None:
    """Add the animation notes to PART DRUMS; what was done in one line, None for a track with
    no gems. A chart with its own hand notes keeps them all.
    beats: the ticks of the song's beats."""
    if has_hand_notes(drums):
        return "drummer animation: the chart's own kept"
    difficulty = next((d for d in (3, 2, 1, 0)
                       if any(0 <= n.pitch - (60 + 12 * d) <= 4 for n in drums.notes)), None)
    if difficulty is None:
        return None
    hits, disco = _pieces(drums, difficulty, tpq)
    hands = _hands(hits, disco, tempo, tpq)
    kick_pitches = {60 + 12 * difficulty} | ({DOUBLE_KICK} if difficulty == 3 else set())
    kicks = sorted({n.start for n in drums.notes if n.pitch in kick_pitches})
    pedal = _pedal(hits, beats, tpq)

    length = max(1, round(tpq * NOTE_BEATS))
    opened = round(tpq * PEDAL_BEATS)
    drums.notes = [n for n in drums.notes if n.pitch not in ANIM_NOTES]
    drums.notes += [Note(t, t + length, pitch) for t, pitch in hands]
    drums.notes += [Note(t, t + length, KICK) for t in kicks]
    drums.notes += [Note(b - opened, b, HIHAT_PEDAL) for b in pedal if b >= opened]
    fix_overlaps(drums)
    return f"drummer animation: generated, {len(hands)} hand hits, {len(kicks)} kicks"
