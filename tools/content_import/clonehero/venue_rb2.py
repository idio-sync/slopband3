"""A chart's own RB2-form VENUE in the forms the game reads for a converted song (pure stdlib).

Rock Band 2 era venues (and the Clone Hero charts made from them) write the camera as note 60
cuts with focus notes 61-64 and flag notes 70-73 held over the shot, directed cuts as
`[do_directed_cut <name>]` / `[do_optional_cut <name>]`, post-processing as notes 96-110, and
lighting keyframes as notes 48-50. A converted song is `(version 30)`, and Rock Band 3 Deluxe
reads a version-30 VENUE only in Rock Band 3's text forms (venue_gen's docstring), so those
would all be ignored: `translate` rewrites them into the text forms, as vanilla Rock Band 3's
version-29-and-below parsers (config/gen/midi_parsers.dtb) would have read them:

- world_camera_parser: a cut's shot is keyed 0.125 beats after its note 60 (CAMERA_OFFSET),
  once the next event comes, with the flags of the notes held over it (a flag is dropped at
  the first cut at or after its note's end); its category is BandDirector's midi_shot_cat of
  those flags (venue_names.midi_shot_cat_pick, drawn once here, seeded, where the game draws
  at load). A directed cut keys its shot where it is (`directed_guitar_cam` and the like are
  randomised between their variants the same way), and the shot category of the flags then
  in force 0.125 seconds later (its "pad"), again once the next event comes.
- world_postproc_parser: a note's effect starts 0.15 beats before it; under half a beat it
  is a cut, longer a blend over the note (written as venue_gen.postproc_texts writes one).
- world_lighting_pst_keyframes: 48 next, 49 prev, 50 first.
- world_lighting_presets: the legacy `[verse]` / `[chorus]` as `[lighting (verse)]` /
  `[lighting (chorus)]`.

Everything else on the track (lighting texts, spotlights, singalong, bonusfx, fog, anything
unknown) is kept as it is. The translated notes and texts are taken out.
"""
from __future__ import annotations

import random
import re

from . import venue_names as V
from .midi import TempoMap, Track

TPQ = 480
CAMERA_OFFSET = -0.125            # beats; the shot is keyed at the cut minus this
POSTPROC_OFFSET = 0.15            # beats a post-proc note's effect starts early
DIRCUT_PAD_SECONDS = 0.125
CAMERA_NOTES = (V.CUT_NOTE,) + tuple(V.FOCUS_NOTES.values()) + (
    V.FLAG_NO_BEHIND, V.FLAG_FORCE_FAR, V.FLAG_FORCE_CLOSEUP, V.FLAG_NO_CLOSEUP)
KEYFRAMES = {v: k for k, v in V.KEYFRAME_NOTES.items()}
_DIRCUT = re.compile(r"^\[?\s*(do_directed_cut|do_optional_cut)\s+([A-Za-z0-9_]+)\s*\]?$")
_LEGACY_PRESET = re.compile(r"^\[?\s*(verse|chorus)\s*\]?$", re.IGNORECASE)
INF = float("inf")


def has_rb2_forms(track: Track | None) -> bool:
    if track is None:
        return False
    rb2_notes = set(CAMERA_NOTES) | set(KEYFRAMES) | set(V.POSTPROC_NOTES)
    if any(n.pitch in rb2_notes for n in track.notes):
        return True
    return any(_DIRCUT.match(x.strip()) or _LEGACY_PRESET.match(x.strip()) for _, x in track.texts())


def _op(pitch: int) -> int:
    """CAM_BITS index of a focus or flag note (world_camera_parser's $op)."""
    return pitch - (61 if pitch < 70 else 66)


def camera_shots(track: Track, tempo: TempoMap, rnd: random.Random) -> list[tuple[float, str]]:
    """(beat, shot) keys world_camera_parser makes of the track's camera notes and directed
    cut texts, the categories drawn with `rnd`."""
    def seconds(beat: float) -> float:
        return tempo.ms(beat * TPQ) / 1000.0

    def beat_at(sec: float) -> float:
        return tempo.tick(sec * 1000.0) / TPQ

    events: list[tuple[float, int, object]] = []
    for n in track.notes:
        if n.pitch in CAMERA_NOTES:
            events.append((n.start / TPQ, 0, n))
    for tick, text in track.texts():
        m = _DIRCUT.match(text.strip())
        if m:
            events.append((tick / TPQ, 1, m.group(2)))
    events.sort(key=lambda e: (e[0], e[1]))

    st = {"flags": 0, "last": INF, "pad": INF, "ends": [0.0] * 8}
    out: list[tuple[float, str]] = []

    def drop_flags(at: float) -> None:
        for i in range(8):
            if at >= st["ends"][i]:
                st["flags"] &= ~V.CAM_BITS[i]
                st["ends"][i] = INF

    def add_shot() -> None:
        drop_flags(st["last"])
        out.append((st["last"] - CAMERA_OFFSET, V.midi_shot_cat_pick(st["flags"], rnd)))
        st["last"] = INF

    def add_pad() -> None:
        drop_flags(st["pad"])
        out.append((st["pad"], V.midi_shot_cat_pick(st["flags"], rnd)))
        st["pad"] = INF

    def check(at: float) -> None:
        if st["pad"] < st["last"]:
            if at > st["pad"]:
                add_pad()
            if at > st["last"]:
                add_shot()
        else:
            if at > st["last"]:
                add_shot()
            if at > st["pad"]:
                add_pad()

    for start, kind, ev in events:
        check(start)
        if kind == 0:
            if ev.pitch == V.CUT_NOTE:
                st["last"] = start
            else:
                op = _op(ev.pitch)
                st["flags"] |= V.CAM_BITS[op]
                st["ends"][op] = ev.end / TPQ
        else:
            st["pad"] = beat_at(seconds(start) + DIRCUT_PAD_SECONDS)
            name = ev
            if name in V.DIRECTED_CUT_VARIANTS:
                name = rnd.choice(V.DIRECTED_CUT_VARIANTS[name])
            out.append((start, name))
    check(INF)
    return out


def postprocs(track: Track) -> list[tuple[float, float, str]]:
    """(beat, blend, effect) for the post-proc notes, as venue_gen.postproc_texts takes them."""
    out = []
    for n in sorted(track.notes, key=lambda n: (n.start, n.pitch)):
        if n.pitch not in V.POSTPROC_NOTES:
            continue
        a = max(0.0, n.start / TPQ - POSTPROC_OFFSET)
        e = max(0.0, n.end / TPQ - POSTPROC_OFFSET)
        if e - a < 0.5:
            out.append((a, 0.0, V.POSTPROC_NOTES[n.pitch]))
        else:
            out.append((e, e - a, V.POSTPROC_NOTES[n.pitch]))
    return out


def translate(track: Track, tempo_track: Track, rnd: random.Random) -> dict[str, int]:
    """Rewrite `track` (a VENUE, 480 ticks per quarter) from the RB2 forms to the text forms,
    in place; how many of each were translated."""
    from .venue_gen import postproc_texts  # venue_gen imports this module

    tempo = TempoMap.from_track(TPQ, tempo_track)
    shots = camera_shots(track, tempo, rnd)
    pps = postprocs(track)
    keyframes = [(n.start, KEYFRAMES[n.pitch]) for n in track.notes if n.pitch in KEYFRAMES]
    legacy = 0
    kept_events = []
    for e in track.events:
        text = e.text
        if text is not None:
            if _DIRCUT.match(text.strip()):
                continue
            m = _LEGACY_PRESET.match(text.strip())
            if m:
                legacy += 1
                t = Track()
                t.add_text(e.tick, f"[lighting ({m.group(1).lower()})]")
                kept_events += t.events
                continue
        kept_events.append(e)
    track.events = kept_events
    drop = set(CAMERA_NOTES) | set(KEYFRAMES) | set(V.POSTPROC_NOTES)
    track.notes = [n for n in track.notes if n.pitch not in drop]
    for beat, shot in shots:
        track.add_text(int(round(beat * TPQ)), f"[{shot}]")
    track.events += postproc_texts(pps)
    for tick, name in keyframes:
        track.add_text(tick, f"[{name}]")
    track.events.sort(key=lambda e: e.tick)
    return {"shots": len(shots), "post-procs": len(pps), "keyframes": len(keyframes),
            "legacy presets": legacy}
