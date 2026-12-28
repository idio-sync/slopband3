"""A small standard MIDI file model for the Clone Hero converter (pure stdlib).

Notes are kept as paired objects (start and end tick), everything else as raw
events, so a file can be rescaled, edited and written again without losing
sysex, text or channel messages. Written files are always format 1, with each
track's name first and note-offs before note-ons on the same tick.
"""
from __future__ import annotations

from bisect import bisect_right
from dataclasses import dataclass, field
import struct

META = 0xFF
SYSEX = 0xF0
SYSEX_ESCAPE = 0xF7

META_TEXT = 0x01
META_TRACK_NAME = 0x03
META_LYRIC = 0x05
META_END = 0x2F
META_TEMPO = 0x51
META_TIME_SIGNATURE = 0x58

DEFAULT_TEMPO = 500_000  # microseconds per quarter note (120 BPM)


@dataclass
class Note:
    start: int
    end: int
    pitch: int
    velocity: int = 100
    channel: int = 0


@dataclass
class Event:
    """A non-note event: `data` is the whole event after its delta time
    (FF <type> <len> <data>, F0/F7 <len> <data>, or a channel message with its
    status byte)."""

    tick: int
    data: bytes

    @property
    def is_meta(self) -> bool:
        return self.data[:1] == b"\xff"

    @property
    def meta_type(self) -> int | None:
        return self.data[1] if self.is_meta and len(self.data) > 1 else None

    @property
    def is_sysex(self) -> bool:
        return self.data[:1] in (b"\xf0", b"\xf7")

    def body(self) -> bytes:
        """The payload of a meta or sysex event."""
        offset = 2 if self.is_meta else 1
        _, offset = read_vlq(self.data, offset)
        return self.data[offset:]

    @property
    def text(self) -> str | None:
        """Text of a text-like meta event (types 1-7), else None."""
        if self.is_meta and self.meta_type is not None and 1 <= self.meta_type <= 7:
            return decode_text(self.body())
        return None


@dataclass
class Track:
    name: str | None = None
    notes: list[Note] = field(default_factory=list)
    events: list[Event] = field(default_factory=list)

    def texts(self) -> list[tuple[int, str]]:
        return [(e.tick, e.text) for e in self.events if e.text is not None]

    def add_text(self, tick: int, text: str, meta_type: int = META_TEXT) -> None:
        self.events.append(meta_event(tick, meta_type, encode_text(text)))

    def add_note(self, start: int, end: int, pitch: int, velocity: int = 100) -> None:
        self.notes.append(Note(start, max(end, start + 1), pitch, velocity))

    def last_tick(self) -> int:
        last = 0
        for n in self.notes:
            last = max(last, n.end)
        for e in self.events:
            last = max(last, e.tick)
        return last


@dataclass
class Midi:
    tpq: int
    tracks: list[Track] = field(default_factory=list)
    format: int = 1

    def track(self, name: str) -> Track | None:
        for t in self.tracks:
            if t.name == name:
                return t
        return None


# --- text --------------------------------------------------------------------


def decode_text(raw: bytes) -> str:
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("cp1252", "replace")


def encode_text(text: str) -> bytes:
    return text.encode("utf-8")


# --- variable-length quantities ---------------------------------------------


def read_vlq(data: bytes, offset: int) -> tuple[int, int]:
    value = 0
    for _ in range(4):
        if offset >= len(data):
            raise ValueError("truncated MIDI variable-length quantity")
        byte = data[offset]
        offset += 1
        value = (value << 7) | (byte & 0x7F)
        if byte < 0x80:
            return value, offset
    raise ValueError("invalid MIDI variable-length quantity")


def write_vlq(value: int) -> bytes:
    if value < 0:
        raise ValueError("negative MIDI delta time")
    out = [value & 0x7F]
    value >>= 7
    while value:
        out.append(0x80 | (value & 0x7F))
        value >>= 7
    return bytes(reversed(out))


# --- event constructors ------------------------------------------------------


def meta_event(tick: int, meta_type: int, body: bytes) -> Event:
    return Event(tick, bytes([META, meta_type]) + write_vlq(len(body)) + body)


def text_event(tick: int, text: str, meta_type: int = META_TEXT) -> Event:
    return meta_event(tick, meta_type, encode_text(text))


def tempo_event(tick: int, us_per_quarter: int) -> Event:
    us_per_quarter = max(1, min(0xFFFFFF, int(us_per_quarter)))
    return meta_event(tick, META_TEMPO, us_per_quarter.to_bytes(3, "big"))


def time_signature_event(tick: int, numerator: int, denominator_exp: int) -> Event:
    clocks = max(1, 96 >> denominator_exp) if denominator_exp <= 5 else 3
    return meta_event(tick, META_TIME_SIGNATURE, bytes([numerator, denominator_exp, min(clocks, 255), 8]))


def sysex_event(tick: int, body: bytes) -> Event:
    """F0 <len> <body>; `body` includes the closing F7."""
    return Event(tick, bytes([SYSEX]) + write_vlq(len(body)) + body)


def phase_shift_sysex(tick: int, difficulty: int, kind: int, on: bool) -> Event:
    """Phase Shift's open/tap marker: F0 08 50 53 00 00 <difficulty> <kind> <on> F7."""
    return sysex_event(tick, bytes([0x50, 0x53, 0x00, 0x00, difficulty & 0xFF, kind, 1 if on else 0, 0xF7]))


# --- reading -----------------------------------------------------------------


def parse(data: bytes) -> Midi:
    if data[:4] != b"MThd" or len(data) < 14:
        raise ValueError("not a standard MIDI file")
    header_size, fmt, count, division = struct.unpack_from(">IHHH", data, 4)
    if header_size < 6:
        raise ValueError("bad MIDI header")
    if division & 0x8000 or division == 0:
        raise ValueError("MIDI file uses SMPTE time, not ticks per quarter note")
    midi = Midi(tpq=division, format=fmt)
    offset = 8 + header_size
    while offset + 8 <= len(data) and len(midi.tracks) < count:
        chunk, size = struct.unpack_from(">4sI", data, offset)
        offset += 8
        body = data[offset:offset + size]
        if len(body) < size:
            raise ValueError("truncated MIDI track")
        offset += size
        if chunk != b"MTrk":
            continue
        midi.tracks.append(_parse_track(body))
    return midi


def _parse_track(body: bytes) -> Track:
    track = Track()
    open_notes: dict[tuple[int, int], list[tuple[int, int]]] = {}
    offset = tick = 0
    running = 0
    while offset < len(body):
        delta, offset = read_vlq(body, offset)
        tick += delta
        if offset >= len(body):
            raise ValueError("truncated MIDI event")
        status = body[offset]
        if status == META:
            start = offset
            if offset + 2 > len(body):
                raise ValueError("truncated MIDI meta event")
            meta_type = body[offset + 1]
            size, offset = read_vlq(body, offset + 2)
            if offset + size > len(body):
                raise ValueError("truncated MIDI meta event")
            offset += size
            running = 0
            if meta_type == META_END:
                break
            event = Event(tick, bytes(body[start:offset]))
            if meta_type == META_TRACK_NAME and track.name is None:
                track.name = decode_text(event.body()).strip()
                continue
            track.events.append(event)
            continue
        if status in (SYSEX, SYSEX_ESCAPE):
            start = offset
            size, offset = read_vlq(body, offset + 1)
            if offset + size > len(body):
                raise ValueError("truncated MIDI sysex event")
            offset += size
            running = 0
            track.events.append(Event(tick, bytes(body[start:offset])))
            continue
        if status > 0xF0:
            raise ValueError("system message in a MIDI file")
        if status & 0x80:
            running = status
            offset += 1
        elif not running:
            raise ValueError("MIDI event has no running status")
        kind = running & 0xF0
        width = 1 if kind in (0xC0, 0xD0) else 2
        if offset + width > len(body):
            raise ValueError("truncated MIDI channel event")
        args = body[offset:offset + width]
        offset += width
        channel = running & 0x0F
        if kind in (0x80, 0x90):
            pitch, velocity = args[0], args[1]
            key = (channel, pitch)
            stack = open_notes.setdefault(key, [])
            if kind == 0x90 and velocity > 0:
                if stack:  # re-struck while on: the earlier one ends here
                    begin, vel = stack.pop(0)
                    if tick > begin:
                        track.notes.append(Note(begin, tick, pitch, vel, channel))
                stack.append((tick, velocity))
            elif stack:
                begin, vel = stack.pop(0)
                if tick > begin:
                    track.notes.append(Note(begin, tick, pitch, vel, channel))
                else:  # zero length: keep it as one tick
                    track.notes.append(Note(begin, begin + 1, pitch, vel, channel))
            continue
        track.events.append(Event(tick, bytes([running]) + bytes(args)))
    for (channel, pitch), stack in open_notes.items():
        for begin, vel in stack:
            end = max(tick, begin + 1)
            track.notes.append(Note(begin, end, pitch, vel, channel))
    track.notes.sort(key=lambda n: (n.start, n.pitch))
    return track


# --- writing -----------------------------------------------------------------


def serialize(midi: Midi) -> bytes:
    out = bytearray(struct.pack(">4sIHHH", b"MThd", 6, 1, len(midi.tracks), midi.tpq))
    for track in midi.tracks:
        body = _serialize_track(track)
        out += struct.pack(">4sI", b"MTrk", len(body)) + body
    return bytes(out)


def _serialize_track(track: Track) -> bytes:
    items: list[tuple[int, int, int, bytes]] = []
    seq = 0
    if track.name is not None:
        items.append((0, 0, seq, meta_event(0, META_TRACK_NAME, encode_text(track.name)).data))
        seq += 1
    for event in track.events:
        items.append((event.tick, 1, seq, event.data))
        seq += 1
    for note in track.notes:
        end = max(note.end, note.start + 1)
        ch = note.channel & 0x0F
        items.append((note.start, 3, seq, bytes([0x90 | ch, note.pitch & 0x7F, max(1, min(127, note.velocity))])))
        items.append((end, 2, seq, bytes([0x80 | ch, note.pitch & 0x7F, 0x40])))
        seq += 1
    items.sort(key=lambda item: (item[0], item[1], item[2]))
    body = bytearray()
    tick = 0
    for at, _, _, data in items:
        body += write_vlq(at - tick) + data
        tick = at
    body += write_vlq(0) + b"\xff\x2f\x00"
    return bytes(body)


def fix_overlaps(track: Track) -> int:
    """Make same-pitch notes (on any channel) never overlap: a note still on
    when the next one of its pitch starts ends there, and of two starting on
    the same tick the longer is kept. Returns how many notes changed."""
    by_pitch: dict[int, list[Note]] = {}
    for note in track.notes:
        by_pitch.setdefault(note.pitch, []).append(note)
    kept: list[Note] = []
    changed = 0
    for notes in by_pitch.values():
        notes.sort(key=lambda n: (n.start, -n.end))
        prev: Note | None = None
        for note in notes:
            if note.end <= note.start:
                note.end = note.start + 1
                changed += 1
            if prev is not None and note.start == prev.start:
                changed += 1
                continue
            if prev is not None and note.start < prev.end:
                prev.end = note.start
                changed += 1
            kept.append(note)
            prev = note
    kept.sort(key=lambda n: (n.start, n.pitch))
    track.notes = kept
    return changed


# --- tempo map ---------------------------------------------------------------


class TempoMap:
    """Ticks to milliseconds and back from a track's tempo events."""

    def __init__(self, tpq: int, tempos: list[tuple[int, int]]):
        self.tpq = tpq
        changes: dict[int, int] = {}
        for tick, tempo in sorted(tempos, key=lambda t: t[0]):
            changes[tick] = tempo
        if 0 not in changes:
            changes[0] = DEFAULT_TEMPO
        self.ticks = sorted(changes)
        self.tempos = [changes[t] for t in self.ticks]
        self.us = [0.0]
        for i in range(1, len(self.ticks)):
            span = self.ticks[i] - self.ticks[i - 1]
            self.us.append(self.us[-1] + span * self.tempos[i - 1] / tpq)

    @classmethod
    def from_track(cls, tpq: int, track: Track) -> "TempoMap":
        return cls(tpq, tempo_changes(track))

    def ms(self, tick: float) -> float:
        i = max(0, bisect_right(self.ticks, tick) - 1)
        return (self.us[i] + (tick - self.ticks[i]) * self.tempos[i] / self.tpq) / 1000.0

    def tick(self, ms: float) -> float:
        us = ms * 1000.0
        i = max(0, bisect_right(self.us, us) - 1)
        return self.ticks[i] + (us - self.us[i]) * self.tpq / self.tempos[i]

    def tempo_at(self, tick: int) -> int:
        return self.tempos[max(0, bisect_right(self.ticks, tick) - 1)]


MAX_TEMPO = 0xFFFFFF  # the most a tempo event's three bytes hold


def rescaled_tempos(tempos: list[tuple[int, int]], src_tpq: int, dst_tpq: int, scale) -> list[tuple[int, int]]:
    """A tempo map moved from src_tpq to dst_tpq, as (tick, us per quarter) at the new ticks.

    `scale` maps an old tick to its new (rounded) tick, as the notes are moved. Rounding each
    change's tick on its own moves it a little in time, and the error before it carries into
    everything after it; here each span's tempo is set so every change lands at the time it had,
    the microseconds lost to whole-number tempos carried into the next span. The last span keeps
    its tempo. Changes that land on one new tick become the later one.
    """
    old = TempoMap(src_tpq, tempos)
    # each new tick: the last old change that lands on it
    at: dict[int, int] = {}
    for i, tick in enumerate(old.ticks):
        at[scale(tick)] = i
    new_ticks = sorted(at)
    out: list[tuple[int, int]] = []
    elapsed = old.us[at[new_ticks[0]]] if new_ticks else 0.0  # the time the first one keeps
    for k, tick in enumerate(new_ticks):
        i = at[tick]
        if k + 1 == len(new_ticks):
            out.append((tick, old.tempos[i]))
            break
        nxt = new_ticks[k + 1]
        target = old.us[at[nxt]]  # when the next change came
        span = nxt - tick
        tempo = round((target - elapsed) * dst_tpq / span)
        tempo = max(1, min(MAX_TEMPO, tempo))
        elapsed += tempo * span / dst_tpq
        out.append((tick, tempo))
    return out


def beat_count(tpq: int, sigs: list[tuple[int, int, int]], end: int) -> int:
    """How many beats beat_grid would give, without making them."""
    total = 0
    for i, (tick, _, exp) in enumerate(sigs):
        stop = min(sigs[i + 1][0] if i + 1 < len(sigs) else end, end)
        if stop > tick:
            step = max(1, (tpq * 4) // (1 << exp))
            total += -(-(stop - tick) // step)
    return total


def tempo_changes(track: Track) -> list[tuple[int, int]]:
    return [
        (e.tick, int.from_bytes(e.body()[:3], "big"))
        for e in track.events
        if e.meta_type == META_TEMPO and len(e.body()) >= 3
    ]


def time_signatures(track: Track) -> list[tuple[int, int, int]]:
    """(tick, numerator, denominator exponent), the last at a tick winning."""
    sigs: dict[int, tuple[int, int]] = {}
    for e in track.events:
        if e.meta_type == META_TIME_SIGNATURE:
            body = e.body()
            if len(body) >= 2 and body[0] > 0:
                sigs[e.tick] = (body[0], min(body[1], 6))
    if 0 not in sigs:
        sigs[0] = (4, 2)
    return [(t, n, d) for t, (n, d) in sorted(sigs.items())]


def beat_grid(tpq: int, sigs: list[tuple[int, int, int]], end: int) -> list[tuple[int, bool]]:
    """Every beat from 0 to `end` (exclusive) as (tick, first beat of its bar).
    A beat is the time signature's denominator; a signature starts a new bar
    where it is."""
    beats: list[tuple[int, bool]] = []
    for i, (tick, numerator, exp) in enumerate(sigs):
        stop = sigs[i + 1][0] if i + 1 < len(sigs) else end
        step = max(1, (tpq * 4) // (1 << exp))
        n = 0
        t = tick
        while t < min(stop, end):
            beats.append((t, n % numerator == 0))
            n += 1
            t = tick + n * step
    return beats


def next_beat(tpq: int, sigs: list[tuple[int, int, int]], tick: int) -> int:
    """The first beat at or after `tick`."""
    for i, (start, _, exp) in enumerate(sigs):
        stop = sigs[i + 1][0] if i + 1 < len(sigs) else None
        if stop is not None and tick >= stop:
            continue
        step = max(1, (tpq * 4) // (1 << exp))
        if tick <= start:
            return start
        n = -(-(tick - start) // step)
        beat = start + n * step
        if stop is not None and beat > stop:
            return stop
        return beat
    return tick


def bar_ticks(tpq: int, numerator: int, exp: int) -> int:
    return numerator * ((tpq * 4) // (1 << exp))
