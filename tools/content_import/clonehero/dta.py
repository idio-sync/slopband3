"""songs.dta entries for converted Clone Hero songs (pure stdlib).

`make_dta` writes one entry the way Rock Band 3 customs have them, from the
song.ini (ini.read_song_ini, merged with the .chart's [Song]), the fixed MIDI
(midi_fix.FixedMidi: parts, vocal parts, solos, length, audio shift) and the
mogg's channel layout (stream B's audio code):

    layout = {"tracks": {"drum": [0, 1], "bass": [2, 3], "guitar": [4, 5],
                         "vocals": [6, 7], "keys": [8, 9]},
              "pans": [-1.0, 1.0, ...], "vols": [0.0, ...], "cores": [-1, ...],
              "crowd_channels": [10, 11]}

Parts with no channels are left out of `tracks`; `crowd_channels` only when
there are some. Strings are UTF-8 (`encoding utf8`), with " written as \\q
(the game's DTA reader turns \\q into a quote) and Clone Hero's <color> and
other tags removed.

Ranks: Clone Hero's diff_* (0-6, -1 for no part) are Rock Band 3's seven
tiers (Warmup .. Impossible); each becomes the middle of that tier's rank
range in RANK_TIERS (the commonly published RB3 tier thresholds), so the
game's SongMgr::RankTier puts the song in the same tier. A part with notes
but no diff_* takes diff_band, else the middle tier. A part without notes,
or with -1, is 0 (no part).
"""
from __future__ import annotations

import re

from . import ini as ini_mod

# lower bounds of tiers 1-6 (Apprentice .. Impossible); below the first is Warmup
RANK_TIERS = {
    "drum": (124, 151, 178, 242, 345, 448),
    "guitar": (139, 176, 221, 267, 333, 409),
    "bass": (135, 181, 228, 293, 364, 436),
    "vocals": (132, 175, 218, 279, 353, 427),
    "keys": (153, 211, 269, 327, 385, 443),
    "real_guitar": (150, 205, 264, 323, 382, 442),
    "real_bass": (150, 208, 267, 325, 384, 442),
    "real_keys": (153, 211, 269, 327, 385, 443),
    "band": (163, 215, 243, 267, 292, 345),
}
RANK_ORDER = ("drum", "guitar", "bass", "vocals", "keys", "real_keys", "real_guitar", "real_bass", "band")
DIFF_KEYS = {"drum": ("diff_drums", "diff_drums_real"), "guitar": ("diff_guitar",), "bass": ("diff_bass",),
             "vocals": ("diff_vocals", "diff_vocals_harm"), "keys": ("diff_keys",)}
TRACK_ORDER = ("drum", "bass", "guitar", "vocals", "keys")
DEFAULT_TIER = 3

GENRES: list[tuple[tuple[str, ...], str]] = [
    (("j-rock", "jrock", "j-pop", "jpop", "j-metal", "anime", "vocaloid", "visual kei", "k-pop", "kpop",
      "j-punk", "anison"), "jrock"),
    (("nu-metal", "nu metal", "numetal", "rap metal", "rap rock"), "numetal"),
    (("emo", "screamo"), "emo"),
    (("pop punk", "pop-punk", "punk", "hardcore punk", "skate punk", "post-hardcore"), "punk"),
    (("prog", "progressive", "progressive rock", "math rock"), "prog"),
    (("glam", "hair metal"), "glam"),
    (("metal", "metalcore", "deathcore", "djent", "thrash", "grindcore", "doom"), "metal"),
    (("grunge", "post-grunge"), "grunge"),
    (("southern rock",), "southernrock"),
    (("classic rock",), "classicrock"),
    (("indie", "indie rock", "garage", "shoegaze", "post-rock"), "indierock"),
    (("new wave", "synthpop", "synth-pop", "post-punk"), "new_wave"),
    (("alternative", "alt rock", "alt-rock", "alt"), "alternative"),
    (("hip hop", "hip-hop", "hiphop", "rap", "trap"), "hiphoprap"),
    (("r&b", "rnb", "soul", "funk", "motown"), "rbsoulfunk"),
    (("reggae", "ska", "dub"), "reggaeska"),
    (("blues",), "blues"),
    (("country", "bluegrass", "folk", "americana"), "country"),
    (("fusion",), "fusion"),
    (("jazz", "swing", "big band"), "jazz"),
    (("classical", "orchestral", "symphonic", "opera"), "classical"),
    (("latin", "salsa", "reggaeton", "bossa nova"), "latin"),
    (("gospel", "christian", "inspirational", "worship"), "inspirational"),
    (("novelty", "comedy", "parody", "meme"), "novelty"),
    (("world", "celtic", "african"), "world"),
    (("pop rock", "pop-rock", "power pop"), "poprock"),
    (("electronic", "edm", "dance", "techno", "house", "dubstep", "drum and bass", "dnb", "trance",
      "disco", "electro", "pop", "eurobeat", "video game", "chiptune", "synthwave"), "popdanceelectronic"),
    (("rock", "hard rock", "surf", "rockabilly", "rock and roll", "rock & roll"), "rock"),
]
DEFAULT_GENRE = "other"

_TAG = re.compile(r"<[^<>]*>")


def map_genre(text: str) -> str:
    """A Clone Hero free-text genre -> a Rock Band 3 genre symbol."""
    lowered = (text or "").lower()
    for words, genre in GENRES:
        for word in words:
            if re.search(r"(?<![a-z])" + re.escape(word) + r"(?![a-z])", lowered):
                return genre
    return DEFAULT_GENRE


def clean_text(value: str) -> str:
    value = _TAG.sub("", value or "")
    value = re.sub(r"[\x00-\x1f\x7f]", " ", value)
    return " ".join(value.split())


def dta_string(value: str) -> str:
    return '"' + clean_text(value).replace('"', "\\q") + '"'


def rank_for(part: str, tier: int | None) -> int:
    """A Rock Band 3 rank value in tier `tier` (0 Warmup .. 6 Impossible),
    0 for None (no part)."""
    if tier is None or tier < 0:
        return 0
    bounds = RANK_TIERS[part]
    tier = min(int(tier), 6)
    if tier == 0:
        return max(1, bounds[0] // 2)
    if tier == 6:
        return bounds[5] + (bounds[5] - bounds[4]) // 2
    return (bounds[tier - 1] + bounds[tier]) // 2


def ranks(meta: dict[str, str], parts: dict[str, bool]) -> dict[str, int]:
    band = ini_mod.get_int(meta, "diff_band")
    tiers: dict[str, int | None] = {}
    for part, keys in DIFF_KEYS.items():
        if not parts.get(part):
            tiers[part] = None
            continue
        value = None
        for key in keys:
            value = ini_mod.get_int(meta, key)
            if value is not None:
                break
        if value is None:
            value = band if band is not None and band >= 0 else DEFAULT_TIER
        tiers[part] = None if value < 0 else min(value, 6)
    present = [t for t in tiers.values() if t is not None]
    if band is None or band < 0:
        band = round(sum(present) / len(present)) if present else None
    out = {part: rank_for(part, tiers.get(part)) for part in RANK_ORDER if part != "band"}
    out["band"] = rank_for("band", band if present else None)
    return out


def anim_tempo(bpm: float) -> str:
    if bpm < 100:
        return "kTempoSlow"
    if bpm > 150:
        return "kTempoFast"
    return "kTempoMedium"


def preview_window(meta: dict[str, str], song_length_ms: int, audio_shift_ms: float) -> tuple[int, int]:
    """(start, end) in mogg time: song.ini's preview_start_time (audio time,
    moved by the audio shift), else 35% into the song; 30 s long unless
    preview_end_time says otherwise."""
    start = ini_mod.get_int(meta, "preview_start_time")
    end = ini_mod.get_int(meta, "preview_end_time")
    if start is not None and start > 0:
        start = round(start + audio_shift_ms)
        end = round(end + audio_shift_ms) if end is not None and end > 0 else None
    else:
        start = round(song_length_ms * 0.35)
        end = None
    start = max(0, min(start, max(0, song_length_ms - 1000)))
    if end is None or end <= start:
        end = start + 30_000
    return start, min(end, song_length_ms)


def is_autochart(meta: dict[str, str]) -> bool:
    """Whether Autochart (github.com/dvar0/autochart) made any of the chart: its
    song.ini says so, or credits it as a charter, alone or among others (its older
    exports; must agree with CreditsAutochart in src/Content/autochart.cpp). Its
    `autochart_export` alone doesn't: that's on any song it exported, also one
    charted by hand."""
    if ini_mod.get_bool(meta, "autochart_ai_generated"):
        return True
    credits = clean_text(meta.get("charter", "")).lower().split(";")
    return any(c.strip() in ("autochart", "autochart (ai-generated)") for c in credits)


def _year(meta: dict[str, str]) -> int:
    m = re.search(r"\d{4}", meta.get("year", ""))
    return int(m.group()) if m else 0


def _floats(values) -> str:
    return " ".join(f"{float(v):.2f}" for v in values)


def make_dta(
    shortname: str,
    song_id: int,
    meta: dict[str, str],
    *,
    layout: dict,
    song_length_ms: int,
    parts: dict[str, bool],
    vocal_parts: int,
    hopo_threshold: int,
    audio_shift_ms: float = 0.0,
    solos: list[str] | None = None,
    average_bpm: float = 120.0,
    album_art: bool = True,
    song_path: str | None = None,
) -> str:
    """One songs.dta entry (text; write it with .encode("utf-8"))."""
    song_path = song_path or f"songs/{shortname}/{shortname}"
    tracks = layout.get("tracks", {})
    track_lines = []
    for part in TRACK_ORDER:
        channels = tracks.get(part) or []
        if channels:
            track_lines.append(f"({part} ({' '.join(str(c) for c in channels)}))")
    crowd = layout.get("crowd_channels") or []
    preview = preview_window(meta, song_length_ms, audio_shift_ms)
    rank = ranks(meta, parts)
    rating = ini_mod.get_int(meta, "rating", 4)
    rating = rating if rating in (1, 2, 3) else 4
    gender = ini_mod.get_str(meta, "vocal_gender", "male").lower()
    gender = gender if gender in ("male", "female") else "male"
    track_number = ini_mod.get_int(meta, "album_track")
    if track_number is None or track_number <= 0:
        track_number = ini_mod.get_int(meta, "track")
    if track_number is None or track_number <= 0:
        track_number = 1
    cents = ini_mod.get_int(meta, "tuning_offset_cents", 0) or 0

    lines = [
        f"({shortname}",
        f"   (name {dta_string(ini_mod.get_str(meta, 'name', shortname))})",
        f"   (artist {dta_string(ini_mod.get_str(meta, 'artist', 'Unknown Artist'))})",
        "   (master TRUE)",
        f"   (song_id {int(song_id)})",
        "   (song",
        f"      (name \"{song_path}\")",
        "      (tracks",
        "         (" + "\n          ".join(track_lines) + "))",
    ]
    if crowd:
        lines.append(f"      (crowd_channels {' '.join(str(c) for c in crowd)})")
    lines += [
        f"      (vocal_parts {int(vocal_parts)})",
        f"      (pans ({_floats(layout.get('pans', []))}))",
        f"      (vols ({_floats(layout.get('vols', []))}))",
        f"      (cores ({' '.join(str(int(c)) for c in layout.get('cores', []))}))",
        "      (drum_solo (seqs (kick.cue snare.cue tom1.cue tom2.cue crash.cue)))",
        "      (drum_freestyle (seqs (kick.cue snare.cue hat.cue ride.cue crash.cue)))",
        f"      (hopo_threshold {int(hopo_threshold)}))",
        "   (bank sfx/tambourine_bank.milo)",
        "   (drum_bank sfx/kit01_bank.milo)",
        f"   (anim_tempo {anim_tempo(average_bpm)})",
        "   (song_scroll_speed 2300)",
        f"   (preview {preview[0]} {preview[1]})",
        f"   (song_length {int(song_length_ms)})",
        "   (rank " + " ".join(f"({p} {rank[p]})" for p in RANK_ORDER) + ")",
    ]
    if solos:
        lines.append(f"   (solo ({' '.join(solos)}))")
    lines += [
        "   (format 10)",
        "   (version 30)",
        f"   (game_origin {'autochart' if is_autochart(meta) else 'clonehero'})",
        f"   (rating {rating})",
        f"   (genre {map_genre(meta.get('genre', ''))})",
        "   (sub_genre subgenre_other)",
        f"   (vocal_gender {gender})",
        f"   (year_released {_year(meta)})",
        f"   (album_art {'TRUE' if album_art else 'FALSE'})",
    ]
    album = ini_mod.get_str(meta, "album")
    if album:
        lines.append(f"   (album_name {dta_string(album)})")
    lines += [
        f"   (album_track_number {track_number})",
        f"   (tuning_offset_cents {cents})",
        "   (encoding utf8)",
        ")",
    ]
    return "\n".join(lines) + "\n"
