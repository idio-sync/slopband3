"""song.ini reading for Clone Hero / YARG songs (pure stdlib).

The format, as TheNathannator's GuitarGame_ChartFormats (CC0) documents it:
an INI file whose `[song]` (any case) section holds the metadata. Keys are
read case-insensitively and returned lowercased; values are stripped strings,
blank ones kept as "". Files come in UTF-8 (with or without a BOM), UTF-16
with a BOM, or a Windows code page; all are read.

A .chart's `[Song]` block fills in what song.ini lacks (`chart_metadata`,
`merge_metadata`); song.ini wins where both have a value.
"""
from __future__ import annotations

import re

SONG_SECTION = "song"


def decode_text(data: bytes) -> str:
    """Text of a song.ini or .chart, whatever its encoding."""
    if data.startswith(b"\xef\xbb\xbf"):
        return data[3:].decode("utf-8", "replace")
    if data.startswith((b"\xff\xfe", b"\xfe\xff")):
        return data.decode("utf-16", "replace")
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        pass
    try:
        return data.decode("cp1252")
    except UnicodeDecodeError:
        return data.decode("latin-1")


def read_song_ini(data: bytes) -> dict[str, str]:
    """song.ini bytes -> {lowercased key: stripped value}.

    Reads the `[song]` section (any case). A file without one is read from its
    first section, or from the keys before any section. A key given twice keeps
    its last non-blank value.
    """
    sections: dict[str, dict[str, str]] = {}
    order: list[str] = []
    current = ""
    for raw in decode_text(data).replace("\x00", "").splitlines():
        line = raw.strip().lstrip("﻿")
        if not line or line[0] in ";#":
            continue
        if line.startswith("[") and "]" in line:
            current = line[1:line.index("]")].strip().lower()
            if current not in sections:
                sections[current] = {}
                order.append(current)
            continue
        if "=" not in line:
            continue
        key, value = line.split("=", 1)
        key = key.strip().lower()
        if not key:
            continue
        values = sections.setdefault(current, {})
        if current not in order:
            order.append(current)
        value = value.strip()
        if value or key not in values:
            values[key] = value
    if SONG_SECTION in sections:
        return dict(sections[SONG_SECTION])
    for name in order:
        if sections.get(name):
            return dict(sections[name])
    return {}


# .chart [Song] names -> song.ini keys (values converted below)
_CHART_KEYS = {
    "name": "name",
    "artist": "artist",
    "album": "album",
    "genre": "genre",
    "year": "year",
    "charter": "charter",
}


def chart_metadata(song: dict[str, str]) -> dict[str, str]:
    """A .chart `[Song]` section (keys as written, values unquoted) as
    song.ini keys: name, artist, album, genre, year (", 2002" -> "2002"),
    charter, preview_start_time / preview_end_time (seconds -> ms)."""
    lowered = {k.lower(): v for k, v in song.items()}
    out: dict[str, str] = {}
    for chart_key, ini_key in _CHART_KEYS.items():
        value = lowered.get(chart_key, "").strip()
        if ini_key == "year":
            value = value.lstrip(", ").strip()
        if value:
            out[ini_key] = value
    for chart_key, ini_key in (("previewstart", "preview_start_time"), ("previewend", "preview_end_time")):
        seconds = _float(lowered.get(chart_key))
        if seconds is not None and seconds > 0:
            out[ini_key] = str(round(seconds * 1000))
    return out


def merge_metadata(ini: dict[str, str], fallback: dict[str, str]) -> dict[str, str]:
    """song.ini values, with blanks and missing keys filled from `fallback`."""
    merged = dict(ini)
    for key, value in fallback.items():
        if not merged.get(key, "").strip():
            merged[key] = value
    return merged


def _float(value: str | None) -> float | None:
    if value is None:
        return None
    try:
        return float(value.strip())
    except ValueError:
        return None


def get_str(meta: dict[str, str], key: str, default: str = "") -> str:
    value = meta.get(key, "")
    return value.strip() if value and value.strip() else default


def get_int(meta: dict[str, str], key: str, default: int | None = None) -> int | None:
    """An integer tag; "4.0" reads as 4; blank or unreadable -> default."""
    value = meta.get(key)
    if value is None:
        return default
    m = re.match(r"\s*([+-]?\d+(?:\.\d*)?)", value)
    if not m:
        return default
    return int(float(m.group(1)))


def get_float(meta: dict[str, str], key: str, default: float | None = None) -> float | None:
    value = _float(meta.get(key))
    return default if value is None else value


def get_bool(meta: dict[str, str], key: str, default: bool = False) -> bool:
    value = meta.get(key, "").strip().lower()
    if value in ("1", "true", "yes", "on"):
        return True
    if value in ("0", "false", "no", "off"):
        return False
    return default


def hopo_threshold(meta: dict[str, str], *, chart_format: str, resolution: int) -> int:
    """The HOPO threshold, in the chart's own ticks, as Clone Hero uses it.

    `hopo_frequency` (ticks) wins, then `eighthnote_hopo` (an eighth note),
    then the format's default: (65/192) of a beat for .chart, a third of a
    beat plus one tick for .mid. A note this close to the one before, or
    closer, is a natural HOPO.
    """
    freq = get_int(meta, "hopo_frequency")
    if freq is not None and freq > 0:
        return freq
    if get_bool(meta, "eighthnote_hopo"):
        return resolution // 2 + (0 if chart_format == "chart" else 1)
    if chart_format == "chart":
        return (65 * resolution) // 192
    return resolution // 3 + 1


def to_480(ticks: int, resolution: int) -> int:
    return (ticks * 480 * 2 + resolution) // (2 * resolution)


def delay_ms(meta: dict[str, str], chart_offset_seconds: float | None = None) -> float:
    """How much later than the audio the chart's notes play, in milliseconds.

    song.ini's `delay` ("Delays the chart relative to the audio ... Higher =
    later notes", ms) when it is set and not 0, else the .chart's [Song]
    `Offset` in seconds ("start time of the audio; a higher value makes the
    audio start sooner", i.e. the audio is that far in at chart time 0, which
    is the same direction as `delay`). Chart time t sounds at audio time
    t + delay_ms. A negative value (Offset = -2) means the audio starts that
    long after the chart's time 0.
    """
    delay = get_float(meta, "delay")
    if delay:
        return float(delay)
    if chart_offset_seconds:
        return float(chart_offset_seconds) * 1000.0
    return 0.0
