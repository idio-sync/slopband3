"""A converted song's venue compiled into its song milo, as Harmonix's disc songs carry theirs.

Rock Band 3 reads a version-30 song's venue from `songs/<s>/gen/<s>.milo_xbox`, not from the
MIDI: vanilla RB3's config/gen/midi_parsers.dtb builds its VENUE parsers only for songs below
version 30, and Rock Band 3 Deluxe's `*_rbn3` parsers are Deluxe's own. With the venue in the
milo a converted song gets its camera, lighting and Stage Kit cues on both.

What the game needs in the milo (checked in the recompiled code, 2026-12-15):
- `BandDirector::OnFileLoaded` looks the loaded song dir up for `song.anim` (a RndPropAnim),
  `BandSongPref` and the `song`/`part2..4.lipsync` CharLipSyncs, each optional. With no
  `song.anim` it makes its own anim for the MIDI parsers to fill; with one, it plays that.
- Every key list targets the `BandDirector` object by name, and a PropKeys' target is looked up
  only in the song dir and its subdirs (ObjOwnerPtr load, FindObject without parent dirs). So,
  as on the disc, the dir names `../../world/shared/director.milo` as a subdir: the game's own
  director, already loaded when a song loads. Post-procs are object keys found the same way.
- The MIDI parsers still run over the anim: each part's performer parser clears its
  `<part>_intensity` keys and keys the track's moods again (every version), and Deluxe's crowd
  parser clears `crowd` and keys EVENTS' `[crowd_*]` again for a converted song. So the MIDI
  keeps its moods and crowd events; the milo carries the same ones for vanilla.

The milo (Milo v28, uncompressed blocks): an ObjectDir (rev 27, type `song`, the director
subdir, no inlined lip sync) holding one PropAnim `song.anim` (rev 13): the 23 BandDirector
key lists the disc anims hold, in their order and forms (venue_measure.read_band_director
reads them back). Keys are frames, 30 per second of song time. Symbol keys for everything but
`postproc`, whose keys are objects (`ProFilm_a.pp` ...). A blend (lighting presets and
post-procs) is a key holding the old value where it starts and the new value where it ends;
BandDirector's interp handlers blend only when the two keys before are the same value.

Lineups: `shot_bg` is the band without keys (all the generator writes for); `shot_bk` (no
guitarist), `shot_gk` (no bassist) and `shot_5` (all five) are drawn per cut from what the disc
venues have in those lineups on a shot_bg cut (venue_stats.json camera.lineups), never a shot
that favours a part with no notes over it.
"""
from __future__ import annotations

import random
import struct

from . import venue_names as V
from .midi import TempoMap, Track

TPQ = 480
FPS = 30.0
MILO_VERSION = 28
DIR_REV = 27
PROPANIM_REV = 13
ANIMATABLE_REV = 4
OBJECT_REV = 2
HEADER_SIZE = 2064                 # 16-byte header + 512 block slots, as the disc milos
MAGIC_UNCOMPRESSED = 0xCABEDEAF
MARKER = b"\xad\xde\xad\xde"
DIRECTOR_SUBDIR = "../../world/shared/director.milo"
TARGET = "BandDirector"
KEY_OBJECT, KEY_SYMBOL = 2, 6

# The disc anims' 23 key lists, in their order
PROPS = (
    "bass_intensity", "guitar_intensity", "drum_intensity", "mic_intensity", "keyboard_intensity",
    "shot_bk", "shot_gk", "stagekit_fog", "shot_bg", "part3_sing", "part2_sing", "spot_guitar",
    "spot_bass", "lightpreset", "lightpreset_keyframe", "crowd", "shot_5", "postproc",
    "world_event", "spot_drums", "spot_keyboard", "spot_vocal", "part4_sing",
)
INTERP = {"lightpreset": "lightpreset_interp", "lightpreset_keyframe": "lightpreset_keyframe_interp",
          "postproc": "postproc_interp"}
LINEUPS = ("shot_bk", "shot_gk", "shot_5")
LINEUP_MISSING = {"shot_bk": "g", "shot_gk": "b", "shot_5": ""}
INTENSITY = {"PART GUITAR": ("guitar_intensity", "guitar"), "PART BASS": ("bass_intensity", "bass"),
             "PART DRUMS": ("drum_intensity", "drums"), "PART VOCALS": ("mic_intensity", "vocals"),
             "PART KEYS": ("keyboard_intensity", "keys")}
SPOT_PROPS = {37: "spot_bass", 38: "spot_drums", 39: "spot_guitar", 40: "spot_vocal", 41: "spot_keyboard"}
SING_PROPS = {85: "part3_sing", 86: "part4_sing", 87: "part2_sing"}
BASE_POSTPROC = "ProFilm_a.pp"
DIRECTED_PAD_FRAMES = 3.0          # the disc's coop key after a directed cut (most within 5)
MIN_BLEND_BEATS = 0.25             # a drawn preset blend shorter than this is a cut
POST_PROCS = frozenset(V.RBN3_POSTPROCS)


# --- the keys ---------------------------------------------------------------------------

def _plain(text: str) -> str:
    return text.strip().strip("[]").strip()


def _qsample(q: dict, u: float) -> float:
    pts = [(0.0, "min"), (0.05, "p05"), (0.10, "p10"), (0.25, "p25"), (0.5, "median"),
           (0.75, "p75"), (0.9, "p90"), (1.0, "max")]
    pts = [(f, q[k]) for f, k in pts if k in q]
    if not pts:
        return 0.0
    for (f0, v0), (f1, v1) in zip(pts, pts[1:]):
        if u <= f1:
            return v0 + (v1 - v0) * ((u - f0) / (f1 - f0) if f1 > f0 else 0.0)
    return pts[-1][1]


def _pick(weights: dict, rng: random.Random) -> str | None:
    items = [(k, w) for k, w in sorted(weights.items()) if w > 0]
    total = sum(w for _, w in items)
    if not items:
        return None
    x = rng.random() * total
    for k, w in items:
        x -= w
        if x < 0:
            return k
    return items[-1][0]


class _Timeline:
    def __init__(self, tempo_track: Track):
        self.tempo = TempoMap.from_track(TPQ, tempo_track)

    def frame(self, tick: float) -> float:
        return self.tempo.ms(tick) / 1000.0 * FPS


def _symbol_runs(changes: list[tuple[float, float | None, str]]) -> list[tuple[float, str]]:
    """Keys for value changes [(frame, blend start frame or None, value)]: one key a cut, a
    hold key plus the change a blend; a value the same as the one in force is no change."""
    out: list[tuple[float, str]] = []
    cur = None
    last = -1.0
    for f, start, v in sorted(changes, key=lambda c: c[0]):
        if v == cur:
            continue
        if cur is not None and start is not None and last < start < f:
            out.append((start, cur))
        out.append((f, v))
        cur, last = v, f
    return out


_DIRECTED_PART = {"vocals": "v", "vocal": "v", "guitar": "g", "bass": "b", "drums": "d", "keys": "k"}


def shot_needs(name: str) -> str:
    """The parts a shot shows: coop shots by their letters, directed ones by their name
    ('directed_duo_kv' -> 'kv', 'directed_keys_cam' -> 'k'); '' for the band or the crowd."""
    parts = V.shot_parts(name)
    if parts is not None:
        return "".join(parts)
    bits = name.split("_")
    if len(bits) >= 2 and bits[0] == "directed":
        if bits[1] == "duo" and len(bits) >= 3:
            return _DIRECTED_PART.get(bits[2], bits[2] if all(c in "bdgkv" for c in bits[2]) else "")
        if bits[1] == "crowd" and len(bits) >= 3:
            return bits[2] if bits[2] in ("b", "g") else ""
        return _DIRECTED_PART.get(bits[1], "")
    return ""


def _lineup_shot(table: dict, name: str, playing: str, missing: str, rng: random.Random) -> str:
    """The shot one of the other lineups has where shot_bg has `name` ('' for none, the shot
    before runs on): drawn from the disc's choices for `name`, leaving out any that shows the
    missing player, or a single player who has no notes over the shot."""
    out = {}
    for other, n in table.get(name, {}).items():
        needs = shot_needs(other) if other else ""
        if missing and missing in needs:
            continue
        if len(needs) == 1 and needs not in playing:
            continue
        out[other] = n
    got = _pick(out, rng)
    if got is not None:
        return got
    if missing and missing in shot_needs(name):
        return "coop_all_near" if name.startswith("coop_") else ""
    return name


def compile_keys(tracks: dict[str, Track], tempo_track: Track, end_tick: int, *, rng: random.Random,
                 stats: dict, pads: dict[int, str] | None = None,
                 playing=None) -> dict[str, list[tuple[float, str]]]:
    """BandDirector keys {property: [(frame, value)]} for a converted song's VENUE track (RB3's
    text forms: venue_gen writes them, venue_rb2 rewrites a chart's RB2 forms into them) and
    its moods: what Deluxe's parsers would key from the MIDI, in the disc anims' forms.

    pads: {tick of a directed cut: the coop shot to cut to when it's over} (the disc keys one
    a few frames after the directed shot). playing(a_tick, b_tick) -> part letters with notes
    over most of the span, for the other lineups' shots."""
    tl = _Timeline(tempo_track)
    fr = tl.frame
    end = fr(end_tick)
    venue = tracks.get("VENUE") or Track(name="VENUE")
    li = stats.get("lighting", {})
    lineup_table = stats.get("camera", {}).get("lineups", {})

    shots: list[tuple[int, str]] = []
    presets: list[tuple[int, str]] = []
    keyframes: list[tuple[float, str]] = []
    pps: list[tuple[float, str]] = []
    world: list[tuple[float, str]] = []
    fog: list[tuple[float, str]] = []
    for tick, text in venue.texts():
        p = _plain(text)
        if "coop_" in p or "directed_" in p:             # world_camera_parser_rbn3
            shots.append((tick, p))
        elif p in POST_PROCS:                           # world_postproc_parser_rbn3
            pps.append((fr(tick), p))
        elif p in ("next", "prev", "first"):            # world_lighting_pst_keyframes_rbn3
            keyframes.append((fr(tick), p))
        elif p.startswith("lighting"):                  # world_lighting_parser_rbn3
            name = p[len("lighting"):].strip().strip("()").split()
            if name:
                presets.append((tick, name[0]))
        elif p in ("bonusfx", "bonusfx_optional"):      # world_bonusfx_parser
            world.append((fr(tick), "bonusfx"))
        if "FogOn" in text:                              # stagekit_fogstrobe_parser
            fog.append((fr(tick), "on"))
        elif "FogOff" in text:
            fog.append((fr(tick), "off"))

    keys: dict[str, list[tuple[float, str]]] = {}

    # camera: shot_bg as written, a coop shot after each directed cut, then the other lineups
    shots.sort(key=lambda s: s[0])
    bg: list[tuple[float, str, int]] = []
    for i, (tick, name) in enumerate(shots):
        f = 0.0 if i == 0 else fr(tick)
        bg.append((f, name, tick))
        pad = (pads or {}).get(tick)
        if pad and name.startswith("directed_"):
            nxt = fr(shots[i + 1][0]) if i + 1 < len(shots) else end
            if nxt - f > 2 * DIRECTED_PAD_FRAMES:
                bg.append((f + DIRECTED_PAD_FRAMES, pad, tick))
    if not bg:
        bg = [(0.0, "coop_all_far", 0)]
    keys["shot_bg"] = [(f, v) for f, v, _ in bg]
    ticks = [t for _, _, t in bg]
    for prop in LINEUPS:
        out = []
        for i, (f, name, tick) in enumerate(bg):
            e = ticks[i + 1] if i + 1 < len(ticks) else end_tick
            who = playing(tick, max(e, tick + 1)) if playing else "bdgkv"
            got = _lineup_shot(lineup_table.get(prop, {}), name, who, LINEUP_MISSING[prop], rng)
            if not got and i == 0:
                got = "coop_all_far"
            if got:
                out.append((f, got))
        keys[prop] = out

    # lighting: the first preset from the start, the rest cut or blended as the disc does
    presets.sort(key=lambda p: p[0])
    changes: list[tuple[float, float | None, str]] = []
    prev_tick = None
    for i, (tick, name) in enumerate(presets):
        f = 0.0 if i == 0 else fr(tick)
        start = None
        if i > 0:
            blend = _qsample(li.get("blend_beats", {}).get(name, {}), rng.random())
            if blend >= MIN_BLEND_BEATS:
                a = max(tick - blend * TPQ, prev_tick + TPQ / 2)
                if a < tick:
                    start = fr(a)
        changes.append((f, start, name))
        prev_tick = tick
    keys["lightpreset"] = _symbol_runs(changes) or [(0.0, "verse")]
    keys["lightpreset_keyframe"] = sorted(keyframes)

    # post-processing: the texts already hold the old effect again where a blend starts
    pps.sort(key=lambda p: p[0])
    if not pps or pps[0][0] > 0.0:
        if pps and pps[0][1] == BASE_POSTPROC:
            pps[0] = (0.0, BASE_POSTPROC)
        else:
            pps.insert(0, (0.0, BASE_POSTPROC))
    keys["postproc"] = pps

    keys["world_event"] = [(0.0, "none")] + sorted(world)
    keys["stagekit_fog"] = sorted(fog) or [(0.0, "off")]

    # spotlights and singalong: held notes, on at the start and off at the end
    for pitch, prop in list(SPOT_PROPS.items()) + list(SING_PROPS.items()):
        on, off = ("on", "off") if prop.startswith("spot_") else ("singalong_on", "singalong_off")
        ks = [(0.0, off)]
        for n in sorted(venue.notes, key=lambda n: n.start):
            if n.pitch == pitch:
                ks += [(fr(n.start), on), (fr(n.end), off)]
        keys[prop] = ks

    # crowd moods (EVENTS) and performer moods (each part's track), as the MIDI keeps them
    events = tracks.get("EVENTS")
    keys["crowd"] = sorted((fr(t), _plain(x)) for t, x in (events.texts() if events else [])
                           if _plain(x) in V.CROWD_EVENTS)
    for track_name, (prop, part) in INTENSITY.items():
        tr = tracks.get(track_name)
        allowed = V.PERFORMER_EVENTS_BY_PART[part]
        ks = []
        if tr is not None:
            # the performer parsers key each a beat before its event
            ks = sorted((fr(max(0, t - TPQ)), _plain(x)) for t, x in tr.texts() if _plain(x) in allowed)
        keys[prop] = ks or [(0.0, "idle_realtime")]
    for prop in PROPS:
        keys.setdefault(prop, [])
    return keys


# --- the milo ---------------------------------------------------------------------------

def _sym(s: str) -> bytes:
    raw = s.encode("latin-1")
    return struct.pack(">I", len(raw)) + raw


def _object_fields(type_name: str) -> bytes:
    """Hmx::Object rev 2: type, no type props, empty note."""
    return struct.pack(">I", OBJECT_REV) + _sym(type_name) + b"\x00" + _sym("")


def _prop_keys(prop: str, keys: list[tuple[float, str]]) -> bytes:
    kind = KEY_OBJECT if prop == "postproc" else KEY_SYMBOL
    handler = INTERP.get(prop, "")
    out = bytearray(struct.pack(">II", kind, kind))
    out += _sym(TARGET)
    out += b"\x01" + struct.pack(">HI", 1, 0) + struct.pack(">I", 5) + _sym(prop)  # (prop) DataArray
    out += struct.pack(">I", 0) + _sym(handler) + struct.pack(">I", 5 if handler else 0) + b"\x00"
    out += struct.pack(">I", len(keys))
    for frame, value in keys:
        out += (_sym("") + _sym(value)) if kind == KEY_OBJECT else _sym(value)
        out += struct.pack(">f", frame)
    return bytes(out)


def _dir_data() -> bytes:
    """ObjectDir rev 27: 7 viewports, no proxy, the director subdir, nothing inlined."""
    out = bytearray(struct.pack(">I", DIR_REV))
    out += _object_fields("song") + b"\x00" * 3
    out += struct.pack(">I", 7)
    identity = struct.pack(">12f", 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0)
    out += identity * 7
    out += struct.pack(">I", 0)                 # current viewport
    out += b"\x01" + _sym("")                   # inline proxy, proxy file
    out += struct.pack(">I", 1) + _sym(DIRECTOR_SUBDIR)
    out += b"\x00" + struct.pack(">I", 0)       # inline subdirs: none
    out += b"\x00" * 13
    return bytes(out)


def _anim_data(keys: dict[str, list[tuple[float, str]]], end_frame: float) -> bytes:
    out = bytearray(struct.pack(">I", PROPANIM_REV))
    out += _object_fields("song_anim")
    out += struct.pack(">IfI", ANIMATABLE_REV, end_frame, 1)
    props = [p for p in PROPS if p in keys] + sorted(p for p in keys if p not in PROPS)
    out += struct.pack(">I", len(props))
    for p in props:
        out += _prop_keys(p, keys[p])
    out += b"\x00"
    return bytes(out)


def write_milo(dir_name: str, keys: dict[str, list[tuple[float, str]]], end_frame: float) -> bytes:
    """The song milo (`songs/<s>/gen/<s>.milo_xbox`) holding `keys` as its song.anim."""
    entries = [("PropAnim", "song.anim")]
    table = bytearray(struct.pack(">I", MILO_VERSION) + _sym("ObjectDir") + _sym(dir_name))
    table += struct.pack(">II", 2 * (len(entries) + 1),
                         sum(len(n) + 1 for _, n in entries) + len(dir_name) + 1)
    table += struct.pack(">I", len(entries))
    for cls, name in entries:
        table += _sym(cls) + _sym(name)
    blocks = [bytes(table) + _dir_data() + MARKER, _anim_data(keys, end_frame) + MARKER]
    head = bytearray(HEADER_SIZE)
    struct.pack_into("<IIII", head, 0, MAGIC_UNCOMPRESSED, HEADER_SIZE, len(blocks), max(map(len, blocks)))
    struct.pack_into(f"<{len(blocks)}I", head, 16, *map(len, blocks))
    return bytes(head) + b"".join(blocks)


def read_milo_keys(milo: bytes) -> dict[str, list[tuple[float, str]]]:
    """A song milo's BandDirector keys (any of the disc's container forms)."""
    from ..rb12.miloinfo import decompress
    from .venue_measure import read_band_director
    return read_band_director(decompress(milo)[1])


def build(dir_name: str, tracks: dict[str, Track], tempo_track: Track, end_tick: int, *, seed: str,
          stats: dict, pads: dict[int, str] | None = None, playing=None) -> tuple[bytes, dict]:
    """(milo bytes, keys) for a converted song's VENUE and moods."""
    keys = compile_keys(tracks, tempo_track, end_tick, rng=random.Random(f"{seed}:milo"), stats=stats,
                        pads=pads, playing=playing)
    end_frame = _Timeline(tempo_track).frame(end_tick)
    return write_milo(dir_name, keys, end_frame), keys


