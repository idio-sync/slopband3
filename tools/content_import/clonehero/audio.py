"""A Clone Hero song's audio stems as one Rock Band 3 multichannel Ogg Vorbis stream.

Stems (`song`, `guitar`, `bass`, `rhythm`, `keys`, `vocals`, `vocals_1`, `vocals_2`, `drums`,
`drums_1`-`drums_4`, `crowd`; `.ogg`, `.opus`, `.mp3`, `.wav`, `.flac`, any case) are decoded
with `soundfile` (libsndfile), resampled to 44.1 kHz, and mixed into Rock Band's buses, each one
stereo pair, in Rock Band's order:

    drum   drums, or drums_1-drums_4 mixed (one pair; the numbered stems win over `drums`)
    bass   bass, or rhythm when there's no bass stem and the chart has a bass part
    guitar guitar, with rhythm mixed in when it isn't given to bass
    vocals vocals, or vocals_1 and vocals_2 mixed (the numbered stems win)
    keys   keys
    song   the rest (not in a track: always heard)
    crowd  crowd (crowd_channels)

A song with one stem only has it as `song`, whatever its name: Clone Hero plays a lone `guitar`
as the whole song. A charted part with no stem gets a silent pair: Rock Band 3 crashes
loading a part that has no channels. Mono stems become a pair. Every bus is padded to the longest; every stem
moves by `audio_shift_ms` (midi_fix's: the lead-in put before the chart less the song's
`delay` / .chart `Offset`): positive puts that much silence before the stems, negative cuts
that much from their start, so MIDI time 0 is the mogg's first sample. If mixing would
clip, every channel is scaled by the same amount, so the balance stays as the charter left it.

libvorbis encodes six channels as 5.1 (the sixth low-passed as an LFE), so a six-channel song
gets a silent seventh and eighth channel. Decoding and resampling stream block by block, so a
song takes a few MB of memory whatever its length.
"""
from __future__ import annotations

from dataclasses import dataclass, field
import io
from math import gcd
from pathlib import Path
from typing import BinaryIO, Callable, Iterable

import numpy as np
from numpy.lib.stride_tricks import sliding_window_view

RATE = 44100
EXTENSIONS = (".ogg", ".opus", ".mp3", ".wav", ".flac")
STEMS = ("song", "guitar", "bass", "rhythm", "keys", "vocals", "vocals_1", "vocals_2",
         "drums", "drums_1", "drums_2", "drums_3", "drums_4", "crowd")
BUS_ORDER = ("drum", "bass", "guitar", "vocals", "keys", "song", "crowd")
TRACK_BUSES = ("drum", "bass", "guitar", "vocals", "keys")
VORBIS_QUALITY = 0.5  # libvorbis VBR quality (0-1); about 160 kb/s a stereo pair
CLIP_TARGET = 0.97  # the peak a mix that would clip is scaled to
BLOCK = 1 << 16  # frames per mixing block
WRITE_BLOCK = 1 << 15  # frames per encoder write (one huge write overflows libsndfile's stack)


class AudioError(Exception):
    """A song's audio can't be used; the message is for the player."""


def _soundfile():
    try:
        import soundfile  # noqa: PLC0415  (in Content Import's runtime only)
    except (ImportError, OSError) as exc:
        raise AudioError("the audio converter (soundfile) isn't installed in Content Import's runtime") from exc
    return soundfile


def require_soundfile() -> None:
    """Raises AudioError (its cause the import's error) unless soundfile loads."""
    _soundfile()


def find_stems(names: Iterable[str]) -> dict[str, str]:
    """{stem: file name} for the files that are stems; the first extension in EXTENSIONS wins."""
    found: dict[str, tuple[int, str]] = {}
    for name in names:
        lower = name.lower()
        for rank, ext in enumerate(EXTENSIONS):
            if lower.endswith(ext):
                stem = lower[: -len(ext)]
                if stem in STEMS and (stem not in found or rank < found[stem][0]):
                    found[stem] = (rank, name)
                break
    return {stem: name for stem, (_, name) in found.items()}


def assign_buses(stems: Iterable[str], parts: dict[str, bool] | None = None) -> dict[str, list[str]]:
    """{bus: [stems mixed into it]} for the stems present, in BUS_ORDER.

    parts: the chart's parts (drum, bass, guitar, vocals, keys -> has notes). Each charted part
    without a stem of its own gets an empty (silent) bus: Rock Band 3 crashes loading a song
    whose played part has no channels (NewTrackWatcherImpl, seen with a song.ogg-only song).
    None: no silent buses, and rhythm goes to bass when there's no bass stem.
    """
    buses = _stem_buses(set(stems), True if parts is None else bool(parts.get("bass")))
    for part in TRACK_BUSES:
        if parts and parts.get(part) and part not in buses:
            buses[part] = []
    return {bus: buses[bus] for bus in BUS_ORDER if bus in buses}


def _stem_buses(present: set[str], has_bass_part: bool) -> dict[str, list[str]]:
    if len(present) == 1:
        return {"song": sorted(present)}
    buses: dict[str, list[str]] = {}
    numbered_drums = [s for s in ("drums_1", "drums_2", "drums_3", "drums_4") if s in present]
    if numbered_drums:
        buses["drum"] = numbered_drums
    elif "drums" in present:
        buses["drum"] = ["drums"]
    if "bass" in present:
        buses["bass"] = ["bass"]
    rhythm_to_bass = "rhythm" in present and "bass" not in present and has_bass_part
    if rhythm_to_bass:
        buses["bass"] = ["rhythm"]
    guitar = [s for s in ("guitar",) if s in present]
    if "rhythm" in present and not rhythm_to_bass:
        guitar.append("rhythm")
    if guitar:
        buses["guitar"] = guitar
    numbered_vocals = [s for s in ("vocals_1", "vocals_2") if s in present]
    if numbered_vocals:
        buses["vocals"] = numbered_vocals
    elif "vocals" in present:
        buses["vocals"] = ["vocals"]
    if "keys" in present:
        buses["keys"] = ["keys"]
    if "song" in present:
        buses["song"] = ["song"]
    if "crowd" in present:
        buses["crowd"] = ["crowd"]
    return buses


def channel_layout(buses: Iterable[str]) -> dict:
    """The DTA's channel layout for these buses (stereo each), as dta.py takes it."""
    tracks: dict[str, list[int]] = {}
    pans: list[float] = []
    cores: list[int] = []
    crowd: list[int] = []
    at = 0
    for bus in buses:
        pair = [at, at + 1]
        if bus in TRACK_BUSES:
            tracks[bus] = pair
        elif bus == "crowd":
            crowd = pair
        pans += [-1.0, 1.0]
        cores += [1, 1] if bus == "guitar" else [-1, -1]
        at += 2
    if at == 6:
        # libvorbis would encode six channels as 5.1: two silent ones keep every channel whole
        pans += [-1.0, 1.0]
        cores += [-1, -1]
        at += 2
    return {"tracks": tracks, "pans": pans, "vols": [0.0] * at, "cores": cores,
            "crowd_channels": crowd, "channels": at}


# ------------------------------------------------------------------ resampling

def _kaiser_sinc_table(up: int, down: int, taps: int = 64, beta: float = 8.6,
                       rolloff: float = 0.94) -> np.ndarray:
    """(up, taps) polyphase coefficients of a Kaiser-windowed sinc lowpass.

    Row p is the filter for an output whose position falls p/up of an input sample past an
    input sample; column j weighs input base - taps/2 + 1 + j. The cutoff sits at `rolloff`
    of the lower Nyquist frequency; each row sums to one (no gain change at DC).
    """
    half = taps // 2
    cutoff = rolloff * 0.5 / max(up, down)  # cycles per upsampled sample
    phase = np.arange(up)[:, None]
    j = np.arange(taps)[None, :]
    t = phase + (half - 1 - j) * up  # upsampled samples from the output to the input sample
    x = t / (half * up)
    window = np.i0(beta * np.sqrt(np.clip(1.0 - x * x, 0.0, None))) / np.i0(beta)
    h = 2 * cutoff * np.sinc(2 * cutoff * t) * window
    h /= h.sum(axis=1, keepdims=True)
    return h.astype(np.float32)


class Resampler:
    """Streams one signal from `rate_in` to `rate_out`: feed() input, take() output."""

    def __init__(self, rate_in: int, rate_out: int, channels: int, taps: int = 64):
        g = gcd(rate_in, rate_out)
        self.up, self.down = rate_out // g, rate_in // g
        self.channels = channels
        self.identity = self.up == self.down
        self.taps = taps
        self.half = taps // 2
        self.table = None if self.identity else _kaiser_sinc_table(self.up, self.down, taps)
        # input history: buf[0] is input sample buf_start (starts in the zeros before 0)
        self.buf = np.zeros((self.half, channels), np.float32)
        self.buf_start = -self.half
        self.n_next = 0  # next output sample
        self.ended = False
        self.frames_in = 0
        self.group = max(64, (1 << 18) // self.up)  # outputs per phase per block

    def output_length(self) -> int:
        """Output samples the whole input makes (valid once ended)."""
        return -(-self.frames_in * self.up // self.down)

    def feed(self, block: np.ndarray, last: bool = False) -> None:
        if len(block):
            self.buf = np.concatenate([self.buf, block.astype(np.float32, copy=False)])
            self.frames_in += len(block)
        if last and not self.ended:
            self.ended = True
            # zeros past the end, so the last outputs see a whole window
            self.buf = np.concatenate([self.buf, np.zeros((self.taps, self.channels), np.float32)])

    def take(self) -> np.ndarray:
        """Every output sample the input so far allows."""
        if self.identity:
            # the input as it is: everything fed since the last take
            start = self.n_next - self.buf_start
            out = self.buf[start:start + max(0, self.frames_in - self.n_next)]
            self.n_next += len(out)
            self.buf = self.buf[:0]
            self.buf_start = self.n_next
            return out
        up, down, half, taps = self.up, self.down, self.half, self.taps
        buf_end = self.buf_start + len(self.buf)  # one past the last input held
        limit = self.output_length() if self.ended else None
        windows = sliding_window_view(self.buf, taps, axis=0)  # (len-taps+1, ch, taps)
        pieces = []
        while True:
            # outputs n_next .. n_next + up*group - 1, the phases repeating every `up`
            count = up * self.group
            if limit is not None:
                count = min(count, limit - self.n_next)
            if count <= 0:
                break
            last_n = self.n_next + count - 1
            if (last_n * down) // up + half > buf_end - 1:
                # not enough input: as many whole phase cycles as there is input for
                usable = ((buf_end - 1 - half) * up) // down - self.n_next + 1
                if usable <= 0:
                    break
                count = min(count, usable)
            out = np.empty((count, self.channels), np.float32)
            for r in range(min(up, count)):
                n0 = self.n_next + r
                base = (n0 * down) // up
                phase = (n0 * down) % up
                rows = len(range(r, count, up))
                start = base - half + 1 - self.buf_start
                sel = windows[start:start + rows * down:down]
                out[r::up] = sel @ self.table[phase]
            pieces.append(out)
            self.n_next += count
        # drop input no later output needs
        keep_from = (self.n_next * down) // up - half + 1 - self.buf_start
        if keep_from > 0:
            self.buf = self.buf[keep_from:]
            self.buf_start += keep_from
        if not pieces:
            return np.zeros((0, self.channels), np.float32)
        return pieces[0] if len(pieces) == 1 else np.concatenate(pieces)


def resample(x: np.ndarray, rate_in: int, rate_out: int = RATE) -> np.ndarray:
    """A whole (frames, channels) signal resampled; ceil(frames * out / in) frames."""
    x = np.asarray(x, np.float32)
    if x.ndim == 1:
        x = x[:, None]
    if rate_in == rate_out:
        return x.copy()
    r = Resampler(rate_in, rate_out, x.shape[1])
    r.feed(x, last=True)
    return r.take()


# ------------------------------------------------------------------ decoding

# a file, its bytes, or something that opens it as a fresh binary stream each call
# (a .sng's stems, read as they're decoded: sng.SngFile.open)
Source = Path | str | bytes | Callable[[], BinaryIO]


def _open(sf, source: Source):
    if isinstance(source, (bytes, bytearray, memoryview)):
        return sf.SoundFile(io.BytesIO(bytes(source)))
    if callable(source):
        return sf.SoundFile(source())
    return sf.SoundFile(str(source))


class StemStream:
    """One stem decoded and resampled to 44.1 kHz stereo, read block by block."""

    def __init__(self, sf, name: str, source: Source):
        self.name = name
        try:
            self.file = _open(sf, source)
        except Exception as exc:  # noqa: BLE001 (libsndfile's errors are RuntimeError/LibsndfileError)
            raise AudioError(f"{name} can't be decoded ({_short(exc)})") from exc
        self.channels = self.file.channels
        self.rate = self.file.samplerate
        if self.channels < 1 or self.rate < 1000:
            raise AudioError(f"{name} has no audio")
        self.mono = self.channels == 1
        width = 1 if self.mono else 2
        if self.rate == RATE:
            self.resampler = None
        else:
            self.resampler = Resampler(self.rate, RATE, width)
        self.pending = np.zeros((0, width), np.float32)
        self.done = False
        self.produced = 0

    def _decoded(self, frames: int) -> np.ndarray:
        try:
            data = self.file.read(frames, dtype="float32", always_2d=True)
        except Exception as exc:  # noqa: BLE001
            raise AudioError(f"{self.name} can't be decoded ({_short(exc)})") from exc
        if self.channels > 2:
            # more than a pair: odd channels to the left, even to the right
            data = np.stack([data[:, 0::2].mean(axis=1), data[:, 1::2].mean(axis=1)], axis=1)
        return data

    def read(self, frames: int) -> np.ndarray:
        """The next `frames` stereo frames at 44.1 kHz; zeros once the stem has ended."""
        while len(self.pending) < frames and not self.done:
            data = self._decoded(BLOCK)
            last = len(data) < BLOCK
            if self.resampler is None:
                got = data
            else:
                self.resampler.feed(data, last=last)
                got = self.resampler.take()
            if len(got):
                self.pending = np.concatenate([self.pending, got])
            self.done = last
        out = self.pending[:frames]
        self.pending = self.pending[frames:]
        self.produced += len(out)
        if len(out) < frames:
            out = np.concatenate([out, np.zeros((frames - len(out), out.shape[1]), np.float32)])
        if self.mono:
            out = np.repeat(out, 2, axis=1)
        return out

    def length(self) -> int:
        """Frames at 44.1 kHz (from the decoder's count)."""
        frames = self.file.frames
        return frames if self.resampler is None else -(-frames * RATE // self.rate)

    def close(self):
        self.file.close()


def _short(exc: Exception) -> str:
    text = str(exc).strip().splitlines()
    return (text[0] if text else type(exc).__name__)[:160]


# ------------------------------------------------------------------ the song

@dataclass
class SongAudio:
    ogg: bytes
    layout: dict
    frames: int
    gain: float  # applied to every channel to keep the mix from clipping
    buses: dict[str, list[str]] = field(default_factory=dict)

    @property
    def seconds(self) -> float:
        return self.frames / RATE


def _mix_blocks(sf, sources: dict[str, Source], buses: dict[str, list[str]], shift_frames: int,
                frames: int):
    """Yield (block of every bus's channels, frames) until `frames` frames are done."""
    streams = {stem: StemStream(sf, stem, sources[stem]) for stem in sources}
    try:
        # positive shift: cut the stems' start; negative: silence before them
        skip = max(0, shift_frames)
        while skip:
            n = min(BLOCK, skip)
            for s in streams.values():
                s.read(n)
            skip -= n
        lead = max(0, -shift_frames)
        done = 0
        width = 2 * len(buses)
        while done < frames:
            n = min(BLOCK, frames - done)
            block = np.zeros((n, width), np.float32)
            silent = min(n, max(0, lead - done))
            m = n - silent
            if m:
                for b, bus in enumerate(buses):
                    for stem in buses[bus]:
                        block[silent:, 2 * b:2 * b + 2] += streams[stem].read(m)
            yield block
            done += n
    finally:
        for s in streams.values():
            s.close()


def _lengths(sf, sources: dict[str, Source]) -> list[int]:
    """Each stem's length in 44.1 kHz frames, from its decoder's count (nothing decoded)."""
    lengths = []
    for stem, src in sources.items():
        s = StemStream(sf, stem, src)
        try:
            lengths.append(s.length())
        finally:
            s.close()
    return lengths


def longest_stem_ms(sources: dict[str, Source]) -> float:
    """The longest stem's length in ms, as decoded and before any shift (for midi_fix)."""
    sf = _soundfile()
    sources = {stem.lower(): src for stem, src in sources.items() if stem.lower() in STEMS}
    if not sources:
        raise AudioError("no audio files (song.ogg, guitar.ogg, ...) found")
    return max(_lengths(sf, sources)) * 1000.0 / RATE


def convert(sources: dict[str, Source], *, audio_shift_ms: float = 0.0, min_seconds: float = 0.0,
            parts: dict[str, bool] | None = None, quality: float = VORBIS_QUALITY) -> SongAudio:
    """Decode, lay out and encode a song's stems ({stem: path or bytes}, from find_stems).

    audio_shift_ms: silence put before every stem, in ms; negative cuts that much from their
    start (midi_fix.FixedMidi.audio_shift_ms: the lead-in less the song's delay).
    min_seconds: the shortest the result may be (padded with silence), e.g. the chart's end.
    parts: the chart's parts (midi_fix.FixedMidi.parts), for silent pairs and rhythm's place.
    Raises AudioError with a player-readable reason.
    """
    sf = _soundfile()
    sources = {stem.lower(): src for stem, src in sources.items() if stem.lower() in STEMS}
    if not sources:
        raise AudioError("no audio files (song.ogg, guitar.ogg, ...) found")
    buses = assign_buses(sources, parts)
    used = {stem for stems in buses.values() for stem in stems}
    sources = {stem: src for stem, src in sources.items() if stem in used}
    layout = channel_layout(buses)

    # frames to cut from the stems' start (negative: silence before them)
    shift_frames = -int(round(audio_shift_ms * RATE / 1000.0))
    frames = max(_lengths(sf, sources)) - shift_frames
    frames = max(frames, int(round(min_seconds * RATE)), 1)

    # a pass for the peak, only where stems are mixed (a lone stem can't clip more than it did)
    gain = 1.0
    mixed = {bus: stems for bus, stems in buses.items() if len(stems) > 1}
    if mixed:
        peak = 0.0
        mixed_sources = {stem: sources[stem] for stems in mixed.values() for stem in stems}
        for block in _mix_blocks(sf, mixed_sources, mixed, shift_frames, frames):
            peak = max(peak, float(np.abs(block).max(initial=0.0)))
        if peak > 1.0:
            gain = CLIP_TARGET / peak

    channels = layout["channels"]
    out = io.BytesIO()
    try:
        with sf.SoundFile(out, "w", RATE, channels, format="OGG", subtype="VORBIS",
                          compression_level=max(0.0, min(1.0, 1.0 - quality))) as enc:
            for block in _mix_blocks(sf, sources, buses, shift_frames, frames):
                if gain != 1.0:
                    block *= gain
                if block.shape[1] < channels:
                    block = np.concatenate(
                        [block, np.zeros((len(block), channels - block.shape[1]), np.float32)], axis=1)
                for i in range(0, len(block), WRITE_BLOCK):
                    enc.write(block[i:i + WRITE_BLOCK])
    except AudioError:
        raise
    except Exception as exc:  # noqa: BLE001
        raise AudioError(f"the audio couldn't be encoded ({_short(exc)})") from exc
    return SongAudio(out.getvalue(), layout, frames, gain, buses)


def read_stem_sources(files: dict[str, Path | bytes]) -> dict[str, Source]:
    """{stem: source} from a song's files ({file name: path or bytes})."""
    stems = find_stems(files)
    return {stem: files[name] for stem, name in stems.items()}
