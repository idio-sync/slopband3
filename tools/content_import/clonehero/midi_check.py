"""A checker for MIDI files as Rock Band 3 reads them (pure stdlib).

No MidiReader source is in this repository, so the rules are the ones the
Clone Hero design lists (rb3-xenon MidiReader.cpp: format 1 at 480 ticks per
quarter only) and Rock Band's MIDI conventions (the RB pages of
GuitarGame_ChartFormats, CC0):

- an `MThd` of length 6, format 1, 480 ticks per quarter, and as many `MTrk`
  chunks as it says, each well formed (lengths, variable-length numbers,
  running status) and ending with one end-of-track event;
- the first track is the tempo map: tempo and time signature events, a tempo
  at tick 0, no notes; no other track has tempo or time signature events;
- every other track starts with its name at tick 0, names are unique and
  ones Rock Band 3 knows; at least one part has notes;
- `BEAT` (notes 12 and 13 only) and `EVENTS` with `[music_start]` and one
  `[end]`, after every note starts, the last beat before it;
- every note-on has its note-off, and no note is struck again while it is
  still on (any channel), no note-off without a note-on;
- PART DRUMS has a `[mix <d> drums...]` event for each difficulty (the game
  warns per difficulty without one).
"""
from __future__ import annotations

import re
import struct

from .midi import decode_text, read_vlq

TPQ = 480
KNOWN_TRACKS = {
    "PART GUITAR", "PART BASS", "PART DRUMS", "PART KEYS", "PART VOCALS", "HARM1", "HARM2",
    "HARM3", "EVENTS", "BEAT", "VENUE", "PART REAL_GUITAR", "PART REAL_GUITAR_22",
    "PART REAL_BASS", "PART REAL_BASS_22", "PART REAL_KEYS_E", "PART REAL_KEYS_M",
    "PART REAL_KEYS_H", "PART REAL_KEYS_X", "PART KEYS_ANIM_LH", "PART KEYS_ANIM_RH",
}
PARTS = {"PART GUITAR", "PART BASS", "PART DRUMS", "PART KEYS", "PART VOCALS", "HARM1", "HARM2",
         "HARM3"}
_MIX = re.compile(r"^\[mix ([0-3]) drums\d\w*\]$")


class _Track:
    def __init__(self):
        self.name: str | None = None
        self.name_tick: int | None = None
        self.first_is_name = False
        self.notes: list[tuple[int, int, int]] = []  # (start, end, pitch)
        self.texts: list[tuple[int, str]] = []
        self.tempos: list[int] = []
        self.signatures = 0
        self.channel_events = 0


def _read_track(body: bytes, index: int, problems: list[str]) -> _Track:
    track = _Track()
    where = f"track {index}"
    offset = tick = 0
    running = 0
    first = True
    ended = False
    on: dict[int, int] = {}
    while offset < len(body):
        try:
            delta, offset = read_vlq(body, offset)
        except ValueError as exc:
            problems.append(f"{where}: {exc}")
            return track
        tick += delta
        if offset >= len(body):
            problems.append(f"{where}: truncated event")
            return track
        status = body[offset]
        if status == 0xFF:
            if offset + 2 > len(body):
                problems.append(f"{where}: truncated meta event")
                return track
            kind = body[offset + 1]
            try:
                size, offset = read_vlq(body, offset + 2)
            except ValueError as exc:
                problems.append(f"{where}: {exc}")
                return track
            data = body[offset:offset + size]
            if len(data) < size:
                problems.append(f"{where}: truncated meta event")
                return track
            offset += size
            running = 0
            if kind == 0x2F:
                ended = True
                if offset != len(body):
                    problems.append(f"{where}: data after the end of track")
                break
            if kind == 0x03 and track.name is None:
                track.name = decode_text(data).strip()
                track.name_tick = tick
                track.first_is_name = first
            elif 1 <= kind <= 7:
                track.texts.append((tick, decode_text(data).strip()))
            elif kind == 0x51:
                track.tempos.append(tick)
            elif kind == 0x58:
                track.signatures += 1
            first = False
            continue
        first = False
        if status in (0xF0, 0xF7):
            try:
                size, offset = read_vlq(body, offset + 1)
            except ValueError as exc:
                problems.append(f"{where}: {exc}")
                return track
            offset += size
            running = 0
            if offset > len(body):
                problems.append(f"{where}: truncated sysex")
                return track
            continue
        if status > 0xF0:
            problems.append(f"{where}: system message 0x{status:02X} in a file")
            return track
        if status & 0x80:
            running = status
            offset += 1
        elif not running:
            problems.append(f"{where}: event without running status at tick {tick}")
            return track
        kind = running & 0xF0
        width = 1 if kind in (0xC0, 0xD0) else 2
        if offset + width > len(body):
            problems.append(f"{where}: truncated channel event")
            return track
        args = body[offset:offset + width]
        offset += width
        track.channel_events += 1
        if kind not in (0x80, 0x90):
            continue
        pitch, velocity = args[0], args[1]
        name = track.name or where
        if kind == 0x90 and velocity > 0:
            if pitch in on:
                problems.append(f"{name}: note {pitch} struck again at tick {tick} while on since {on[pitch]}")
                track.notes.append((on[pitch], tick, pitch))
            on[pitch] = tick
        else:
            if pitch not in on:
                problems.append(f"{name}: note-off for {pitch} at tick {tick} without a note-on")
                continue
            track.notes.append((on.pop(pitch), tick, pitch))
    if not ended:
        problems.append(f"{where}: no end-of-track event")
    for pitch, start in sorted(on.items()):
        problems.append(f"{track.name or where}: note {pitch} at tick {start} never ends")
    return track


def check_midi(data: bytes) -> list[str]:
    """Every rule `data` breaks, as readable lines; empty when Rock Band 3
    would take it."""
    problems: list[str] = []
    if data[:4] != b"MThd" or len(data) < 14:
        return ["not a standard MIDI file"]
    size, fmt, count, division = struct.unpack_from(">IHHH", data, 4)
    if size != 6:
        problems.append(f"MThd length {size}, not 6")
    if fmt != 1:
        problems.append(f"format {fmt}, not 1")
    if division != TPQ:
        problems.append(f"{division} ticks per quarter, not {TPQ}")
    offset = 8 + size
    tracks: list[_Track] = []
    while offset < len(data):
        if offset + 8 > len(data):
            problems.append("trailing bytes after the last chunk")
            break
        chunk, length = struct.unpack_from(">4sI", data, offset)
        offset += 8
        body = data[offset:offset + length]
        if len(body) < length:
            problems.append(f"chunk {chunk!r} runs past the end of the file")
            break
        offset += length
        if chunk != b"MTrk":
            problems.append(f"unknown chunk {chunk!r}")
            continue
        tracks.append(_read_track(body, len(tracks), problems))
    if len(tracks) != count:
        problems.append(f"header says {count} tracks, file has {len(tracks)}")
    if not tracks:
        return problems + ["no tracks"]

    tempo = tracks[0]
    if tempo.notes or tempo.channel_events:
        problems.append("the first track (tempo map) has channel events")
    if 0 not in tempo.tempos:
        problems.append("no tempo at tick 0 in the first track")
    names: dict[str, _Track] = {}
    for i, track in enumerate(tracks[1:], 1):
        if track.tempos or track.signatures:
            problems.append(f"{track.name or f'track {i}'}: tempo or time signature outside the tempo map")
        if track.name is None:
            problems.append(f"track {i} has no name")
            continue
        if not track.first_is_name or track.name_tick != 0:
            problems.append(f"{track.name}: its name isn't its first event at tick 0")
        if track.name in names:
            problems.append(f"two tracks named {track.name}")
        if track.name not in KNOWN_TRACKS:
            problems.append(f"track name {track.name!r} isn't one Rock Band 3 reads")
        names.setdefault(track.name, track)

    if not any(names.get(p) and names[p].notes for p in PARTS):
        problems.append("no part has notes")
    beat = names.get("BEAT")
    events = names.get("EVENTS")
    if beat is None:
        problems.append("no BEAT track")
    elif not beat.notes:
        problems.append("BEAT has no notes")
    elif any(p not in (12, 13) for _, _, p in beat.notes):
        problems.append("BEAT has notes other than 12 and 13")
    end_tick = None
    if events is None:
        problems.append("no EVENTS track")
    else:
        ends =[tick for tick, t in events.texts if t == "[end]"]
        starts = [tick for tick, t in events.texts if t == "[music_start]"]
        if not starts:
            problems.append("EVENTS has no [music_start]")
        if len(ends) != 1:
            problems.append(f"EVENTS has {len(ends)} [end] events, not 1")
        if ends:
            end_tick = max(ends)
            if starts and min(starts) >= end_tick:
                problems.append("[music_start] isn't before [end]")
    if end_tick is not None:
        for name, track in names.items():
            late = [s for s, _, _ in track.notes if s >= end_tick]
            if late:
                problems.append(f"{name}: {len(late)} notes at or after [end]")
        if beat is not None and beat.notes and max(s for s, _, _ in beat.notes) >= end_tick:
            problems.append("BEAT's last beat isn't before [end]")
    drums = names.get("PART DRUMS")
    if drums is not None and drums.notes:
        mixed = {int(m.group(1)) for _, t in drums.texts if (m := _MIX.match(t))}
        for d in range(4):
            if d not in mixed:
                problems.append(f"PART DRUMS has no [mix {d} drums...] event")
    return problems


def require_rb3_midi(data: bytes) -> None:
    """Raise ValueError listing the problems when `data` breaks a rule."""
    problems = check_midi(data)
    if problems:
        raise ValueError("MIDI not ready for Rock Band 3: " + "; ".join(problems[:10]))
