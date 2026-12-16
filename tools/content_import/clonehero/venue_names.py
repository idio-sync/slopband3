"""The venue vocabulary Rock Band 3 uses, and how its names map to MIDI (pure stdlib).

The lists are the game's own: `SONG_LIGHTING_CATEGORIES` (world/gen/world_objects.dtb),
`COOP_CAM_CATS` and `DIRECTED_CAM_CATS` (world/gen/camera_cats.dtb), the `BAND_*_EVENTS`
macros (system/run/band/gen/band_macros.dtb), and the VENUE note numbers of
config/gen/midi_parsers.dtb. Shared by the measuring tool (venue_measure.py) and the
venue generator.
"""
from __future__ import annotations

import re

# [lighting (<preset>)] presets (SONG_LIGHTING_CATEGORIES)
LIGHTING_PRESETS = (
    "intro", "verse", "chorus", "blackout_fast", "blackout_slow", "blackout_spot",
    "dischord", "flare_fast", "flare_slow", "frenzy", "harmony", "manual_cool", "manual_warm",
    "searchlights", "silhouettes", "silhouettes_spot", "stomp", "strobe_fast", "strobe_slow",
    "sweep", "loop_cool", "loop_warm", "bre",
)
# presets that flash or go dark: the generator keeps these at or below the disc rate
STROBE_PRESETS = ("strobe_fast", "strobe_slow")
BLACKOUT_PRESETS = ("blackout_fast", "blackout_slow", "blackout_spot")

# Lighting keyframe notes (world_lighting_pst_keyframes)
KEYFRAME_NOTES = {"next": 48, "prev": 49, "first": 50}

# Performer moods, on each part's track (BAND_COMMON_MUSICIAN_EVENTS; bass and guitar add
# play_solo, vocals the percussion starts and ends)
PERFORMER_EVENTS = ("idle_realtime", "idle", "idle_intense", "play", "mellow", "intense")
PERFORMER_EVENTS_BY_PART = {
    "guitar": PERFORMER_EVENTS + ("play_solo",),
    "bass": PERFORMER_EVENTS + ("play_solo",),
    "drums": PERFORMER_EVENTS,
    "keys": PERFORMER_EVENTS,
    "vocals": PERFORMER_EVENTS + ("tambourine_start", "tambourine_end", "cowbell_start",
                                  "cowbell_end", "clap_start", "clap_end"),
}
# Crowd moods, [crowd_*] on EVENTS (BAND_CROWD_EVENTS; crowd_clap / crowd_noclap too)
CROWD_EVENTS = (
    "crowd_realtime", "crowd_mellow", "crowd_normal", "crowd_intense",
    "crowd_lighters_on", "crowd_lighters_off", "crowd_horns_on", "crowd_horns_off",
    "crowd_fists_on", "crowd_fists_off",
)
CROWD_CLAP_EVENTS = ("crowd_clap", "crowd_noclap")

# Post-processing notes 96-110 (world_postproc_parser; 96 and 103 are both ProFilm_a)
POSTPROC_NOTES = {
    96: "ProFilm_a.pp", 97: "contrast_a.pp", 98: "film_16mm.pp", 99: "film_sepia_ink.pp",
    100: "film_silvertone.pp", 101: "photo_negative.pp", 102: "photocopy.pp",
    103: "ProFilm_a.pp", 104: "ProFilm_b.pp", 105: "ProFilm_mirror_a.pp",
    106: "film_blue_filter.pp", 107: "video_a.pp", 108: "video_bw.pp",
    109: "video_security.pp", 110: "video_trails.pp",
}
POSTPROC_NOTE_BY_NAME = {name: note for note, name in sorted(POSTPROC_NOTES.items(), reverse=True)}
# effects in the photo-negative family (inverted or harsh): kept at or below the disc rate
HARSH_POSTPROCS = ("photo_negative.pp", "photocopy.pp")
# [<name>.pp] texts Rock Band 3 Deluxe's world_postproc_parser_rbn3 takes for a version-30
# song (its post_procs list): the disc venues' own effects, all of them
RBN3_POSTPROCS = (
    "bloom.pp", "bright.pp", "clean_trails.pp", "contrast_a.pp", "desat_blue.pp",
    "desat_posterize_trails.pp", "film_16mm.pp", "film_b+w.pp", "film_blue_filter.pp",
    "film_contrast.pp", "film_contrast_blue.pp", "film_contrast_green.pp", "film_contrast_red.pp",
    "film_sepia_ink.pp", "film_silvertone.pp", "flicker_trails.pp", "horror_movie_special.pp",
    "photo_negative.pp", "photocopy.pp", "posterize.pp", "ProFilm_a.pp", "ProFilm_b.pp",
    "ProFilm_mirror_a.pp", "ProFilm_psychedelic_blue_red.pp", "shitty_tv.pp", "space_woosh.pp",
    "video.pp", "video_a.pp", "video_bw.pp", "video_security.pp", "video_trails.pp",
)

# Spotlight notes (world_spotlight_focus), held over the spot
SPOTLIGHT_NOTES = {"bass": 37, "drums": 38, "guitar": 39, "vocals": 40}

# Camera: note 60 cuts; focus 61-64 and flags 70-73 held over the shot (CAM_BITS)
CUT_NOTE = 60
FOCUS_NOTES = {"b": 61, "d": 62, "g": 63, "v": 64}  # keys has no focus flag
FLAG_NO_BEHIND, FLAG_FORCE_FAR, FLAG_FORCE_CLOSEUP, FLAG_NO_CLOSEUP = 70, 71, 72, 73

COOP_SHOTS = (
    "coop_b_behind", "coop_b_closeup_hand", "coop_b_closeup_head", "coop_b_near",
    "coop_d_behind", "coop_d_closeup_hand", "coop_d_closeup_head", "coop_d_near",
    "coop_g_behind", "coop_g_closeup_hand", "coop_g_closeup_head", "coop_g_near",
    "coop_k_behind", "coop_k_closeup_hand", "coop_k_closeup_head", "coop_k_near",
    "coop_v_behind", "coop_v_closeup", "coop_v_near",
    "coop_bd_near", "coop_bg_behind", "coop_bg_near", "coop_bv_behind", "coop_bv_near",
    "coop_bk_behind", "coop_bk_near", "coop_dg_near", "coop_dv_near", "coop_gk_behind",
    "coop_gk_near", "coop_gv_behind", "coop_gv_near", "coop_kv_behind", "coop_kv_near",
    "coop_front_behind", "coop_front_near", "coop_all_behind", "coop_all_far", "coop_all_near",
)
DIRECTED_SHOTS = (
    "directed_duo_guitar", "directed_duo_bass", "directed_duo_drums", "directed_duo_gb",
    "directed_duo_kb", "directed_duo_kg", "directed_duo_kv", "directed_all", "directed_all_cam",
    "directed_all_lt", "directed_all_yeah", "directed_bass", "directed_bass_np",
    "directed_bass_cam", "directed_bass_cls", "directed_bre", "directed_brej", "directed_drums",
    "directed_drums_pnt", "directed_drums_np", "directed_drums_lt", "directed_drums_kd",
    "directed_guitar", "directed_guitar_np", "directed_guitar_cls", "directed_keys",
    "directed_keys_cam", "directed_keys_np", "directed_stagedive", "directed_crowdsurf",
    "directed_vocals", "directed_vocals_np", "directed_vocals_cls", "directed_crowd",
    "directed_crowd_b", "directed_crowd_g", "directed_guitar_cam_pr", "directed_guitar_cam_pt",
    "directed_vocals_cam_pr", "directed_vocals_cam_pt",
)
# [do_directed_cut <name>] also takes these two, which the game randomises between variants
DIRECTED_CUT_ALIASES = {
    "directed_guitar_cam_pr": "directed_guitar_cam", "directed_guitar_cam_pt": "directed_guitar_cam",
    "directed_vocals_cam_pr": "directed_vocal_cam", "directed_vocals_cam_pt": "directed_vocal_cam",
}

# --- what the game makes of a note-60 cut's flags ---------------------------------------
# config/gen/macros.dtb: CAM_BITS, in note order 61-64 then 70-73
CAM_BITS = (1, 2, 4, 8, 16, 32, 64, 128)
CAM_BASS, CAM_DRUMS, CAM_GUITAR, CAM_MIC = 1, 2, 4, 8
CAM_NO_BEHIND, CAM_FORCE_FAR, CAM_FORCE_CLOSEUP, CAM_NO_CLOSEUP = 16, 32, 64, 128
# BandDirector::OnMidiShotCategory, the random focus it gives a cut with none (RandomInt(0, 12)
# into this table, read from the retail xex)
CAM_RANDOM_FOCUS = (0x1, 0x2, 0x4, 0x8, 0x3, 0x5, 0x9, 0x6, 0xA, 0xC, 0xD, 0xF)
# its distance weights (BandDirector::PickDist): close-up, near, far, behind; a close-up on
# anyone but the singer is a hand shot 70% of the time, else a head shot
CAM_DIST_WEIGHTS = (("closeup", 4.0), ("near", 3.0), ("far", 4.0), ("behind", 1.0))
CAM_HAND_SHARE = 0.7


def midi_shot_cat_shots(flags: int) -> list[tuple[str, float]]:
    """The shot categories `{$banddirector midi_shot_cat flags}` (BandDirector::
    OnMidiShotCategory, the retail PPC code) draws from for a cut's flags that hold a focus,
    with their weights. The game draws at load; the importer draws once, seeded, among the
    same choices (midi_shot_cat_pick).

    Its rules: three focuses with drums lose drums; a forced close-up needs one focus; far
    only when forced (which makes it the whole band) or for all four; close-ups only for one
    focus; no near with far or a close-up forced; no behind with no_behind or a pair with
    drums. Four focuses are "all", three "front", else the letters b d g v. (Its FilterShot
    step looks at the shot playing, none while the song loads, so it changes nothing.)"""
    n = bin(flags & 0xF).count("1")
    if n == 3 and flags & CAM_DRUMS:
        flags &= ~CAM_DRUMS
        n = 2
    if flags & CAM_FORCE_CLOSEUP and n != 1:
        flags &= ~CAM_FORCE_CLOSEUP
    w = dict(CAM_DIST_WEIGHTS)
    if flags & CAM_NO_BEHIND or (n == 2 and flags & CAM_DRUMS):
        w["behind"] = 0.0
    if not flags & CAM_FORCE_FAR and n != 4:
        w["far"] = 0.0
    else:
        flags |= 0x2F
        n = 4
    if n != 1:
        flags |= CAM_NO_CLOSEUP
    if flags & CAM_NO_CLOSEUP:
        w["closeup"] = 0.0
    if flags & (CAM_FORCE_FAR | CAM_FORCE_CLOSEUP):
        w["near"] = 0.0
    who = "all" if n == 4 else "front" if n == 3 else "".join(
        c for bit, c in ((CAM_BASS, "b"), (CAM_DRUMS, "d"), (CAM_GUITAR, "g"), (CAM_MIC, "v")) if flags & bit)
    out: list[tuple[str, float]] = []
    for dist, weight in w.items():
        if weight <= 0:
            continue
        if dist == "closeup" and who != "v":
            out.append((f"coop_{who}_closeup_hand", weight * CAM_HAND_SHARE))
            out.append((f"coop_{who}_closeup_head", weight * (1 - CAM_HAND_SHARE)))
        else:
            out.append((f"coop_{who}_{dist}", weight))
    return out


def midi_shot_cat_pick(flags: int, rnd) -> str:
    """One shot category for a cut's flags, drawn as the game draws it; `rnd` is a
    random.Random."""
    if not flags & 0xF:
        flags |= rnd.choice(CAM_RANDOM_FOCUS)
    shots = midi_shot_cat_shots(flags)
    x = rnd.random() * sum(w for _, w in shots)
    for name, w in shots:
        x -= w
        if x < 0:
            return name
    return shots[-1][0]


# [do_directed_cut x] names the RB2 parser randomises between variants (world_camera_parser)
DIRECTED_CUT_VARIANTS = {
    "directed_guitar_cam": ("directed_guitar_cam_pr", "directed_guitar_cam_pt"),
    "directed_vocals_cam": ("directed_vocals_cam_pr", "directed_vocals_cam_pt"),
    "directed_vocal_cam": ("directed_vocals_cam_pr", "directed_vocals_cam_pt"),
    "directed_crowd_b": ("directed_crowd_b", "directed_crowd_b", "directed_crowd"),
    "directed_crowd_g": ("directed_crowd_g", "directed_crowd_g", "directed_crowd"),
}

PARTS = ("b", "d", "g", "k", "v")
_COOP = re.compile(r"^coop_([a-z]+)_(far|near|behind|closeup)(?:_(hand|head))?$")


def shot_parts(name: str) -> tuple[str, ...] | None:
    """The parts a coop shot is on: 'coop_bv_near' -> ('b', 'v'); all/front -> ();
    None for a name that isn't a coop shot."""
    m = _COOP.match(name)
    if not m:
        return None
    who = m.group(1)
    if who in ("all", "front"):
        return ()
    if all(c in PARTS for c in who):
        return tuple(who)
    return None


def shot_distance(name: str) -> str | None:
    """far, near, behind or closeup for a coop shot."""
    m = _COOP.match(name)
    return m.group(2) if m else None


def shot_group(name: str) -> str | None:
    """A coop shot's who-part for statistics: one part letter, 'duo', 'front' or 'all'."""
    m = _COOP.match(name)
    if not m:
        return None
    who = m.group(1)
    if who in ("all", "front"):
        return who
    return who if len(who) == 1 else "duo"


def shot_midi(name: str) -> tuple[tuple[int, ...], tuple[int, ...]]:
    """(focus notes, flag notes) a VENUE track holds over a cut for a coop shot like `name`.

    Focus: b 61, d 62, g 63, v 64; keys, all and front have none. Distance: far forces far
    (71), closeup forces a close-up (72), near forbids close-ups and behind shots (73, 70),
    behind sets nothing (MIDI can't ask for one).
    """
    parts = shot_parts(name) or ()
    focus = tuple(FOCUS_NOTES[p] for p in parts if p in FOCUS_NOTES)
    dist = shot_distance(name)
    flags = {
        "far": (FLAG_FORCE_FAR,),
        "closeup": (FLAG_FORCE_CLOSEUP,),
        "near": (FLAG_NO_BEHIND, FLAG_NO_CLOSEUP),
    }.get(dist or "", ())
    return focus, flags


# --- section types -------------------------------------------------------------

SECTION_TYPES = ("intro", "verse", "prechorus", "chorus", "bridge", "solo", "breakdown",
                 "riff", "outro", "other")

_SECTION_RULES = (
    ("solo", re.compile(r"solo|shred|lead|guitar_?break|gtr_?break")),
    ("prechorus", re.compile(r"pre_?chorus|pre_?chrs|prechorus|build|lift|climb")),
    ("chorus", re.compile(r"chorus|chrs|refrain|hook")),
    ("verse", re.compile(r"verse|vrs")),
    ("intro", re.compile(r"intro|^start|opening|^count")),
    ("outro", re.compile(r"outro|ending|^end|coda|finale|fade|big_?rock|^bre(?:_|$)")),
    ("breakdown", re.compile(r"breakdown|break|quiet|halftime|half_time|drop|interlude")),
    ("bridge", re.compile(r"bridge|middle_?8|mid_?section|transition|trans")),
    ("riff", re.compile(r"riff|instrumental|inst|jam|groove|theme|main|hit|gtr|guitar|bass|drum|keys|piano|synth")),
)


def section_type(name: str) -> str:
    """A practice section's type from its name ('prc_verse_2', 'section Pre-Chorus 1',
    'Chorus 3' ...): one of SECTION_TYPES."""
    s = name.strip().strip("[]").strip().lower()
    s = re.sub(r"^(?:prc_|section[ _])", "", s)
    s = re.sub(r"[^a-z0-9]+", "_", s).strip("_")
    for kind, rule in _SECTION_RULES:
        if rule.search(s):
            return kind
    return "other"
