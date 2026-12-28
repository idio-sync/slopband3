"""Clone Hero / YARG song conversion: chart, MIDI, DTA, ids and .sng.

The audio, art, milo and packaging live elsewhere (games/clonehero.py and
the audio/mogg/art/milo modules). The chart side in three calls:

    meta = ini.read_song_ini(song_ini_bytes)      # or sng.SngFile(...).metadata
    name = find_chart(file_names)                  # "notes.mid" / "notes.chart"
    prepared = prepare_chart(name, chart_bytes, meta, audio_length_ms=longest_stem_ms)
    # pad every stem with prepared.audio_shift_ms of silence at the start
    # (cut that much when negative), then build the mogg and its layout
    dta_bytes = make_songs_dta(prepared, layout)

Modules: ini (song.ini), chart (.chart -> MIDI), midi (the MIDI model),
midi_fix (RB3-ready MIDI), midi_check (MidiReader's rules), dta (songs.dta),
ids (shortname and song_id), sng (.sng containers).
"""
from __future__ import annotations

from dataclasses import dataclass, field
import struct

from . import chart as chart_mod
from . import dta as dta_mod
from . import ids as ids_mod
from . import ini as ini_mod
from . import midi_check, midi_fix

CHART_NAMES = ("notes.mid", "notes.midi", "notes.chart")


@dataclass
class PreparedChart:
    chart_name: str
    chart_bytes: bytes          # the source chart file, as the ids hash it
    midi: bytes                 # RB3-ready MIDI (midi_check passes)
    metadata: dict[str, str]    # song.ini, blanks filled from a .chart's [Song]
    shortname: str
    song_id: int
    song_length_ms: int
    audio_shift_ms: float       # silence before every stem (negative: cut from the start)
    lead_in_ms: float
    delay_ms: float
    hopo_threshold: int         # 480-tick HOPO threshold for the DTA
    parts: dict[str, bool]      # guitar, bass, drum, keys, vocals -> has notes
    vocal_parts: int
    solos: list[str]
    average_bpm: float
    drum_kind: str | None
    notes: list[str] = field(default_factory=list)
    stats: dict = field(default_factory=dict)
    milo: bytes | None = None   # the song milo (songs/<s>/gen/<s>.milo_xbox) with its venue


def find_chart(names) -> str | None:
    """The chart file among a song's file names: notes.mid before
    notes.chart, then any other .chart ("[Y]"/"[F]" ones first), as the
    GuitarGame_ChartFormats docs suggest."""
    by_lower = {n.lower(): n for n in names}
    for wanted in CHART_NAMES:
        if wanted in by_lower:
            return by_lower[wanted]
    charts = [n for n in names if n.lower().endswith(".chart")]
    charts.sort(key=lambda n: (0 if any(s in n.lower() for s in ("[y]", "[f]", "(y)", "(f)")) else 1, n.lower()))
    return charts[0] if charts else None


def prepare_chart(
    chart_name: str,
    chart_bytes: bytes,
    meta: dict[str, str],
    *,
    audio_length_ms: float | None = None,
    min_lead_in_ms: float = midi_fix.MIN_LEAD_IN_MS,
) -> PreparedChart:
    """Convert and fix a song's chart; raises ValueError with a readable
    reason when it can't be (no playable part, a broken file, ...)."""
    is_chart = chart_name.lower().endswith(".chart")
    meta = dict(meta)
    stats: dict = {}
    if is_chart:
        conv = chart_mod.convert_chart(chart_bytes, meta)
        meta = ini_mod.merge_metadata(meta, conv.metadata)
        source = conv.midi
        hopo = conv.hopo_threshold
        delay = ini_mod.delay_ms(meta, conv.offset_seconds)
        stats = {"chart": conv.stats, "skipped_sections": conv.skipped_sections, "lyrics": len(conv.lyrics)}
    else:
        if chart_bytes[:4] != b"MThd" or len(chart_bytes) < 14:
            raise ValueError(f"{chart_name} is not a MIDI file")
        division = struct.unpack_from(">H", chart_bytes, 12)[0]
        if not 0 < division < 0x8000:
            raise ValueError(f"{chart_name} uses SMPTE timing")
        source = chart_bytes
        hopo = ini_mod.to_480(ini_mod.hopo_threshold(meta, chart_format="mid", resolution=division), division)
        delay = ini_mod.delay_ms(meta)
    shortname, song_id = ids_mod.song_identity(chart_bytes, meta)
    try:
        fixed = midi_fix.fix_midi(source, meta, delay_ms=delay, audio_length_ms=audio_length_ms,
                                  min_lead_in_ms=min_lead_in_ms, song_milo_name=shortname)
    except (IndexError, struct.error) as exc:
        raise ValueError(f"{chart_name} could not be read: {exc}") from exc
    midi_check.require_rb3_midi(fixed.data)
    return PreparedChart(
        chart_name=chart_name,
        chart_bytes=chart_bytes,
        midi=fixed.data,
        metadata=meta,
        shortname=shortname,
        song_id=song_id,
        song_length_ms=fixed.song_length_ms,
        audio_shift_ms=fixed.audio_shift_ms,
        lead_in_ms=fixed.lead_in_ms,
        delay_ms=delay,
        hopo_threshold=hopo,
        parts=fixed.parts,
        vocal_parts=fixed.vocal_parts,
        solos=fixed.solos,
        average_bpm=fixed.average_bpm,
        drum_kind=fixed.drum_kind,
        notes=fixed.notes + [f"dropped track {t}" for t in fixed.dropped_tracks],
        stats=stats,
        milo=fixed.milo,
    )


def make_songs_dta(prepared: PreparedChart, layout: dict, *, album_art: bool = True,
                   song_path: str | None = None) -> bytes:
    """songs/songs.dta for a prepared song and its mogg's channel layout."""
    return dta_mod.make_dta(
        prepared.shortname,
        prepared.song_id,
        prepared.metadata,
        layout=layout,
        song_length_ms=prepared.song_length_ms,
        parts=prepared.parts,
        vocal_parts=prepared.vocal_parts,
        hopo_threshold=prepared.hopo_threshold,
        audio_shift_ms=prepared.audio_shift_ms,
        solos=prepared.solos,
        average_bpm=prepared.average_bpm,
        album_art=album_art,
        song_path=song_path,
    ).encode("utf-8")
