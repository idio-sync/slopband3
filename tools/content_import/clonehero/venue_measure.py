"""Measure the RB3 disc songs' venues into venue_stats.json (developer tool, run once).

usage: python tools/content_import/clonehero/venue_measure.py [--assets DIR] [--out FILE]

Reads the main ark (`<assets>/gen/main_xbox.hdr`, default the repo's `assets`), and for each
disc song pairs the venue in `songs/<s>/gen/<s>.milo_xbox` with `songs/<s>/<s>.mid`.

The venue is the milo's `song.anim` PropAnim: a list of PropKeys, each one property of
`BandDirector` (shot_bg/shot_bk/shot_gk, lightpreset, lightpreset_keyframe, postproc,
world_event, spot_<part>, stagekit_fog, crowd, <part>_intensity, part<n>_sing ...) with
(value, frame) keys. Frames are 30 per second of song time (checked: fog and keyframes land
on whole beats of the MIDI's tempo map), so a key's beat is the tempo map's tick at
frame / 30 seconds.

Only counts and frequencies over the game's own names are written: no song names, no
per-song venues.
"""
from __future__ import annotations

import argparse
import bisect
import collections
import json
import statistics
import struct
import sys
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "content_import.clonehero"

from ..rb12.miloinfo import decompress  # noqa: E402
from ..sources.ark import DirArk  # noqa: E402
from . import midi as M  # noqa: E402
from . import venue_names as V  # noqa: E402

FPS = 30.0
REPO = Path(__file__).resolve().parents[3]

# PropKeys key types (the u32 before each key list's revision)
KEY_FLOAT, KEY_COLOR, KEY_OBJECT, KEY_BOOL, KEY_QUAT, KEY_VECTOR3, KEY_SYMBOL = range(7)


# --- the milo's BandDirector PropAnim -------------------------------------------------

class _Reader:
    def __init__(self, b: bytes, p: int):
        self.b, self.p = b, p

    def u8(self) -> int:
        v = self.b[self.p]
        self.p += 1
        return v

    def u16(self) -> int:
        v = struct.unpack_from(">H", self.b, self.p)[0]
        self.p += 2
        return v

    def u32(self) -> int:
        v = struct.unpack_from(">I", self.b, self.p)[0]
        self.p += 4
        return v

    def f32(self) -> float:
        v = struct.unpack_from(">f", self.b, self.p)[0]
        self.p += 4
        return v

    def s(self) -> str:
        n = self.u32()
        if n > 4096:
            raise ValueError(f"string of {n} bytes at {self.p - 4}")
        v = self.b[self.p:self.p + n].decode("latin-1")
        self.p += n
        return v


def read_band_director(milo: bytes) -> dict[str, list[tuple[float, str]]]:
    """{property: [(frame, value), ...]} of a decompressed song milo's BandDirector PropAnim.

    Layout (big endian) of each PropKeys after the anim's u32 key-list count:
      u32 key type (6 symbol, 2 object), u32 rev, str target ('BandDirector'),
      u8 has-path, u16 node count (1), u32 line, u32 type 5 (symbol), str property,
      u32 interpolation, str interp handler, u32 unknown, u8 unknown, u32 key count,
      keys: symbol keys (str value, f32 frame); object keys (str dir, str object, f32 frame).
    """
    first = milo.find(b"\x00\x00\x00\x0cBandDirector")
    if first < 12:
        raise ValueError("no BandDirector keys")
    r = _Reader(milo, first - 12)
    count = r.u32()
    out: dict[str, list[tuple[float, str]]] = {}
    for _ in range(count):
        ktype = r.u32()
        r.u32()  # rev
        target = r.s()
        has_path = r.u8()
        prop = None
        if has_path:
            nodes = r.u16()
            r.u32()  # line
            for _n in range(nodes):
                ntype = r.u32()
                if ntype in (5, 0x12):  # symbol / string
                    val = r.s()
                    prop = val if prop is None else f"{prop}.{val}"
                else:  # int
                    val = r.u32()
                    prop = str(val) if prop is None else f"{prop}.{val}"
        r.u32()  # interpolation
        r.s()  # interp handler
        r.u32()
        r.u8()
        n = r.u32()
        keys: list[tuple[float, str]] = []
        for _k in range(n):
            if ktype == KEY_SYMBOL:
                val = r.s()
            elif ktype == KEY_OBJECT:
                r.s()
                val = r.s()
            else:
                raise ValueError(f"{target}.{prop}: key type {ktype} not read")
            keys.append((r.f32(), val))
        if target == "BandDirector" and prop:
            out[prop] = keys
    return out


# --- the song's MIDI as beats ----------------------------------------------------------

PART_TRACKS = {"g": "PART GUITAR", "b": "PART BASS", "d": "PART DRUMS", "k": "PART KEYS",
               "v": "PART VOCALS"}
PART_NAMES = {"g": "guitar", "b": "bass", "d": "drums", "k": "keys", "v": "vocals"}
GEMS = {"g": (96, 100), "b": (96, 100), "d": (96, 100), "k": (96, 100), "v": (36, 84)}
OVERDRIVE, SOLO = 116, 103
HOLD_BEATS = 2.0  # a note keeps its part "playing" this long at least
TEMPO_BANDS = (("slow", 0, 100), ("mid", 100, 130), ("fast", 130, 160), ("vfast", 160, 1000))


def tempo_band(bpm: float) -> str:
    for name, lo, hi in TEMPO_BANDS:
        if lo <= bpm < hi:
            return name
    return TEMPO_BANDS[-1][0]


class Song:
    """A disc song's MIDI, in beats (quarter notes)."""

    def __init__(self, data: bytes):
        md = M.parse(data)
        self.tpq = md.tpq
        self.tempo = M.TempoMap.from_track(md.tpq, md.tracks[0])
        sigs = M.time_signatures(md.tracks[0])
        self.bars = [t / md.tpq for t, down in M.beat_grid(md.tpq, sigs, md.tracks[0].last_tick()
                                                             + 100 * md.tpq * 4) if down]
        events = md.track("EVENTS")
        texts = [(t / md.tpq, x.strip().strip("[]").strip()) for t, x in (events.texts() if events else [])]
        self.end = next((t for t, x in texts if x == "end"), None)
        self.music_start = next((t for t, x in texts if x == "music_start"), 0.0)
        self.music_end = next((t for t, x in texts if x == "music_end"), self.end)
        self.sections: list[tuple[float, str]] = [
            (t, V.section_type(x)) for t, x in texts if x.startswith(("prc_", "section "))
        ]
        self.section_starts = [t for t, _ in self.sections]
        self.crowd_texts = [(t, x) for t, x in texts if x.startswith("crowd_")]
        self.coda = next((t for t, x in texts if x == "coda"), None)
        self.parts: dict[str, list[tuple[float, float]]] = {}
        self.part_texts: dict[str, list[tuple[float, str]]] = {}
        self.overdrive: list[tuple[float, float]] = []
        self.solos: dict[str, list[tuple[float, float]]] = {}
        for p, name in PART_TRACKS.items():
            tr = md.track(name)
            if tr is None:
                continue
            lo, hi = GEMS[p]
            notes = sorted((n.start / md.tpq, n.end / md.tpq) for n in tr.notes if lo <= n.pitch <= hi)
            if notes:
                self.parts[p] = notes
            self.part_texts[p] = [(t / md.tpq, x.strip().strip("[]").strip()) for t, x in tr.texts()]
            self.overdrive += [(n.start / md.tpq, n.end / md.tpq) for n in tr.notes if n.pitch == OVERDRIVE]
            self.solos[p] = [(n.start / md.tpq, n.end / md.tpq) for n in tr.notes if n.pitch == SOLO]
        self.overdrive.sort()
        last = max((e for notes in self.parts.values() for _, e in notes), default=0.0)
        if self.end is None:
            self.end = last
        if self.music_end is None:
            self.music_end = self.end
        # 0.25-beat activity grid per part
        self.grid_n = int(self.end * 4) + 8
        self.active: dict[str, bytearray] = {}
        self.onsets: dict[str, list[float]] = {}
        for p, notes in self.parts.items():
            g = bytearray(self.grid_n)
            for s, e in notes:
                for i in range(int(s * 4), min(self.grid_n, int(max(e, s + HOLD_BEATS) * 4) + 1)):
                    g[i] = 1
            self.active[p] = g
            self.onsets[p] = sorted({s for s, _ in notes})

    def beat_of_frame(self, frame: float) -> float:
        return self.tempo.tick(frame / FPS * 1000.0) / self.tpq

    def seconds(self, beat: float) -> float:
        return self.tempo.ms(beat * self.tpq) / 1000.0

    def bpm(self, beat: float) -> float:
        return 60_000_000 / self.tempo.tempo_at(int(beat * self.tpq))

    def section_at(self, beat: float) -> tuple[int, str]:
        i = bisect.bisect_right(self.section_starts, beat + 1e-6) - 1
        if not self.sections:
            return -1, "other"
        return max(i, 0), self.sections[max(i, 0)][1]

    def section_bounds(self, i: int) -> tuple[float, float]:
        s = self.sections[i][0]
        e = self.sections[i + 1][0] if i + 1 < len(self.sections) else self.music_end
        return s, e

    def nearest_section_start(self, beat: float) -> float:
        if not self.section_starts:
            return float("inf")
        i = bisect.bisect_left(self.section_starts, beat)
        cands = [self.section_starts[j] for j in (i - 1, i) if 0 <= j < len(self.section_starts)]
        return min((c - beat for c in cands), key=abs)  # >0: the start comes after

    def coverage(self, p: str, a: float, b: float) -> float:
        g = self.active.get(p)
        if g is None:
            return 0.0
        i0, i1 = int(a * 4), max(int(a * 4) + 1, int(b * 4))
        i1 = min(i1, self.grid_n)
        if i1 <= i0:
            return 0.0
        return sum(g[i0:i1]) / (i1 - i0)

    def playing(self, a: float, b: float, share: float = 0.5) -> str:
        """The parts playing over most of [a, b), as sorted letters ('bdgv')."""
        return "".join(p for p in "bdgkv" if self.coverage(p, a, b) >= share)

    def density(self, p: str, a: float, b: float) -> float:
        on = self.onsets.get(p, [])
        n = bisect.bisect_left(on, b) - bisect.bisect_left(on, a)
        return n / max(b - a, 1e-6)

    def on_bar(self, beat: float, tol: float = 0.1) -> bool:
        i = bisect.bisect_left(self.bars, beat - tol)
        return i < len(self.bars) and abs(self.bars[i] - beat) <= tol

    def in_spans(self, spans, beat: float, pad: float = 0.0) -> bool:
        return any(s - pad <= beat < e + pad for s, e in spans)


# --- statistics helpers ----------------------------------------------------------------

def _r(x: float, nd: int = 3) -> float:
    return round(float(x), nd)


def quantiles(xs: list[float]) -> dict:
    xs = sorted(xs)
    if not xs:
        return {"n": 0}

    def q(f: float) -> float:
        k = (len(xs) - 1) * f
        lo = int(k)
        hi = min(lo + 1, len(xs) - 1)
        return xs[lo] + (xs[hi] - xs[lo]) * (k - lo)

    return {"n": len(xs), "min": _r(xs[0]), "p05": _r(q(0.05)), "p10": _r(q(0.10)),
            "p25": _r(q(0.25)), "median": _r(q(0.5)), "p75": _r(q(0.75)), "p90": _r(q(0.9)),
            "max": _r(xs[-1])}


def shares(counter: dict, nd: int = 4) -> dict:
    total = sum(counter.values())
    if not total:
        return {}
    return {k: round(v / total, nd) for k, v in sorted(counter.items(), key=lambda kv: (-kv[1], kv[0]))}


def nested_shares(d: dict) -> dict:
    return {k: shares(v) for k, v in sorted(d.items())}


def counts(counter: dict) -> dict:
    return {k: v for k, v in sorted(counter.items(), key=lambda kv: (-kv[1], kv[0]))}


def nested_counts(d: dict) -> dict:
    return {k: counts(v) for k, v in sorted(d.items())}


def changes(song: Song, keys: list[tuple[float, str]]) -> list[tuple[float, float, str, str]]:
    """A key list as its value changes: (blend start beat, change beat, from, to).

    The disc anims hold the old value with a key where a blend starts and put the new value
    where it ends; a change with no holding key before it counts as a cut (0 beats).
    """
    out = []
    keys = sorted(keys)
    cur, prev_beat, changed_at = None, None, None
    for frame, val in keys:
        b = song.beat_of_frame(frame)
        if val != cur:
            held = cur is not None and prev_beat is not None and prev_beat != changed_at
            out.append((prev_beat if held else b, b, cur, val))
            cur, changed_at = val, b
        prev_beat = b
    return out


def segments(song: Song, keys, end: float) -> list[tuple[float, float, str]]:
    """(start beat, end beat, value) runs of a key list, each from its change."""
    ch = changes(song, keys)
    out = []
    for i, (_, b, _, val) in enumerate(ch):
        e = ch[i + 1][1] if i + 1 < len(ch) else end
        if e > b:
            out.append((b, e, val))
    return out


LINEUP_PROPS = ("shot_bk", "shot_gk", "shot_5")
LEAD_BEATS = 0.125
LEAD_KEYS = ("lightpreset", "lightpreset_keyframe", "postproc")


def lighting_lead(song: Song, bd) -> float:
    """How far ahead of the beat grid a song's lighting keys sit: 0, or LEAD_BEATS.

    About two thirds of the disc venues (the ones with Stage Kit fog keys) put lighting
    presets, keyframes and post-procs an eighth of a beat early; the rest put them on the grid.
    """
    beats = [song.beat_of_frame(f) for f, _ in bd.get("lightpreset_keyframe", []) + bd.get("lightpreset", [])
             if f > 0]

    def on_grid(lead: float) -> int:
        return sum(1 for b in beats if abs((b + lead) * 4 - round((b + lead) * 4)) <= 0.2)

    return LEAD_BEATS if beats and on_grid(LEAD_BEATS) > on_grid(0.0) else 0.0


def shifted(song: Song, keys, lead: float):
    if not lead:
        return keys
    return [(song.tempo.ms((song.beat_of_frame(f) + lead) * song.tpq) / 1000.0 * FPS if f > 0 else f, v)
            for f, v in keys]


# --- the measurement -------------------------------------------------------------------

class Stats:
    def __init__(self):
        dd = lambda: collections.defaultdict(collections.Counter)  # noqa: E731
        self.songs = 0
        self.minutes = 0.0
        self.lead_songs = collections.Counter()
        self.style = "grid"
        self.section_count = collections.Counter()
        self.section_bars = collections.defaultdict(list)
        # lighting
        self.preset_beats = dd()
        self.preset_at_section_start = dd()
        self.preset_changes_by_section = dd()
        self.preset_change_offsets = []
        self.preset_changes_mid = collections.Counter()
        self.section_start_has_change = collections.Counter()
        self.changes_per_section = collections.defaultdict(list)
        self.preset_blend = collections.defaultdict(list)
        self.preset_len = collections.defaultdict(list)
        self.keyframes = collections.defaultdict(lambda: collections.defaultdict(lambda: [0, 0.0]))
        self.keyframe_gap = collections.Counter()
        self.keyframe_on_beat = collections.Counter()
        self.first_preset_beat = []
        # camera
        self.shot_beats = collections.defaultdict(list)
        self.shot_secs = collections.defaultdict(list)
        self.shot_beats_by_section = collections.defaultdict(list)
        self.group_by_section = dd()
        self.group_by_tempo = dd()
        self.group_by_playing = dd()
        self.shot_names = collections.Counter()
        self.distance_by_group = dd()
        self.focus_active = collections.Counter()
        self.part_active = collections.Counter()
        self.single_focus_inactive = collections.Counter()
        self.cut_grid = dd()
        self.zero_shots = 0
        self.cut_at_section = collections.Counter()
        self.directed = collections.Counter()
        self.directed_by_section = dd()
        self.directed_where = collections.Counter()
        self.directed_beats = []
        self.directed_per_song = []
        self.directed_gap = []
        self.lineups = {p: collections.defaultdict(collections.Counter) for p in LINEUP_PROPS}
        # post-processing
        self.pp_beats = dd()
        self.pp_changes = dd()
        self.pp_blend = []
        self.pp_held = collections.defaultdict(list)
        self.pp_per_song = []
        self.pp_where = collections.Counter()
        # world events, spots, fog, crowd, performers
        self.bonusfx_per_song = []
        self.bonusfx_by_section = collections.Counter()
        self.bonusfx_where = collections.Counter()
        self.legacy_world = collections.Counter()
        self.spot = collections.defaultdict(lambda: {"on": 0, "beats": [], "by_section": collections.Counter(),
                                                     "where": collections.Counter()})
        self.fog_songs = 0
        self.fog_on_by_section = collections.Counter()
        self.fog_beats = []
        self.fog_where = collections.Counter()
        self.fog_per_song = []
        self.crowd_by_section = dd()
        self.crowd_where = collections.Counter()
        self.clap_by_section = dd()
        self.performer_by_section = collections.defaultdict(dd)
        self.performer_by_activity = collections.defaultdict(dd)
        self.performer_where = collections.Counter()
        self.performer_per_song = collections.defaultdict(list)

    # -- per song --

    def add(self, song: Song, bd: dict[str, list[tuple[float, str]]]):
        self.songs += 1
        lead = lighting_lead(song, bd)
        self.lead_songs[str(lead)] += 1
        self.style = "lead" if lead else "grid"
        bd = {k: shifted(song, v, lead) if k in LEAD_KEYS else v for k, v in bd.items()}
        start, end = song.music_start, song.music_end
        minutes = (song.seconds(end) - song.seconds(start)) / 60.0
        self.minutes += minutes
        for i, (s, kind) in enumerate(song.sections):
            a, b = song.section_bounds(i)
            self.section_count[kind] += 1
            nb = sum(1 for x in song.bars if a - 1e-6 <= x < b - 1e-6)
            self.section_bars[kind].append(nb)
        self._lighting(song, bd, end)
        self._camera(song, bd.get("shot_bg", []), end)
        self._lineups(bd)
        self._postproc(song, bd.get("postproc", []), end, minutes)
        self._world(song, bd, end)
        self._moods(song, bd)

    def _lighting(self, song, bd, end):
        presets = bd.get("lightpreset", [])
        ch = changes(song, presets)
        segs = segments(song, presets, end)
        for a, b, p in segs:
            for i in range(len(song.sections)):
                s, e = song.section_bounds(i)
                ov = min(b, e) - max(a, s)
                if ov > 0:
                    self.preset_beats[song.sections[i][1]][p] += ov
            if b - a > 0 and a > 0:
                self.preset_len[p].append(b - a)
        n_by_sec = collections.Counter()
        real = [(bs, b, frm, to) for bs, b, frm, to in ch if b > 0.5]
        if real:
            self.first_preset_beat.append(real[0][1])
        for bs, b, frm, to in real:
            si, kind = song.section_at(b)
            self.preset_changes_by_section[kind][to] += 1
            n_by_sec[si] += 1
            self.preset_blend[to].append(b - bs)
            off = song.nearest_section_start(b)
            if abs(off) <= 2.0:
                self.preset_change_offsets.append(round(-off * 4) / 4)  # + : after the start
            else:
                self.preset_changes_mid["on_bar" if song.on_bar(b, 0.15) else
                                        "on_beat" if abs(b - round(b)) <= 0.1 else "off_beat"] += 1
        for i, (s, kind) in enumerate(song.sections):
            has = any(abs(b - s) <= 1.0 for _, b, _, _ in real)
            self.section_start_has_change["yes" if has else "no"] += 1
            self.changes_per_section[kind].append(n_by_sec.get(i, 0))
            # preset in force a beat into the section
            cur = None
            for a, b, p in segs:
                if a <= s + 1.0 < b:
                    cur = p
            if cur:
                self.preset_at_section_start[kind][cur] += 1
        # keyframes
        kf = sorted(song.beat_of_frame(f) for f, v in bd.get("lightpreset_keyframe", []) if v != "none" and f > 0)
        for x, y in zip(kf, kf[1:]):
            self.keyframe_gap[min(round((y - x) * 4) / 4, 16.0)] += 1
        for x in kf:
            self.keyframe_on_beat["on_beat" if abs(x - round(x)) <= 0.1 else
                                  "half_beat" if abs(x * 2 - round(x * 2)) <= 0.2 else "off"] += 1
        for a, b, p in segs:
            if a <= 0 and b <= song.music_start:
                continue
            n = sum(1 for x in kf if a <= x < b)
            band = tempo_band(song.bpm((a + b) / 2))
            for key in (band, "all"):
                rec = self.keyframes[p][key]
                rec[0] += n
                rec[1] += b - a

    def _camera(self, song, keys, end):
        cuts = sorted((song.beat_of_frame(f), v) for f, v in keys if v and v != "TEST_CAM")
        # merge repeats of one shot
        merged = []
        for b, v in cuts:
            if merged and merged[-1][1] == v:
                continue
            merged.append((b, v))
        n_dir = 0
        last_dir = None
        for i, (b, v) in enumerate(merged):
            e = merged[i + 1][0] if i + 1 < len(merged) else end
            if e - b < 1 / 16:  # two keys on one frame: the later one wins
                self.zero_shots += 1
                continue
            length = e - b
            secs = song.seconds(e) - song.seconds(b)
            si, kind = song.section_at(b)
            band = tempo_band(song.bpm(b))
            self.shot_names[v] += 1
            if b > 0.5:
                self.cut_grid[self.style]["on_bar" if song.on_bar(b, 0.15) else
                              "on_beat" if abs(b - round(b)) <= 0.1 else
                              "half_beat" if abs(b * 2 - round(b * 2)) <= 0.2 else "off"] += 1
                off = song.nearest_section_start(b)
                self.cut_at_section["at_start" if abs(off) <= 1.0 else "within"] += 1
            if v.startswith("directed_"):
                n_dir += 1
                self.directed[v] += 1
                self.directed_by_section[kind][v] += 1
                self.directed_beats.append(length)
                if last_dir is not None:
                    self.directed_gap.append(b - last_dir)
                last_dir = b
                where = []
                if b - song.music_start <= 8:
                    where.append("song_start")
                if abs(song.nearest_section_start(b)) <= 1.0:
                    where.append("section_start")
                if any(song.in_spans(s, b) for s in song.solos.values()):
                    where.append("in_solo")
                if song.coda is not None and b >= song.coda:
                    where.append("big_rock_ending")
                if song.in_spans(song.overdrive, b, 1.0):
                    where.append("overdrive")
                if si == len(song.sections) - 1:
                    where.append("last_section")
                if b >= song.music_end - 8:
                    where.append("song_end")
                self.directed_where["total"] += 1
                for w in where:
                    self.directed_where[w] += 1
                group = "directed"
            else:
                group = V.shot_group(v) or "other"
                if b > 0.5:  # the opening shot runs over the count-in
                    self.shot_beats[band].append(length)
                    self.shot_beats["all"].append(length)
                    self.shot_secs[band].append(secs)
                    self.shot_secs["all"].append(secs)
                    self.shot_beats_by_section[kind].append(length)
                self.distance_by_group[group][V.shot_distance(v) or "?"] += 1
                playing = song.playing(b, e).replace("k", "")  # this lineup has no keys
                self.group_by_playing[playing or "none"][group] += 1
                parts = V.shot_parts(v) or ()
                for p in "bdgv":
                    if p in playing:
                        self.part_active[p] += 1
                        if p in parts:
                            self.focus_active[p] += 1
                if len(parts) == 1:
                    self.single_focus_inactive["inactive" if parts[0] not in playing else "active"] += 1
            self.group_by_section[kind][group] += 1
            self.group_by_tempo[band][group] += 1
        self.directed_per_song.append(n_dir)

    def _lineups(self, bd):
        """What each other lineup has where shot_bg cuts: its key on the same frame ('' when
        it has none there: the shot runs on)."""
        bg = sorted((f, v) for f, v in bd.get("shot_bg", []) if v and v != "TEST_CAM")
        for prop in LINEUP_PROPS:
            other = sorted(bd.get(prop, []))
            if len(other) < 3:
                continue  # the song left this lineup empty
            frames = [f for f, _ in other]
            for f, v in bg:
                i = bisect.bisect_left(frames, f - 2.0)
                near = [j for j in range(i, min(i + 3, len(other))) if abs(frames[j] - f) <= 2.0]
                got = other[min(near, key=lambda j: abs(frames[j] - f))][1] if near else ""
                self.lineups[prop][v][got] += 1

    def _postproc(self, song, keys, end, minutes):
        keys = [(f, v or "none") for f, v in keys]
        ch = [c for c in changes(song, keys) if c[1] > 0.5]
        segs = segments(song, keys, end)
        for a, b, p in segs:
            for i in range(len(song.sections)):
                s, e = song.section_bounds(i)
                ov = min(b, e) - max(a, s)
                if ov > 0:
                    self.pp_beats[song.sections[i][1]][p] += ov
            if a > 0.5:
                self.pp_held[p].append(b - a)
        for bs, b, frm, to in ch:
            _, kind = song.section_at(b)
            self.pp_changes[kind][to] += 1
            self.pp_blend.append(b - bs)
            self.pp_where["at_section_start" if abs(song.nearest_section_start(b)) <= 1.0 else
                          "on_bar" if song.on_bar(b, 0.15) else "other"] += 1
        self.pp_per_song.append(len(ch) / max(minutes, 0.5))

    def _world(self, song, bd, end):
        n_fx = 0
        for f, v in bd.get("world_event", []):
            b = song.beat_of_frame(f)
            if v == "bonusfx":
                n_fx += 1
                _, kind = song.section_at(b)
                self.bonusfx_by_section[kind] += 1
                self.bonusfx_where["total"] += 1
                if abs(song.nearest_section_start(b)) <= 1.0:
                    self.bonusfx_where["section_start"] += 1
                if song.on_bar(b, 0.15):
                    self.bonusfx_where["on_bar"] += 1
                if song.in_spans(song.overdrive, b, 0.0):
                    self.bonusfx_where["in_overdrive_phrase"] += 1
                if any(abs(e - b) <= 2.0 for _, e in song.overdrive):
                    self.bonusfx_where["near_overdrive_end"] += 1
                if song.coda is not None and b >= song.coda:
                    self.bonusfx_where["big_rock_ending"] += 1
            elif v not in ("none", ""):
                self.legacy_world[v] += 1
        self.bonusfx_per_song.append(n_fx)
        for part, prop in (("bass", "spot_bass"), ("drums", "spot_drums"), ("guitar", "spot_guitar"),
                           ("keys", "spot_keyboard"), ("vocals", "spot_vocal")):
            rec = self.spot[part]
            letter = {"bass": "b", "drums": "d", "guitar": "g", "keys": "k", "vocals": "v"}[part]
            for a, b, v in segments(song, bd.get(prop, []), end):
                if v != "on":
                    continue
                rec["on"] += 1
                rec["beats"].append(b - a)
                _, kind = song.section_at(a)
                rec["by_section"][kind] += 1
                rec["where"]["total"] += 1
                if song.in_spans(song.solos.get(letter, []), a + 0.5):
                    rec["where"]["in_part_solo"] += 1
                if song.coverage(letter, a, b) >= 0.5:
                    rec["where"]["part_playing"] += 1
                if abs(song.nearest_section_start(a)) <= 1.0:
                    rec["where"]["section_start"] += 1
        fog = [(a, b) for a, b, v in segments(song, bd.get("stagekit_fog", []), end) if v == "on"]
        self.fog_per_song.append(len(fog))
        if fog:
            self.fog_songs += 1
        for a, b in fog:
            _, kind = song.section_at(a)
            self.fog_on_by_section[kind] += 1
            self.fog_beats.append(b - a)
            self.fog_where["total"] += 1
            if abs(song.nearest_section_start(a)) <= 1.0:
                self.fog_where["on_at_section_start"] += 1
            if abs(song.nearest_section_start(b)) <= 1.0:
                self.fog_where["off_at_section_start"] += 1
            if song.on_bar(a, 0.15):
                self.fog_where["on_bar"] += 1

    def _moods(self, song, bd):
        for f, v in bd.get("crowd", []):
            b = song.beat_of_frame(f)
            _, kind = song.section_at(b)
            self.crowd_by_section[kind][v] += 1
            if b > 0.5:
                self.crowd_where["total"] += 1
                if abs(song.nearest_section_start(b)) <= 1.0:
                    self.crowd_where["section_start"] += 1
        for b, v in song.crowd_texts:
            if v in V.CROWD_CLAP_EVENTS:
                _, kind = song.section_at(b)
                self.clap_by_section[kind][v] += 1
        for p, texts in song.part_texts.items():
            part = PART_NAMES[p]
            allowed = V.PERFORMER_EVENTS_BY_PART[part]
            ev = [(b, v) for b, v in texts if v in allowed]
            self.performer_per_song[part].append(len(ev))
            for i, (b, v) in enumerate(ev):
                _, kind = song.section_at(b)
                self.performer_by_section[part][kind][v] += 1
                nxt = ev[i + 1][0] if i + 1 < len(ev) else song.music_end
                e = min(nxt, b + 16.0)
                if e <= b:
                    e = b + 1.0
                cov = song.coverage(p, b, e)
                dens = song.density(p, b, e)
                act = ("silent" if cov < 0.1 else "low" if dens < 1.0 else
                       "mid" if dens < 2.0 else "high")
                self.performer_by_activity[part][act][v] += 1
                if b > 0.5:
                    self.performer_where["total"] += 1
                    if abs(song.nearest_section_start(b)) <= 1.0:
                        self.performer_where["section_start"] += 1

    # -- the table --

    def table(self) -> dict:
        per_min = lambda n: _r(n / self.minutes, 3)  # noqa: E731
        kf = {}
        for p, bands in sorted(self.keyframes.items()):
            kf[p] = {band: {"per_beat": _r(n / beats, 3) if beats else 0.0, "beats": round(beats)}
                     for band, (n, beats) in sorted(bands.items()) if beats >= 8}
        strobe = {}
        for p in V.STROBE_PRESETS + V.BLACKOUT_PRESETS:
            by = {k: c[p] for k, c in sorted(self.preset_changes_by_section.items()) if c[p]}
            strobe[p] = {"changes": sum(by.values()), "per_minute": per_min(sum(by.values())),
                         "by_section": by, "beats": quantiles(self.preset_len.get(p, []))}
        pp_names = sorted({p for c in self.pp_beats.values() for p in c})
        harsh = {}
        for p in V.HARSH_POSTPROCS:
            n = sum(c[p] for c in self.pp_changes.values())
            harsh[p] = {"changes": n, "per_minute": per_min(n),
                        "by_section": {k: c[p] for k, c in sorted(self.pp_changes.items()) if c[p]}}
        spots = {}
        for part, rec in sorted(self.spot.items()):
            spots[part] = {"per_minute": per_min(rec["on"]), "on": rec["on"],
                           "beats": quantiles(rec["beats"]), "by_section": counts(rec["by_section"]),
                           "where": counts(rec["where"])}
        return {
            "about": (
                "Measured from the Rock Band 3 disc songs' venues (each song milo's BandDirector "
                "PropAnim, frames at 30 per second) against their MIDIs (tempo map, [prc_*] "
                "sections, expert gems, overdrive 116, solos 103, performer and crowd events). "
                "Counts and shares over the game's own names only. Beats are quarter notes. "
                "Written by tools/content_import/clonehero/venue_measure.py."),
            "songs": self.songs,
            "minutes": _r(self.minutes, 1),
            "tempo_bands_bpm": {n: [lo, hi] for n, lo, hi in TEMPO_BANDS},
            "timing": {
                "frames_per_second": FPS,
                "lighting_lead_beats_songs": counts(self.lead_songs),
                "note": ("Key frames are song seconds x 30. Lighting presets, keyframes and post-procs "
                         "sit on the beat grid in some venues ('grid') and an eighth of a beat early in "
                         "the rest ('lead'); they are measured moved onto the grid. Camera cuts sit on "
                         "the grid in 'grid' venues and spread around it in 'lead' ones (cut_grid)."),
            },
            "vocabulary": {
                "lighting_presets": list(V.LIGHTING_PRESETS),
                "strobe_presets": list(V.STROBE_PRESETS),
                "blackout_presets": list(V.BLACKOUT_PRESETS),
                "coop_shots": list(V.COOP_SHOTS),
                "directed_shots": list(V.DIRECTED_SHOTS),
                "performer_events": {k: list(v) for k, v in V.PERFORMER_EVENTS_BY_PART.items()},
                "crowd_events": list(V.CROWD_EVENTS) + list(V.CROWD_CLAP_EVENTS),
                "postproc_notes": {str(k): v for k, v in V.POSTPROC_NOTES.items()},
                "section_types": list(V.SECTION_TYPES),
            },
            "sections": {k: {"count": self.section_count[k], "bars": quantiles(self.section_bars[k])}
                         for k in sorted(self.section_count)},
            "lighting": {
                "preset_beat_share_by_section": nested_shares(self.preset_beats),
                "preset_at_section_start": nested_counts(self.preset_at_section_start),
                "preset_changes_by_section": nested_counts(self.preset_changes_by_section),
                "changes_per_minute": per_min(sum(sum(c.values()) for c in self.preset_changes_by_section.values())),
                "changes_per_section": {k: quantiles(v) | {"mean": _r(statistics.fmean(v), 2)}
                                        for k, v in sorted(self.changes_per_section.items())},
                "section_start_has_change": counts(self.section_start_has_change),
                "change_offset_from_section_start_beats": {
                    str(k): v for k, v in sorted(collections.Counter(self.preset_change_offsets).items())},
                "mid_section_change_grid": counts(self.preset_changes_mid),
                "first_change_beat": quantiles(self.first_preset_beat),
                "blend_beats": {p: quantiles(v) for p, v in sorted(self.preset_blend.items())},
                "preset_beats": {p: quantiles(v) for p, v in sorted(self.preset_len.items())},
                "keyframes_per_beat": kf,
                "keyframe_gap_beats": {str(k): v for k, v in sorted(self.keyframe_gap.items())},
                "keyframe_grid": counts(self.keyframe_on_beat),
                "strobe_and_blackout": strobe,
            },
            "camera": {
                "lineup": "shot_bg (the band without keys; a MIDI venue writes this lineup)",
                "shot_beats_by_tempo": {k: quantiles(v) for k, v in sorted(self.shot_beats.items())},
                "shot_seconds_by_tempo": {k: quantiles(v) for k, v in sorted(self.shot_secs.items())},
                "shot_beats_by_section": {k: quantiles(v) for k, v in sorted(self.shot_beats_by_section.items())},
                "group_share_by_section": nested_shares(self.group_by_section),
                "group_share_by_tempo": nested_shares(self.group_by_tempo),
                "group_share_by_playing": {k: shares(v) | {"n": sum(v.values())}
                                           for k, v in sorted(self.group_by_playing.items())
                                           if sum(v.values()) >= 20},
                "distance_share_by_group": nested_shares(self.distance_by_group),
                "focus_given_playing": {PART_NAMES[p]: _r(self.focus_active[p] / self.part_active[p], 4)
                                        for p in "bdgv" if self.part_active[p]},
                "single_part_shot_on_silent_part": shares(self.single_focus_inactive),
                "cut_grid": nested_counts(self.cut_grid),
                "same_frame_cuts_dropped": self.zero_shots,
                "cut_at_section_start": counts(self.cut_at_section),
                "shots": counts(self.shot_names),
                "lineups": {
                    "note": ("For each shot_bg value, the other lineups' value within 2 frames "
                             "(shot_bk: no guitarist, shot_gk: no bassist, shot_5: all five; '': "
                             "no key there)."),
                    **{p: nested_counts(c) for p, c in self.lineups.items()}},
                "directed": {
                    "per_minute": per_min(sum(self.directed.values())),
                    "per_song": quantiles(self.directed_per_song),
                    "names": counts(self.directed),
                    "by_section": nested_counts(self.directed_by_section),
                    "where": counts(self.directed_where),
                    "beats": quantiles(self.directed_beats),
                    "gap_beats": quantiles(self.directed_gap),
                },
            },
            "postproc": {
                "beat_share_by_section": nested_shares(self.pp_beats),
                "changes_by_section": nested_counts(self.pp_changes),
                "changes_per_minute": quantiles(self.pp_per_song),
                "blend_beats": quantiles(self.pp_blend),
                "cut_share": _r(sum(1 for x in self.pp_blend if x < 0.5) / max(1, len(self.pp_blend)), 3),
                "held_beats": {p: quantiles(v) for p, v in sorted(self.pp_held.items())},
                "where": counts(self.pp_where),
                "midi_expressible": [p for p in pp_names if p in V.POSTPROC_NOTE_BY_NAME],
                "harsh": harsh,
            },
            "bonusfx": {
                "per_minute": per_min(sum(self.bonusfx_per_song)),
                "per_song": quantiles(self.bonusfx_per_song),
                "songs_with": sum(1 for n in self.bonusfx_per_song if n),
                "by_section": counts(self.bonusfx_by_section),
                "where": counts(self.bonusfx_where),
            },
            "legacy_world_events": counts(self.legacy_world),
            "spotlights": spots,
            "fog": {
                "songs_with": self.fog_songs,
                "per_song": quantiles(self.fog_per_song),
                "per_minute": per_min(sum(self.fog_per_song)),
                "on_by_section": counts(self.fog_on_by_section),
                "on_beats": quantiles(self.fog_beats),
                "where": counts(self.fog_where),
            },
            "crowd": {
                "by_section": nested_counts(self.crowd_by_section),
                "where": counts(self.crowd_where),
                "clap_by_section": nested_counts(self.clap_by_section),
            },
            "performers": {
                "by_section": {p: nested_counts(v) for p, v in sorted(self.performer_by_section.items())},
                "by_activity": {p: nested_counts(v) for p, v in sorted(self.performer_by_activity.items())},
                "activity_classes": "silent: notes cover <10% of the span to the next event (<=16 "
                                    "beats); else low <1, mid <2, high >=2 notes per beat",
                "per_song": {p: quantiles(v) for p, v in sorted(self.performer_per_song.items())},
                "where": counts(self.performer_where),
            },
        }


def disc_songs(ark: DirArk) -> list[str]:
    names = set()
    for p in ark.list():
        parts = p.split("/")
        if len(parts) == 4 and parts[0] == "songs" and parts[2] == "gen" and parts[3] == f"{parts[1]}.milo_xbox":
            if f"songs/{parts[1]}/{parts[1]}.mid" in ark.entries:
                names.add(parts[1])
    return sorted(names)


def measure(assets: Path, log=print) -> dict:
    ark = DirArk(assets, assets / "gen" / "main_xbox.hdr")
    stats = Stats()
    for name in disc_songs(ark):
        _, milo = decompress(ark.read(f"songs/{name}/gen/{name}.milo_xbox"))
        try:
            bd = read_band_director(milo)
        except ValueError as e:
            log(f"skip {name}: {e}")
            continue
        stats.add(Song(ark.read(f"songs/{name}/{name}.mid")), bd)
    log(f"{stats.songs} songs, {stats.minutes:.0f} minutes")
    return stats.table()


def dumps(obj, indent: int = 0) -> str:
    """JSON with one line per leaf object (all values scalars), so diffs stay readable."""
    if isinstance(obj, dict) and any(isinstance(v, (dict, list)) and v for v in obj.values()):
        pad = " " * (indent + 1)
        items = [f"{pad}{json.dumps(k)}: {dumps(v, indent + 1)}" for k, v in obj.items()]
        return "{\n" + ",\n".join(items) + "\n" + " " * indent + "}"
    if isinstance(obj, list) and any(isinstance(v, (dict, list)) for v in obj):
        pad = " " * (indent + 1)
        return "[\n" + ",\n".join(pad + dumps(v, indent + 1) for v in obj) + "\n" + " " * indent + "]"
    return json.dumps(obj, ensure_ascii=False)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--assets", type=Path, default=REPO / "assets",
                    help="folder holding gen/main_xbox.hdr (default: the repo's assets)")
    ap.add_argument("--out", type=Path, default=Path(__file__).with_name("venue_stats.json"))
    args = ap.parse_args(argv)
    table = measure(args.assets)
    args.out.write_text(dumps(table) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
