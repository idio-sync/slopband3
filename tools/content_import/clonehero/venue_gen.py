"""A venue, performer moods and crowd moods for a chart that has none (pure stdlib).

`fix_midi` calls `generate` on the 480-tick, lead-in-adjusted tracks, after its other steps.
Three steps, each gated and each falling back to nothing on an error:

1. VENUE, when the chart has no VENUE track or one without a cue (`venue_has_cue`): camera
   shots, directed cuts, lighting presets and keyframes, post-processing,
   `[bonusfx]`, spotlights and Stage Kit fog. A VENUE with any cue is kept whole.
2. Performer moods (`[play]`, `[idle]`, `[intense]` ...) on each part's track that has none.
3. Crowd moods (`[crowd_normal]` ...) on EVENTS when it has none, and `[crowd_clap]` /
   `[crowd_noclap]` when it has neither (the two are gated apart: a chart with claps alone
   still gets moods, and keeps its claps).

When things happen comes from the song: its practice sections (`[prc_*]`, typed by
venue_names.section_type), tempo map and bars, each part's notes, overdrive phrases, solos and
Big Rock Ending. What happens is drawn from venue_stats.json, measured from the Rock Band 3
disc songs' venues by venue_measure.py. A random.Random seeded from the chart (`seed`, a hash
of the fixed MIDI made before this runs) makes one song always get the same venue.

Hard rules on top of the statistics:
- a camera shot never favours a part with no notes over most of it (the measuring tool's
  "playing": notes, held at least 2 beats, cover half the shot);
- no two cuts closer than the disc's 5th-percentile shot length for the tempo (beats, and
  seconds);
- a strobe or blackout preset only in a section type where the disc songs used that preset,
  and at most about the disc's rate per minute (each song gets a budget below it); the
  harsh post-procs (photo_negative, photocopy) likewise;
- the first lighting preset no earlier than beat 5 (midi_parsers moves earlier ones there).

How the game reads these (config/gen/midi_parsers.dtb). A converted song is `(version 30)`
(dta.py), and the game reads a version-30 song's VENUE only through Rock Band 3 Deluxe's
`*_rbn3` parsers (in Deluxe's patch ark; vanilla RB3 reads no MIDI venue for version 30 at
all, it expects the venue in the song's milo). Those take RB3's own authoring forms, so this
writes them:
- a shot is a text event naming its category, `[coop_g_near]` or `[directed_crowd]`, keyed
  where it sits (world_camera_parser_rbn3 makes it a shot_5 key, and
  `midi_shot5_cleanup` fits it to the band's lineup); the names must be the game's own
  categories (COOP_CAM_CATS, DIRECTED_CAM_CATS);
- a post-proc is `[<name>.pp]` (rbn2_add_postproc; any of the disc venues' effects,
  V.RBN3_POSTPROCS), a blend the effect in force named again where it starts
  (postproc_texts); a keyframe `[next]`;
- lighting `[lighting (<preset>)]`, moved to beat 5 at the earliest; `[bonusfx]`;
  spotlights notes 37-40; fog `[FogOn]` / `[FogOff]` (stagekit parser).
The RB2 forms (note 60 cuts with focus notes 61-64 and flags 70-73, `[do_directed_cut x]`,
post-proc notes 96-110, keyframe notes 48-50) are what the game reads for a song below
version 30; for a version-30 song Deluxe ignores them, and takes `[do_directed_cut x]` for a
shot named do_directed_cut (any text with "directed_" in it is a shot to it). A chart's own
venue in those forms is rewritten into the text forms (venue_rb2.py), never filled in.

The importer then compiles the VENUE (this one or the chart's own) into the song milo
(venue_milo.py, fix_midi's `song_milo_name`), where vanilla RB3 reads it as it reads the disc
songs' venues, and takes it out of the MIDI; the text forms are what a song keeps when the
milo can't be built.

Crowd moods are `[crowd_*]` on EVENTS in both: Deluxe builds world_crowd_parser for a
version-30 song as vanilla does below 30 (`{|| {< $ver 30} {is_ver_30}}`), keying each of
BAND_CROWD_EVENTS; `[crowd_clap]` / `[crowd_noclap]` go through active_events_parser.
"""
from __future__ import annotations

import bisect
import copy
from dataclasses import dataclass, field
import json
import math
from pathlib import Path
import random
import re

from . import venue_names as V
from . import venue_rb2
from .midi import Note, TempoMap, Track, beat_grid, fix_overlaps, time_signatures

TPQ = 480
STATS_PATH = Path(__file__).with_name("venue_stats.json")
FIRST_PRESET_BEAT = 5.0          # midi_parsers: (set mp.start (max 5 mp.start))
HOLD_BEATS = 2.0                 # a note keeps its part "playing" this long at least
PLAYING_SHARE = 0.5              # notes over this much of a span: the part is playing
FOCUS_SHARE = 0.6                # a shot favours only parts playing over this much of it (a
                                 # margin over PLAYING_SHARE: a directed cut's shot starts later)
DIRECTED_MIN_GAP = 6.0           # beats between directed cuts (the disc's 5th percentile)
BUDGET = 0.6                     # strobe/blackout/harsh effects: this share of the disc rate
BUDGET_RARE = 0.4                # and this for ones the disc used under 0.15 a minute
FOCUS_PARTS = "bdgv"             # the shot_bg lineup: keys have no focus flag

TRACK_PARTS = {"PART GUITAR": "g", "PART BASS": "b", "PART DRUMS": "d", "PART KEYS": "k",
               "PART VOCALS": "v"}
PART_NAMES = {"g": "guitar", "b": "bass", "d": "drums", "k": "keys", "v": "vocals"}

# Lighting preset families, for picking and for the comparison (venue_compare.py)
PRESET_FAMILIES = {
    "song": ("intro", "verse", "chorus"),
    "manual": ("manual_cool", "manual_warm"),
    "harmony": ("harmony",),
    "dischord": ("dischord",),
    "stomp_frenzy": ("stomp", "frenzy"),
    "flare": ("flare_fast", "flare_slow"),
    "search_sweep": ("searchlights", "sweep"),
    "loop": ("loop_cool", "loop_warm"),
    "silhouettes": ("silhouettes", "silhouettes_spot"),
    "strobe": V.STROBE_PRESETS,
    "blackout": V.BLACKOUT_PRESETS,
    "bre": ("bre",),
}
PRESET_FAMILY = {p: fam for fam, ps in PRESET_FAMILIES.items() for p in ps}
# presets the disc mostly holds a beat or two (median under 2): hits over a section's own
# preset, placed for their share of the section's beats
SHORT_PRESETS = ("flare_fast", "flare_slow", "stomp", "frenzy", "silhouettes")
# presets used as short accents over a section's own preset, not as its preset
ACCENT_PRESETS = SHORT_PRESETS + V.STROBE_PRESETS + V.BLACKOUT_PRESETS + ("bre",)
BASE_HOLD = (4.0, 48.0)          # a section preset is held this many beats at least / most

BASE_POSTPROC = "ProFilm_a.pp"

# What a directed shot needs playing (FOCUS_PARTS letters); keys shots and the stage dive /
# crowd surf ones are never written (no keys in the lineup; not used on disc)
DIRECTED_NEEDS = {
    "directed_vocals": "v", "directed_vocals_np": "v", "directed_vocals_cls": "v",
    "directed_vocals_cam_pt": "v", "directed_vocals_cam_pr": "v",
    "directed_guitar": "g", "directed_guitar_np": "g", "directed_guitar_cls": "g",
    "directed_guitar_cam_pt": "g", "directed_guitar_cam_pr": "g", "directed_duo_guitar": "g",
    "directed_bass": "b", "directed_bass_np": "b", "directed_bass_cls": "b",
    "directed_bass_cam": "b", "directed_duo_bass": "b",
    "directed_drums": "d", "directed_drums_np": "d", "directed_drums_pnt": "d",
    "directed_drums_lt": "d", "directed_drums_kd": "d", "directed_duo_drums": "d",
    "directed_duo_gb": "gb",
    "directed_all": "", "directed_all_cam": "", "directed_all_lt": "", "directed_all_yeah": "",
    "directed_crowd": "", "directed_crowd_b": "b", "directed_crowd_g": "g",
    "directed_bre": "", "directed_brej": "",
}
DIRECTED_BRE = ("directed_bre", "directed_brej")
# world/gen/dircut_limits.dtb: (name, ?, ?, min frames, max frames) to the next cut; the disc
# venues keep the maxima but often not the minima, so the minimum used is at most 3 s
DIRCUT_LIMITS_FRAMES = {
    "directed_all": (7.5, 300.0), "directed_all_cam": (52.0, 340.0),
    "directed_all_lt": (200.0, 550.0), "directed_all_yeah": (81.0, 162.0),
    "directed_bass": (14.0, 180.0), "directed_bass_cam": (9.0, 300.0),
    "directed_bass_cls": (300.0, 300.0), "directed_bass_np": (20.0, 130.0),
    "directed_bre": (15.0, 114.0), "directed_brej": (28.0, 88.0),
    "directed_crowd": (18.0, 160.0), "directed_crowd_b": (18.0, 160.0),
    "directed_crowd_g": (18.0, 148.0), "directed_drums": (7.5, 50.0),
    "directed_drums_kd": (300.0, 300.0), "directed_drums_lt": (186.0, 500.0),
    "directed_drums_np": (7.5, 223.0), "directed_drums_pnt": (7.5, 81.0),
    "directed_duo_bass": (43.0, 245.0), "directed_duo_drums": (10.0, 155.0),
    "directed_duo_gb": (95.0, 235.0), "directed_duo_guitar": (32.0, 200.0),
    "directed_guitar": (15.0, 180.0), "directed_guitar_cam_pr": (13.0, 289.0),
    "directed_guitar_cam_pt": (48.0, 360.0), "directed_guitar_cls": (100.0, 300.0),
    "directed_guitar_np": (7.5, 161.0), "directed_vocals": (7.5, 188.0),
    "directed_vocals_cam_pr": (11.0, 291.0), "directed_vocals_cam_pt": (28.0, 300.0),
    "directed_vocals_cls": (39.0, 380.0), "directed_vocals_np": (7.5, 87.0),
}
DIRCUT_MIN_CAP_FRAMES = 90.0

VENUE_CUE_NOTES = frozenset(
    list(V.SPOTLIGHT_NOTES.values()) + list(V.KEYFRAME_NOTES.values()) + [V.CUT_NOTE]
    + list(V.FOCUS_NOTES.values()) + [V.FLAG_NO_BEHIND, V.FLAG_FORCE_FAR, V.FLAG_FORCE_CLOSEUP,
                                       V.FLAG_NO_CLOSEUP] + [85, 86, 87] + list(V.POSTPROC_NOTES))
_VENUE_CUE_TEXT = re.compile(
    r"^\[?\s*(?:lighting\b|verse\s*\]?$|chorus\s*\]?$|do_directed_cut\b|do_optional_cut\b|bonusfx"
    r"|(?:coop|directed)_\w+\s*\]?$|\S+\.pp\s*\]?$|(?:next|prev|first)\s*\]?$)"
    r"|fogon|fogoff", re.IGNORECASE)

_QUANTILES = (("min", 0.0), ("p05", 0.05), ("p10", 0.10), ("p25", 0.25), ("median", 0.5),
              ("p75", 0.75), ("p90", 0.9), ("max", 1.0))

_stats_cache: dict | None = None


def load_stats(path: Path | None = None) -> dict:
    global _stats_cache
    if path is not None:
        return json.loads(Path(path).read_text(encoding="utf-8"))
    if _stats_cache is None:
        _stats_cache = json.loads(STATS_PATH.read_text(encoding="utf-8"))
    return _stats_cache


def _plain(text: str) -> str:
    return text.strip().strip("[]").strip().lower()


# --- gating -----------------------------------------------------------------------------

def venue_has_cue(track: Track | None) -> bool:
    """A VENUE track with a note or text the game reads as a venue cue."""
    if track is None:
        return False
    if any(n.pitch in VENUE_CUE_NOTES for n in track.notes):
        return True
    return any(_VENUE_CUE_TEXT.search(text.strip()) for _, text in track.texts())


def has_performer_moods(track: Track, part: str) -> bool:
    allowed = V.PERFORMER_EVENTS_BY_PART[PART_NAMES[part]]
    return any(_plain(text) in allowed for _, text in track.texts())


def crowd_events_present(track: Track | None) -> tuple[bool, bool]:
    """(has a crowd mood, has crowd_clap / crowd_noclap) on EVENTS."""
    if track is None:
        return False, False
    texts = {_plain(t) for _, t in track.texts()}
    return bool(texts & set(V.CROWD_EVENTS)), bool(texts & set(V.CROWD_CLAP_EVENTS))


# --- sampling helpers -------------------------------------------------------------------

def qsample(q: dict, rng: random.Random, lo: float = 0.0, hi: float = 1.0) -> float:
    """A value from a quantile summary (venue_measure.quantiles), linear between quantiles."""
    return qvalue(q, rng.uniform(lo, hi))


def qmean(q: dict, lo: float, hi: float, f=lambda x: x, steps: int = 64) -> float:
    """The mean of f(qsample(q, rng, lo, hi)) (no random draw: midpoints over [lo, hi])."""
    return sum(f(qvalue(q, lo + (hi - lo) * (i + 0.5) / steps)) for i in range(steps)) / steps


def qvalue(q: dict, u: float) -> float:
    """The value at quantile u of a quantile summary."""
    pts = [(f, float(q[k])) for k, f in _QUANTILES if k in q]
    if not pts:
        return 0.0
    for (f0, v0), (f1, v1) in zip(pts, pts[1:]):
        if u <= f1:
            return v1 if f1 <= f0 else v0 + (v1 - v0) * (u - f0) / (f1 - f0)
    return pts[-1][1]


def pick(weights: dict, rng: random.Random, exclude=()) -> str | None:
    items = [(k, float(w)) for k, w in weights.items() if w > 0 and k not in exclude]
    total = sum(w for _, w in items)
    if total <= 0:
        return None
    x = rng.random() * total
    for k, w in items:
        x -= w
        if x < 0:
            return k
    return items[-1][0]


def stochastic_round(x: float, rng: random.Random) -> int:
    n = int(math.floor(x))
    return n + (1 if rng.random() < x - n else 0)


def poisson(lam: float, rng: random.Random) -> int:
    if lam <= 0:
        return 0
    limit, k, p = math.exp(-min(lam, 30.0)), 0, 1.0
    while True:
        p *= rng.random()
        if p <= limit:
            return k
        k += 1


class Quota:
    """Weighted picks that keep near their weights over a song: a choice drawn more than its
    share so far is drawn less, one drawn less more (one song is too short for chance alone
    to come close to the disc's mix). `amount` is how much each pick counts (a shot, or a
    preset's beats)."""

    def __init__(self, strength: float = 1.2):
        self.strength = strength
        self.expected: dict[str, float] = {}
        self.actual: dict[str, float] = {}

    def pick(self, weights: dict, rng: random.Random, amount: float = 1.0, exclude=(),
             target: dict | None = None) -> str | None:
        """A choice from `weights`; what the song should end up near is `target` (default the
        weights themselves), so a choice that can't be made now is made up for later."""
        probs = normalized(weights, exclude=exclude)
        if not probs:
            return None
        adj = {k: p * math.exp(self.strength * max(-3.0, min(3.0, self.expected.get(k, 0.0)
                                                                - self.actual.get(k, 0.0))))
               for k, p in probs.items()}
        choice = pick(adj, rng)
        for k, p in (normalized(target) if target else probs).items():
            self.expected[k] = self.expected.get(k, 0.0) + p * amount
        self.actual[choice] = self.actual.get(choice, 0.0) + amount
        return choice


def normalized(d: dict, exclude=()) -> dict:
    items = {k: float(v) for k, v in d.items() if k not in exclude and k != "n" and v > 0}
    total = sum(items.values())
    return {k: v / total for k, v in items.items()} if total else {}


# --- the song ---------------------------------------------------------------------------

class Song:
    """The fixed chart, in beats (quarter notes)."""

    def __init__(self, tracks: dict[str, Track], tempo_track: Track, end_tick: int):
        self.tempo = TempoMap.from_track(TPQ, tempo_track)
        self.sigs = time_signatures(tempo_track)
        self.end = end_tick / TPQ
        self.end_tick = end_tick
        grid = beat_grid(TPQ, self.sigs, end_tick)
        self.beats = [t / TPQ for t, _ in grid]
        self.bars = [t / TPQ for t, down in grid if down]
        events = tracks.get("EVENTS")
        texts = [(t / TPQ, _plain(x)) for t, x in (events.texts() if events else [])]
        self.music_start = next((t for t, x in texts if x == "music_start"), 0.0)
        self.coda = next((t for t, x in texts if x == "coda"), None)
        # parts: the highest difficulty's gems (sung notes on vocals)
        self.notes: dict[str, list[tuple[float, float]]] = {}
        self.overdrive: list[tuple[float, float]] = []
        self.solos: dict[str, list[tuple[float, float]]] = {}
        for name, p in TRACK_PARTS.items():
            tr = tracks.get(name)
            if tr is None:
                continue
            if p == "v":
                gems = [n for n in tr.notes if 36 <= n.pitch <= 84]
            else:
                gems = []
                for d in (3, 2, 1, 0):
                    lo = 60 + 12 * d
                    gems = [n for n in tr.notes if lo <= n.pitch <= lo + 4]
                    if gems:
                        break
            if gems:
                self.notes[p] = sorted((n.start / TPQ, n.end / TPQ) for n in gems)
            self.overdrive += [(n.start / TPQ, n.end / TPQ) for n in tr.notes if n.pitch == 116]
            self.solos[p] = sorted((n.start / TPQ, n.end / TPQ) for n in tr.notes if n.pitch == 103)
        self.overdrive.sort()
        self.onsets = {p: sorted({s for s, _ in ns}) for p, ns in self.notes.items()}
        # 0.25-beat activity grid per part, as prefix sums
        self.grid_n = int(self.end * 4) + 8
        self._prefix: dict[str, list[int]] = {}
        for p, ns in self.notes.items():
            g = bytearray(self.grid_n)
            for s, e in ns:
                for i in range(int(s * 4), min(self.grid_n, int(max(e, s + HOLD_BEATS) * 4) + 1)):
                    g[i] = 1
            pre = [0]
            for v in g:
                pre.append(pre[-1] + v)
            self._prefix[p] = pre
        self.last_note = max((e for ns in self.notes.values() for _, e in ns), default=self.end)
        self.first_note = min((s for ns in self.notes.values() for s, _ in ns), default=0.0)
        # sections
        secs: list[tuple[float, str]] = []
        for t, x in texts:
            if x.startswith("prc_") and t < self.end:
                if secs and abs(secs[-1][0] - t) < 1e-6:
                    secs[-1] = (t, V.section_type(x))
                else:
                    secs.append((t, V.section_type(x)))
        secs.sort()
        self.made_sections = not secs
        self.sections = secs or self._made_sections()
        self.section_starts = [s for s, _ in self.sections]

    def _made_sections(self) -> list[tuple[float, str]]:
        """Sections every 8 bars when the chart names none: intro, verse/chorus by how busy
        they are, outro."""
        start = self.bars[bisect.bisect_left(self.bars, self.music_start - 1e-6)] \
            if self.bars and self.bars[-1] >= self.music_start else self.music_start
        i0 = bisect.bisect_left(self.bars, start - 1e-6)
        marks = self.bars[i0::8] or [start]
        spans = [(a, marks[i + 1] if i + 1 < len(marks) else self.end) for i, a in enumerate(marks)]
        busy = [sum(self.density(p, a, b) for p in self.notes) for a, b in spans]
        mid = sorted(busy)[len(busy) // 2] if busy else 0.0
        out = []
        for i, (a, _) in enumerate(spans):
            kind = "chorus" if busy[i] > mid else "verse"
            if i == 0 and len(spans) > 2:
                kind = "intro"
            elif i == len(spans) - 1 and len(spans) > 2:
                kind = "outro"
            out.append((a, kind))
        return out

    # -- time --
    def seconds(self, beat: float) -> float:
        return self.tempo.ms(beat * TPQ) / 1000.0

    def beat_at_seconds(self, sec: float) -> float:
        return self.tempo.tick(sec * 1000.0) / TPQ

    def bpm(self, beat: float) -> float:
        return 60_000_000 / self.tempo.tempo_at(int(beat * TPQ))

    def band(self, beat: float, bands: dict) -> str:
        bpm = self.bpm(beat)
        for name, (lo, hi) in bands.items():
            if lo <= bpm < hi:
                return name
        return list(bands)[-1]

    def minutes(self) -> float:
        return max(0.25, (self.seconds(self.end) - self.seconds(self.music_start)) / 60.0)

    # -- sections --
    def section_index(self, beat: float) -> int:
        return max(0, bisect.bisect_right(self.section_starts, beat + 1e-6) - 1)

    def section_kind(self, beat: float) -> str:
        return self.sections[self.section_index(beat)][1] if self.sections else "other"

    def section_span(self, i: int) -> tuple[float, float]:
        s = self.sections[i][0]
        e = self.sections[i + 1][0] if i + 1 < len(self.sections) else self.end
        return s, e

    def bars_in(self, a: float, b: float) -> list[float]:
        return self.bars[bisect.bisect_left(self.bars, a - 1e-6):bisect.bisect_left(self.bars, b - 1e-6)]

    # -- parts --
    def coverage(self, p: str, a: float, b: float) -> float:
        pre = self._prefix.get(p)
        if pre is None:
            return 0.0
        i0 = max(0, min(int(a * 4), self.grid_n))
        i1 = max(i0 + 1, min(int(b * 4), self.grid_n))
        if i1 > self.grid_n:
            return 0.0
        return (pre[i1] - pre[i0]) / (i1 - i0)

    def playing(self, a: float, b: float, parts: str = FOCUS_PARTS, share: float = PLAYING_SHARE) -> str:
        return "".join(p for p in parts if self.coverage(p, a, b) >= share)

    def density(self, p: str, a: float, b: float) -> float:
        on = self.onsets.get(p, [])
        return (bisect.bisect_left(on, b) - bisect.bisect_left(on, a)) / max(b - a, 1e-6)

    def near_overdrive(self, beat: float, pad: float = 1.0) -> bool:
        return any(s - pad <= beat < e + pad for s, e in self.overdrive)

    def in_solo(self, p: str, beat: float) -> bool:
        return any(s <= beat < e for s, e in self.solos.get(p, []))

    # -- grid --
    def nearest(self, grid: list[float], x: float) -> float:
        i = bisect.bisect_left(grid, x)
        cands = [grid[j] for j in (i - 1, i) if 0 <= j < len(grid)]
        return min(cands, key=lambda g: abs(g - x)) if cands else x

    def snap(self, x: float, rng: random.Random, reach: float) -> float:
        """x moved onto the bar, beat, half or quarter beat grid (the disc's mix of each)."""
        r = rng.random()
        if r < 0.45 and self.bars:
            bar = self.nearest(self.bars, x)
            if abs(bar - x) <= reach:
                return bar
        if r < 0.8 and self.beats:
            return self.nearest(self.beats, x)
        step = 0.5 if r < 0.92 else 0.25
        return round(x / step) * step


# --- the venue --------------------------------------------------------------------------

@dataclass
class Shot:
    start: float
    end: float
    kind: str
    name: str = ""            # a coop shot name standing for the category written
    directed: str | None = None
    section_start: bool = False


@dataclass
class Venue:
    shots: list[Shot] = field(default_factory=list)
    presets: list[tuple[float, str]] = field(default_factory=list)
    keyframes: list[float] = field(default_factory=list)
    postprocs: list[tuple[float, float, str]] = field(default_factory=list)  # start, length, name
    bonusfx: list[float] = field(default_factory=list)
    spots: list[tuple[float, float, str]] = field(default_factory=list)      # start, end, part
    fog: list[tuple[float, float]] = field(default_factory=list)


def _min_shot(song: Song, cam: dict, bands: dict, beat: float) -> float:
    band = song.band(beat, bands)
    beats = cam["shot_beats_by_tempo"][band]["p05"]
    secs = cam["shot_seconds_by_tempo"][band]["p05"]
    return max(beats, secs * song.bpm(beat) / 60.0)


def _cut_times(song: Song, st: dict, rng: random.Random) -> list[tuple[float, bool]]:
    """Cut beats (each with: is a section start), from shot lengths drawn per tempo band."""
    cam, bands = st["camera"], st["tempo_bands_bpm"]
    overall = cam["shot_beats_by_tempo"]["all"]["median"]
    cuts: list[tuple[float, bool]] = [(0.0, True)]
    for i, (s, kind) in enumerate(song.sections):
        a = 0.0 if i == 0 else s
        _, e = song.section_span(i)
        if i > 0:
            if s - cuts[-1][0] >= _min_shot(song, cam, bands, s):
                cuts.append((s, True))
        sec_q = cam["shot_beats_by_section"].get(kind)
        scale = math.sqrt(sec_q["median"] / overall) if sec_q and sec_q.get("n", 0) >= 50 else 1.0
        t = cuts[-1][0] if cuts[-1][0] >= a else a
        while True:
            band = song.band(t, bands)
            length = qsample(cam["shot_beats_by_tempo"][band], rng, 0.02, 0.97) * scale
            minlen = _min_shot(song, cam, bands, t)
            nxt = song.snap(t + max(length, minlen), rng, reach=max(1.0, 0.3 * length))
            if nxt - t < minlen - 1e-6:
                nxt = math.ceil((t + minlen) * 4 - 1e-6) / 4
            if e - nxt < _min_shot(song, cam, bands, nxt):
                break  # the rest goes to this shot, up to the section's end
            cuts.append((nxt, False))
            t = nxt
    return [c for c in cuts if c[0] < song.end - 1e-6]


def _duo_weights(cam: dict) -> dict[str, float]:
    out: dict[str, float] = {}
    for name, n in cam["shots"].items():
        if V.shot_group(name) == "duo":
            parts = "".join(sorted(V.shot_parts(name) or (), key=FOCUS_PARTS.find))
            if all(p in FOCUS_PARTS for p in parts):
                out[parts] = out.get(parts, 0.0) + n
    return out


def _group_weights(cam: dict, playing: str, kind: str, band: str) -> dict[str, float]:
    """P(group) for a shot: the disc's mix for the tempo band, leaning toward what the disc
    did with these parts playing and in this section type."""
    tempo = normalized(cam["group_share_by_tempo"].get(band, {}), exclude=("directed",))
    overall = normalized({g: sum(cam["group_share_by_tempo"][b].get(g, 0) for b in cam["group_share_by_tempo"])
                          for g in tempo}, exclude=("directed",))
    play = normalized(cam["group_share_by_playing"].get(playing or "none", {}), exclude=("directed",))
    sec = normalized(cam["group_share_by_section"].get(kind, {}), exclude=("directed",))
    out = {}
    for g, w in tempo.items():
        f = 1.0
        if play and overall.get(g):
            f *= ((play.get(g, 0.0) + 0.01) / overall[g]) ** 1.0
        if sec and overall.get(g):
            f *= (sec.get(g, 0.0) / overall[g]) ** 0.5
        out[g] = w * f
    return out


def _coop_shot(cam: dict, playing: str, kind: str, band: str, prev: str,
               rng: random.Random, quota: Quota) -> str:
    weights = _group_weights(cam, playing, kind, band)
    feasible = {}
    for g, w in weights.items():
        if g in FOCUS_PARTS and g not in playing:
            continue
        if g == "duo" and len(playing) < 2:
            continue
        feasible[g] = w
    duo_w = _duo_weights(cam)
    name = ""
    for attempt in range(4):
        target = normalized(cam["group_share_by_tempo"].get(band, {}), exclude=("directed",))
        g = (quota.pick(feasible, rng, target=target) if attempt == 0 else pick(feasible, rng)) or "all"
        dist = pick(normalized(cam["distance_share_by_group"].get(g, {"far": 1})), rng) or "near"
        if g == "duo":
            pairs = {pr: duo_w.get(pr, 0.0) + 1.0 for pr in
                     ("".join(x) for x in _pairs(playing))}
            who = pick(pairs, rng) or playing[:2]
            if dist not in ("near", "behind"):
                dist = "near"
        else:
            who = g
        if dist == "closeup" and who in "bdg":
            name = f"coop_{who}_closeup_{rng.choice(('hand', 'head'))}"
        else:
            name = f"coop_{who}_{dist}"
        name = _camera_category(name)
        if V.shot_midi(name) != V.shot_midi(prev) or len(feasible) == 1:
            break
    return name


def _camera_category(name: str) -> str:
    """`name` if it's one of the game's coop shot categories, else the nearest that is: the
    same players at another distance (near first), else the whole band near. The written
    category is the one the director cuts to, and no venue has a shot for, say,
    coop_dg_behind or coop_v_far."""
    if name in V.COOP_SHOTS:
        return name
    who = name.split("_")[1] if name.count("_") >= 2 else "all"
    for dist in ("near", "behind", "closeup", "closeup_head", "closeup_hand", "far"):
        if f"coop_{who}_{dist}" in V.COOP_SHOTS:
            return f"coop_{who}_{dist}"
    return "coop_all_near"


def _pairs(playing: str):
    for i, a in enumerate(playing):
        for b in playing[i + 1:]:
            yield a, b


def _camera(song: Song, st: dict, rng: random.Random) -> list[Shot]:
    cam, bands = st["camera"], st["tempo_bands_bpm"]
    cuts = _cut_times(song, st, rng)
    shots: list[Shot] = []
    prev = ""
    quota = Quota(strength=2.0)
    for i, (b, at_section) in enumerate(cuts):
        e = cuts[i + 1][0] if i + 1 < len(cuts) else song.end
        kind = song.section_kind(b)
        playing = song.playing(b, e, share=FOCUS_SHARE)
        name = _coop_shot(cam, playing, kind, song.band(b, bands), prev, rng, quota)
        shots.append(Shot(b, e, kind, name, None, at_section))
        prev = name
    _directed(song, st, shots, rng)
    return shots


def _directed(song: Song, st: dict, shots: list[Shot], rng: random.Random) -> None:
    """Some cuts become directed cuts: about the disc's rate, leaning to overdrive, section
    starts and solos, each a shot that needs only parts that are playing."""
    cam = st["camera"]
    d = cam["directed"]
    # the disc's share of shots for each shot's tempo band (about 1 in 7 in every band, where
    # a rate a minute would over-direct slow songs, whose shots are fewer a minute)
    bands = st["tempo_bands_bpm"]
    expected = sum(cam["group_share_by_tempo"].get(song.band(sh.start, bands), {}).get("directed", 0.0)
                   for sh in shots)
    target = stochastic_round(expected * rng.uniform(0.85, 1.1), rng)
    share = {k: v.get("directed", 0.0) for k, v in cam["group_share_by_section"].items()}
    cands = []
    for i, sh in enumerate(shots):
        if i == 0 or sh.start <= song.music_start + 0.5:
            continue
        w = share.get(sh.kind, 0.1)
        if song.near_overdrive(sh.start):
            w *= 2.5
        if sh.section_start:
            w *= 1.5
        if any(song.in_solo(p, sh.start) for p in "gb"):
            w *= 1.3
        cands.append((i, w))
    chosen: list[float] = []
    while cands and len(chosen) < target:
        idx = pick({str(i): w for i, w in cands}, rng)
        i = int(idx)
        cands = [c for c in cands if c[0] != i]
        sh = shots[i]
        if any(abs(sh.start - c) < DIRECTED_MIN_GAP for c in chosen):
            continue
        name = _directed_name(song, d, sh, rng)
        if name is None:
            continue
        sh.directed = name
        chosen.append(sh.start)


def _directed_name(song: Song, d: dict, sh: Shot, rng: random.Random) -> str | None:
    playing = song.playing(sh.start, sh.end, share=FOCUS_SHARE)
    frames = (song.seconds(sh.end) - song.seconds(sh.start)) * 30.0
    weights = {}
    for name, n in d["by_section"].get(sh.kind, d["names"]).items():
        needs = DIRECTED_NEEDS.get(name)
        if needs is None or any(p not in playing for p in needs):
            continue
        if name in DIRECTED_BRE and (song.coda is None or sh.start < song.coda):
            continue
        lo, hi = DIRCUT_LIMITS_FRAMES.get(name, (0.0, 1e9))
        if not min(lo, DIRCUT_MIN_CAP_FRAMES) <= frames <= hi:
            continue
        weights[name] = n
    return pick(weights, rng)


def _lighting(song: Song, st: dict, rng: random.Random) -> tuple[list[tuple[float, str]], list[float]]:
    li = st["lighting"]
    # the sections' own presets (the accents left out), each held about as long as the disc
    # holds it, changing on a bar line; a section type's first preset in a song comes back
    # at its later sections now and then
    base: list[tuple[float, str]] = []
    by_type: dict[str, str] = {}
    quotas: dict[str, Quota] = {}
    cur = None
    for i, (s, kind) in enumerate(song.sections):
        shares = normalized(li["preset_beat_share_by_section"].get(kind, {}), exclude=ACCENT_PRESETS)
        if kind != "intro":
            shares.pop("intro", None)
            shares = normalized(shares)
        rate = _hit_rate(li, kind)
        quota = quotas.setdefault(kind, Quota())
        _, e = song.section_span(i)
        at = s
        off = rng.random()
        if off < 0.12:
            at = s - rng.choice((0.25, 0.5, 1.0, 2.0))
        elif off < 0.25:
            at = s + rng.choice((0.5, 0.75, 1.0))
        t = s
        first = True
        while e - t > 1e-6:
            preset = by_type.get(kind) if first and rng.random() < 0.3 else None
            if preset is None or preset == cur:
                # the shares are of beats: a preset that would hold twice as long (to the
                # section's end at most) is picked half as often
                room = round(e - t)
                picks = {k: p / _base_hold(li, k, rate, room) for k, p in shares.items()}
                preset = (quota.pick(picks, rng, amount=0.0, exclude=(cur,), target=shares)
                          or pick(shares, rng) or "verse")
            held = li["preset_beats"].get(preset)
            length = _run_beats(qsample(held, rng, 0.25, 0.9), rate) if held else 16.0
            nxt = next((b for b in song.bars_in(t + length - 0.01, e)), e)
            if e - nxt < 4.0:
                nxt = e
            if first:
                by_type.setdefault(kind, preset)
            # a preset counts by its share of the section type's beats (in 2-bar units)
            quota.actual[preset] = quota.actual.get(preset, 0.0) + (nxt - t) / 8.0
            for k, p in shares.items():
                quota.expected[k] = quota.expected.get(k, 0.0) + p * (nxt - t) / 8.0
            base.append((at if first else t, preset))
            cur = preset
            first = False
            t = nxt
    if song.coda is not None:
        base.append((song.coda, "bre"))
    base.sort()

    accents = _accents(song, st, base, rng)
    # the timeline: section presets, accents over them, back to the section's after each
    events: list[tuple[float, str]] = []
    current = None
    marks = sorted([(b, 0, p, None) for b, p in base] + [(a, 1, p, e) for a, e, p in accents])
    returns: list[float] = []
    for t, typ, p, e in marks:
        while returns and returns[0] <= t + 1e-6:
            r = returns.pop(0)
            if current and r < t - 1e-6:
                events.append((r, current))
        if typ == 0:
            current = p
            events.append((t, p))
        else:
            events.append((t, p))
            returns.append(e)
    for r in returns:
        if current:
            events.append((r, current))
    events.sort(key=lambda x: x[0])
    # the first no earlier than beat 5; none at or past the end
    out: list[tuple[float, str]] = []
    early = [p for t, p in events if t < FIRST_PRESET_BEAT]
    if early:
        out.append((FIRST_PRESET_BEAT, early[-1]))
    for t, p in events:
        if t < FIRST_PRESET_BEAT or t >= song.end - 0.25:
            continue
        if out and abs(out[-1][0] - t) < 1e-6:
            out[-1] = (t, p)
        elif not out or out[-1][1] != p:
            out.append((t, p))
    keyframes = _keyframes(song, st, out, rng)
    return out, keyframes


def _hit_rate(li: dict, kind: str) -> float:
    """Short hits per beat _accents puts in a section of this type."""
    shares = li["preset_beat_share_by_section"].get(kind, {})
    return sum(shares.get(p, 0) / _hit_beats(li, p) for p in SHORT_PRESETS if p in li["preset_beats"])


def _run_beats(segment: float, rate: float) -> float:
    """A section preset's run, for a disc segment length: the disc's segments are cut short
    by the hits over them, so a run that `rate` hits a beat will cut into segments about
    that long is longer."""
    return max(BASE_HOLD[0], min(BASE_HOLD[1], segment * (1.0 + rate * segment)))


_hold_cache: dict = {}


def _base_hold(li: dict, preset: str, rate: float, room: float) -> float:
    """Beats a section preset is held on average as _lighting draws it (to the next bar,
    `room` at most)."""
    held = li["preset_beats"].get(preset)
    key = (preset, rate, room, tuple(sorted(held.items())) if held else None)
    if key not in _hold_cache:
        _hold_cache[key] = max(1.0, min(room, 16.0) if not held else
                               qmean(held, 0.25, 0.9, lambda x: min(room, _run_beats(x, rate) + 2.0)))
    return _hold_cache[key]


def _hit_beats(li: dict, preset: str) -> float:
    return max(0.5, qmean(li["preset_beats"][preset], 0.05, 0.9, lambda x: max(0.5, round(x * 4) / 4)))


def _hit_length(li: dict, preset: str, rng: random.Random) -> float:
    return max(0.5, round(qsample(li["preset_beats"][preset], rng, 0.05, 0.9) * 4) / 4)


def _accents(song: Song, st: dict, base: list[tuple[float, str]], rng: random.Random):
    """Short presets over the section's own: flare, stomp, frenzy and silhouette hits (for
    their share of the section type's beats, on bar lines first, then beats, where the band
    plays), strobes in busy sections, blackout flashes into section starts, a slow blackout
    at the very end."""
    li, secs = st["lighting"], st["sections"]
    sb = li["strobe_and_blackout"]
    acc: list[tuple[float, float, str]] = []
    base_t = [b for b, _ in base]

    def free(a: float, e: float) -> bool:
        if a < FIRST_PRESET_BEAT or e > song.end - 0.25 or e <= a:
            return False
        if any(a + 1e-6 < b < e - 1e-6 for b in base_t):
            return False
        if any(a < x_e + 0.5 and x_a < e + 0.5 for x_a, x_e, _ in acc):
            return False
        return True

    def allowed(preset: str, a: float, e: float) -> bool:
        i = song.section_index(a)
        if song.section_index(e - 1e-3) != i:
            return False
        if preset not in sb:
            return True
        used = sb[preset].get("by_section", {})
        # sections made here are "other" to anyone reading the chart
        return used.get(song.sections[i][1], 0) > 0 and (not song.made_sections or used.get("other", 0) > 0)

    # short hits
    for i, (s, kind) in enumerate(song.sections):
        _, e = song.section_span(i)
        shares = li["preset_beat_share_by_section"].get(kind, {})
        changes = li["preset_changes_by_section"].get(kind, {})
        count = secs.get(kind, {}).get("count", 0)
        nbars = len(song.bars_in(s, e))
        hits: list[str] = []
        for preset in SHORT_PRESETS:
            if shares.get(preset, 0) > 0 and preset in li["preset_beats"] and count:
                # its share of the beats, but no more often a bar than the disc (a fast
                # song's bar has more beats to fill)
                by_share = shares[preset] * (e - s) / _hit_beats(li, preset)
                by_bars = changes.get(preset, 0) / count * nbars / max(1.0, secs[kind]["bars"]["median"])
                hits += [preset] * poisson(min(by_share, by_bars), rng)
        if not hits:
            continue
        rng.shuffle(hits)
        bars = [b for b in song.bars_in(s, e)[1:] if song.playing(b, b + 1.0, "bdg")]
        beats = [b for b in song.beats[bisect.bisect_left(song.beats, s + 0.5):bisect.bisect_left(song.beats, e)]
                 if b not in bars and song.playing(b, b + 1.0, "bdg")]
        rng.shuffle(bars)
        rng.shuffle(beats)
        spots = bars + beats
        for preset in hits:
            length = _hit_length(li, preset, rng)
            for j, b in enumerate(spots):
                if free(b, b + length):
                    acc.append((b, b + length, preset))
                    del spots[j]
                    break

    minutes = song.minutes()
    for preset in V.STROBE_PRESETS + V.BLACKOUT_PRESETS:
        rec = sb.get(preset)
        if not rec:
            continue
        budget = BUDGET if rec["per_minute"] >= 0.15 else BUDGET_RARE
        n = stochastic_round(rec["per_minute"] * minutes * budget, rng)
        by = rec.get("by_section", {})
        tries = 0
        placed = 0
        while placed < n and tries < 40:
            tries += 1
            if preset == "blackout_slow":
                a = math.ceil(song.last_note * 2) / 2
                e = song.end - 0.25
            elif preset == "blackout_fast":
                # a flash just before a section starts (or a stop in the band)
                weights = {str(i): by.get(song.sections[i - 1][1], 0) for i in range(1, len(song.sections))}
                k = pick(weights, rng)
                if k is None:
                    break
                length = min(1.0, max(0.125, round(qsample(rec["beats"], rng, 0.1, 0.8) * 8) / 8))
                e = song.sections[int(k)][0]
                a = e - length
            else:
                weights = {str(i): by.get(kind, 0) * (song.section_span(i)[1] - song.section_span(i)[0])
                           for i, (_, kind) in enumerate(song.sections)}
                k = pick(weights, rng)
                if k is None:
                    break
                s, se = song.section_span(int(k))
                bars = song.bars_in(s, se) or [s]
                a = bars[0] if preset == "blackout_spot" else rng.choice(bars)
                length = qsample(rec["beats"], rng, 0.1, 0.85)
                length = max(0.5, min(8.0, round(length * 2) / 2))
                e = a + length
            if allowed(preset, a, e) and free(a, e):
                acc.append((a, e, preset))
                placed += 1
    acc.sort()
    return acc


def _keyframes(song: Song, st: dict, presets: list[tuple[float, str]], rng: random.Random) -> list[float]:
    """`next` keyframes at each preset's measured rate: on beats, every one, two or half."""
    kf = st["lighting"]["keyframes_per_beat"]
    bands = st["tempo_bands_bpm"]
    out: list[float] = []
    for i, (a, p) in enumerate(presets):
        e = presets[i + 1][0] if i + 1 < len(presets) else song.last_note
        if e - a < 1.0:
            continue
        rec = kf.get(p, {})
        band = song.band(a, bands)
        rate = (rec.get(band) or rec.get("all") or {}).get("per_beat", 0.0)
        if rate <= 0:
            continue
        beats = [b for b in song.beats if a + 1e-6 < b < e - 1e-6]
        if rate < 0.3:
            n = poisson(rate * (e - a), rng)
            out += sorted(rng.sample(beats, min(n, len(beats))))
            continue
        gap_mean = 1.0 / rate
        t = beats[0] if beats else e
        while t < e - 1e-6:
            out.append(t)
            if gap_mean <= 1.0:
                step = 0.5 if rng.random() < (1.0 - gap_mean) * 2 else 1.0
            else:
                step = 2.0 if rng.random() < min(1.0, gap_mean - 1.0) else 1.0
            t += step
    return out


def _postprocs(song: Song, st: dict, rng: random.Random) -> list[tuple[float, float, str]]:
    """(beat, blend, effect): the effect is in by `beat`, blended in over the `blend` beats
    before it (under 0.5: a cut). ProFilm_a at the start, then episodes of the disc venues'
    own effects (Deluxe takes all of their names) at the song's own rate, each back to
    ProFilm_a, cut or blended about as often as the disc's changes are."""
    pp = st["postproc"]
    out = [(0.0, 0.0, BASE_POSTPROC)]
    rate = qsample(pp["changes_per_minute"], rng) * 0.75
    episodes = stochastic_round(rate * song.minutes() / 2.0, rng)
    if episodes <= 0:
        return out
    minutes = song.minutes()
    harsh_left = {h: stochastic_round(pp["harsh"][h]["per_minute"] * minutes * BUDGET, rng)
                  for h in V.HARSH_POSTPROCS}
    cut_share = pp["cut_share"]
    busy: list[tuple[float, float]] = [(0.0, 0.5)]
    tries = 0
    while episodes > 0 and tries < 60:
        tries += 1
        i = rng.randrange(len(song.sections))
        s, e = song.section_span(i)
        kind = song.sections[i][1]
        r = rng.random()
        if r < 0.3:
            a = s
        else:
            bars = song.bars_in(s, e)
            a = rng.choice(bars) if bars and r < 0.6 else song.nearest(song.beats, rng.uniform(s, e))
        if a < song.music_start or a >= song.last_note:
            continue
        weights = {}
        for name, n in pp["changes_by_section"].get(kind, {}).items():
            if name == BASE_POSTPROC or name not in V.RBN3_POSTPROCS:
                continue  # "none" too: a key with no effect, not a look to choose
            if name in V.HARSH_POSTPROCS and (harsh_left.get(name, 0) <= 0 or
                                              not pp["harsh"][name]["by_section"].get(kind)):
                continue
            weights[name] = n
        effect = pick(weights, rng)
        if effect is None:
            continue
        held = pp["held_beats"].get(effect) or pp["held_beats"].get(BASE_POSTPROC)
        length = max(1.0, min(32.0, round(qsample(held, rng, 0.05, 0.9))))
        end = min(a + length, e if rng.random() < 0.8 else song.last_note)
        if end - a < 1.0:
            continue

        def blend(room: float) -> float:
            if rng.random() < cut_share:
                return 0.0
            return max(0.5, min(4.0, room / 3, qsample(pp["blend_beats"], rng, 0.75, 0.95)))
        blend_in, blend_out = blend(end - a), blend(end - a)
        if a - blend_in < song.music_start:
            blend_in = 0.0
        if end + blend_out > song.end - 1.0:
            blend_out = 0.0
        lo = a - blend_in
        if any(lo < be + 1.0 and ba < end + 1.0 for ba, be in busy):
            continue
        out.append((a, blend_in, effect))
        out.append((end + blend_out, blend_out, BASE_POSTPROC))
        busy.append((lo, end + blend_out))
        if effect in harsh_left:
            harsh_left[effect] -= 1
        episodes -= 1
    out.sort()
    return out


def _bonusfx(song: Song, st: dict, rng: random.Random) -> list[float]:
    bx = st["bonusfx"]
    if rng.random() >= bx["songs_with"] / max(1, st["songs"]):
        return []
    n = max(1, round(bx["per_minute"] * st["minutes"] / max(1, bx["songs_with"]) / 4.0 * song.minutes()
                     * rng.uniform(0.6, 1.3)))
    cands: dict[str, float] = {}
    for i, (s, kind) in enumerate(song.sections):
        if s >= song.music_start:
            cands[f"s{s}"] = bx["by_section"].get(kind, 0) * 2.0
    for _, e in song.overdrive:
        bar = song.nearest(song.bars, e) if song.bars else e
        cands[f"o{bar}"] = cands.get(f"o{bar}", 0) + 1.0
    out: list[float] = []
    while cands and len(out) < n:
        k = pick(cands, rng)
        if k is None:
            break
        cands.pop(k)
        t = float(k[1:])
        if t < song.end - 1 and all(abs(t - x) >= 8 for x in out):
            out.append(t)
    return sorted(out)


def _spotlights(song: Song, st: dict, rng: random.Random) -> list[tuple[float, float, str]]:
    out = []
    for p in "bdgv":
        if p not in song.notes:
            continue
        rec = st["spotlights"][PART_NAMES[p]]
        n = stochastic_round(rec["per_minute"] * song.minutes(), rng)
        cands: dict[str, float] = {}
        for s, kind in song.sections:
            if song.coverage(p, s, s + 4) >= 0.5:
                cands[str(s)] = rec["by_section"].get(kind, 0) + 1.0
        ons = song.notes[p]
        for j in range(1, len(ons)):
            if ons[j][0] - ons[j - 1][1] >= 4.0:
                b = math.floor(ons[j][0] * 2) / 2
                cands[str(b)] = cands.get(str(b), 0) + 2.0
        placed: list[tuple[float, float]] = []
        while cands and len(placed) < n:
            k = pick(cands, rng)
            cands.pop(k)
            a = float(k)
            length = max(1.0, round(qsample(rec["beats"], rng, 0.05, 0.85) * 2) / 2)
            e = a + length
            # not past where the part stops for a while
            gaps = [ons[j][1] for j in range(len(ons) - 1)
                    if ons[j][0] >= a and ons[j + 1][0] - ons[j][1] >= 4.0]
            if gaps:
                e = min(e, math.ceil(gaps[0] * 2) / 2 + 0.5)
            e = min(e, song.end - 0.5)
            if e - a < 1.0 or any(a < pe + 1 and pa < e + 1 for pa, pe in placed):
                continue
            placed.append((a, e))
            out.append((a, e, p))
    return out


def _fog(song: Song, st: dict, rng: random.Random) -> list[tuple[float, float]]:
    fg = st["fog"]
    if rng.random() >= fg["songs_with"] / max(1, st["songs"]):
        return []
    none_share = 1.0 - fg["songs_with"] / max(1, st["songs"])
    n = max(1, round(qsample(fg["per_song"], rng, none_share, 0.97) * min(1.5, song.minutes() / 3.5)))
    weights = {}
    for i, (s, kind) in enumerate(song.sections):
        if s >= song.music_start and s < song.last_note - 8:
            cnt = st["sections"].get(kind, {}).get("count", 1)
            weights[str(i)] = fg["on_by_section"].get(kind, 0) / max(1, cnt) + 0.05
    out: list[tuple[float, float]] = []
    while weights and len(out) < n:
        k = pick(weights, rng)
        weights.pop(k)
        s = song.sections[int(k)][0]
        length = qsample(fg["on_beats"], rng, 0.05, 0.9)
        e = s + length
        nxt = [x for x in song.section_starts if abs(x - e) <= 4.0]
        if nxt and rng.random() < 0.55:
            e = nxt[0]
        elif song.bars:
            e = song.nearest(song.bars, e)
        e = min(e, song.end - 1.0)
        if e - s < 8 or any(s < oe + 4 and os_ < e + 4 for os_, oe in out):
            continue
        out.append((s, e))
    return sorted(out)


def make_venue(song: Song, st: dict, rng_for) -> Venue:
    v = Venue()
    v.shots = _camera(song, st, rng_for("camera"))
    v.presets, v.keyframes = _lighting(song, st, rng_for("lighting"))
    v.postprocs = _postprocs(song, st, rng_for("postproc"))
    v.bonusfx = _bonusfx(song, st, rng_for("bonusfx"))
    v.spots = _spotlights(song, st, rng_for("spotlights"))
    v.fog = _fog(song, st, rng_for("fog"))
    return v


def _tick(beat: float) -> int:
    return int(round(beat * TPQ))


def postproc_texts(postprocs: list[tuple[float, float, str]]) -> list:
    """`[<name>.pp]` text events for (beat, blend, effect)s, a blend written the RBN way.

    Deluxe's world_postproc_parser_rbn3 hands each text to BandDirector::OnRbn2AddPostProc
    (name, time) and nothing else, no length. That (the retail code) adds an empty key and
    the effect's key at the time, a cut, unless the two keys before hold the same effect: then
    it adds only the new effect's key, and the director blends between the last key and it.
    So naming the effect in force again where a blend starts makes the next effect blend in
    from there, as the disc venues' keys do (a key holding the old effect where the blend
    starts)."""
    tr = Track()
    cur, last = None, -1.0
    for t, blend, name in sorted(postprocs):
        if blend >= 0.5 and cur is not None and cur != name:
            start = max(t - blend, last + 0.25)
            if t - start >= 0.5:
                tr.add_text(_tick(start), f"[{cur}]")
        tr.add_text(_tick(t), f"[{name}]")
        cur, last = name, t
    return tr.events


def venue_track(v: Venue, end_tick: int) -> Track:
    """The VENUE track for a venue, in the forms the game reads for a converted song: Rock
    Band 3's own authoring forms (see the module docstring). Shots, post-procs and keyframes
    are text events; only the spotlights are notes."""
    tr = Track(name="VENUE")
    last = end_tick - 1

    def note(a: int, b: int, pitch: int):
        a = max(0, min(a, last - 1))
        b = max(a + 1, min(b, last))
        tr.notes.append(Note(a, b, pitch))

    for sh in v.shots:
        tr.add_text(_tick(sh.start), f"[{sh.directed or sh.name}]")
    for t, p in v.presets:
        tr.add_text(_tick(t), f"[lighting ({p})]")
    for t in v.keyframes:
        tr.add_text(_tick(t), "[next]")
    tr.events += postproc_texts(v.postprocs)
    for t in v.bonusfx:
        tr.add_text(_tick(t), "[bonusfx]")
    for a, b, p in v.spots:
        note(_tick(a), _tick(b), V.SPOTLIGHT_NOTES[PART_NAMES[p]])
    for a, b in v.fog:
        tr.add_text(_tick(a), "[FogOn]")
        tr.add_text(_tick(b), "[FogOff]")
    tr.events = [e for e in tr.events if e.tick < end_tick]
    fix_overlaps(tr)
    tr.events.sort(key=lambda e: e.tick)
    return tr


# --- performer and crowd moods ------------------------------------------------------------

IDLE = ("idle", "idle_intense", "idle_realtime")


def _activity(song: Song, p: str, a: float, b: float) -> str:
    cov = song.coverage(p, a, b)
    dens = song.density(p, a, b)
    return "silent" if cov < 0.1 else "low" if dens < 1.0 else "mid" if dens < 2.0 else "high"


def performer_moods(song: Song, part: str, st: dict, rng: random.Random) -> list[tuple[float, str]]:
    name = PART_NAMES[part]
    pf = st["performers"]
    by_act = pf["by_activity"].get(name, {})
    by_sec = pf["by_section"].get(name, {})
    allowed = [e for e in V.PERFORMER_EVENTS_BY_PART[name] if e in V.PERFORMER_EVENTS or e == "play_solo"]
    total: dict[str, float] = {}
    for c in by_sec.values():
        for k, n in c.items():
            total[k] = total.get(k, 0) + n
    ons = song.notes.get(part, [])
    rest = 2.0 if part == "v" else 8.0
    marks = {round(s * 4) / 4: True for s, _ in song.sections}
    if ons:
        marks.setdefault(math.floor(ons[0][0]), False)
        for j in range(1, len(ons)):
            gap = ons[j][0] - ons[j - 1][1]
            if gap >= rest:
                marks.setdefault(math.ceil(ons[j - 1][1] + 0.5), False)
                marks.setdefault(math.floor(ons[j][0]), False)
        marks.setdefault(math.ceil(ons[-1][1] + 1.0), False)
    for s, _ in song.solos.get(part, []):
        marks.setdefault(round(s * 4) / 4, False)
    times = sorted(t for t in marks if 0 <= t < song.end - 1)
    # two marks within 2 beats: the section start wins
    kept: list[float] = []
    for t in times:
        if kept and t - kept[-1] < 2.0:
            if marks[t] and not marks[kept[-1]]:
                kept[-1] = t
            continue
        kept.append(t)
    out: list[tuple[float, str]] = []
    prev = None
    for i, t in enumerate(kept):
        e = min(kept[i + 1] if i + 1 < len(kept) else song.end, t + 16.0)
        act = _activity(song, part, t, max(e, t + 1.0))
        kind = song.section_kind(t)
        if part in ("g", "b") and song.in_solo(part, t + 0.5) and act != "silent":
            choice = "play_solo"
        else:
            dist = by_act.get(act, {})
            sec = by_sec.get(kind, {})
            w = {}
            for k, n in dist.items():
                if k not in allowed or k == "play_solo":
                    continue
                if (act == "silent") != (k in IDLE):
                    continue
                f = ((sec.get(k, 0) + 1.0) / (total.get(k, 0) + 1.0) * sum(total.values())
                     / max(1.0, sum(sec.values()))) ** 0.5
                w[k] = n * f
            if not w:
                w = {"idle": 1.0} if act == "silent" else {"play": 1.0}
            choice = pick(w, rng)
        if choice and choice != prev:
            out.append((t, choice))
            prev = choice
    return out


CROWD_MOODS = ("crowd_realtime", "crowd_mellow", "crowd_normal", "crowd_intense")


def crowd_moods(song: Song, st: dict, rng: random.Random, moods: bool, claps: bool) -> list[tuple[float, str]]:
    cr = st["crowd"]
    out: list[tuple[float, str]] = []
    mood = clap = None
    starts = list(song.sections)
    if starts and starts[0][0] > song.music_start + 4:
        starts.insert(0, (song.music_start, starts[0][1]))
    for i, (s, kind) in enumerate(starts):
        if s >= song.end - 1:
            continue
        counts = cr["by_section"].get(kind, {})
        if moods:
            w = {k: n for k, n in counts.items() if k in CROWD_MOODS}
            m = pick(w, rng) or "crowd_normal"
            if m != mood:
                out.append((s, m))
                mood = m
            nsec = st["sections"].get(kind, {}).get("count", 1)
            for gesture in ("fists", "horns"):
                on = counts.get(f"crowd_{gesture}_on", 0)
                if on and rng.random() < on / max(1, nsec) * 1.5:
                    j = song.section_index(s)
                    _, e = song.section_span(j)
                    out.append((s, f"crowd_{gesture}_on"))
                    out.append((max(s + 1.0, e - 0.5), f"crowd_{gesture}_off"))
        if claps:
            cw = cr["clap_by_section"].get(kind, {})
            c = pick(cw, rng) or "crowd_noclap"
            if c != clap:
                out.append((s, c))
                clap = c
    return sorted(out, key=lambda x: x[0])


# --- the entry point ----------------------------------------------------------------------

def generate(tracks: dict[str, Track], tempo_track: Track, end_tick: int, notes: list[str],
             *, seed: str, stats: dict | None = None, out: dict | None = None) -> None:
    """Add a venue, performer moods and crowd moods to `tracks` (fix_midi's kept tracks,
    480 ticks per quarter) where the chart has none; one line per step in `notes`.
    Never raises: a step that fails is logged and leaves the tracks as they were.
    out: filled with the song model ("song"), the statistics ("stats") and, when one was
    generated, the venue ("venue"), for the song milo (venue_milo)."""
    try:
        st = stats or load_stats()
        song = Song(tracks, tempo_track, end_tick)
    except Exception as exc:  # noqa: BLE001
        notes.append(f"venue, moods: not generated ({type(exc).__name__}: {exc})")
        return
    if out is not None:
        out["song"], out["stats"] = song, st

    def rng_for(what: str) -> random.Random:
        return random.Random(f"{seed}:{what}")

    # 1. the venue
    try:
        if venue_has_cue(tracks.get("VENUE")):
            venue = tracks["VENUE"]
            if venue_rb2.has_rb2_forms(venue):
                # the chart's own, never filled in: only its RB2 forms rewritten for Deluxe
                try:
                    trial = copy.deepcopy(venue)
                    done = venue_rb2.translate(trial, tempo_track, rng_for("rb2_camera"))
                    trial.events = [e for e in trial.events if e.tick < end_tick]
                    tracks["VENUE"] = trial
                    what = ", ".join(f"{n} {k}" for k, n in done.items() if n)
                    notes.append(f"VENUE: the chart's own kept, its RB2 forms written as RB3's ({what})")
                except Exception as exc:  # noqa: BLE001
                    notes.append(f"VENUE: the chart's own kept as it is (RB2 forms not rewritten: "
                                 f"{type(exc).__name__}: {exc})")
            else:
                notes.append("VENUE: the chart's own kept")
        else:
            v = make_venue(song, st, rng_for)
            tracks["VENUE"] = venue_track(v, end_tick)
            if out is not None:
                out["venue"] = v
            directed = sum(1 for s in v.shots if s.directed)
            notes.append(
                f"VENUE: generated, {len(v.shots)} cuts ({directed} directed), {len(v.presets)} lighting "
                f"presets, {len(v.keyframes)} keyframes, {len(v.postprocs)} post-procs, "
                f"{len(v.spots)} spotlights, {len(v.fog)} fog, {len(v.bonusfx)} bonusfx"
                + (" (sections made every 8 bars: the chart has none)" if song.made_sections else ""))
    except Exception as exc:  # noqa: BLE001
        notes.append(f"VENUE: not generated ({type(exc).__name__}: {exc})")

    # 2. performer moods
    try:
        made: dict[str, list[tuple[float, str]]] = {}
        kept: list[str] = []
        for name, p in TRACK_PARTS.items():
            tr = tracks.get(name)
            if tr is None or p not in song.notes:
                continue
            if has_performer_moods(tr, p):
                kept.append(PART_NAMES[p])
                continue
            made[name] = performer_moods(song, p, st, rng_for(f"moods:{p}"))
        for name, evs in made.items():
            for t, text in evs:
                tracks[name].add_text(min(_tick(t), end_tick - 1), f"[{text}]")
        parts = ", ".join(f"{PART_NAMES[TRACK_PARTS[n]]} {len(e)}" for n, e in made.items())
        line = f"moods: generated ({parts})" if made else "moods: none generated"
        if kept:
            line += f"; the chart's own kept on {', '.join(kept)}"
        notes.append(line)
    except Exception as exc:  # noqa: BLE001
        notes.append(f"moods: not generated ({type(exc).__name__}: {exc})")

    # 3. crowd moods
    try:
        events = tracks.get("EVENTS")
        has_moods, has_claps = crowd_events_present(events)
        if events is None or (has_moods and has_claps):
            notes.append("crowd: the chart's own kept")
        else:
            evs = crowd_moods(song, st, rng_for("crowd"), not has_moods, not has_claps)
            for t, text in evs:
                events.add_text(min(_tick(t), end_tick - 1), f"[{text}]")
            n_m = sum(1 for _, x in evs if x not in V.CROWD_CLAP_EVENTS)
            n_c = len(evs) - n_m
            notes.append(f"crowd: generated {n_m} mood and {n_c} clap events"
                         + ("; the chart's own moods kept" if has_moods else "")
                         + ("; the chart's own claps kept" if has_claps else ""))
    except Exception as exc:  # noqa: BLE001
        notes.append(f"crowd: not generated ({type(exc).__name__}: {exc})")
