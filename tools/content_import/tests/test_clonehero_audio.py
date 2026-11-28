"""Clone Hero audio: stems, channel layout, resampling, the mogg's header and seek map.

The encoder tests need `soundfile` (Content Import's runtime has it); they're skipped
without it. Everything else runs on NumPy alone, the mogg ones on a hand-made Vorbis stream.
"""
import io
import math
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import wave

import numpy as np

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import.clonehero import audio as A  # noqa: E402
from content_import.clonehero import mogg as M  # noqa: E402

try:
    import soundfile  # noqa: F401
    HAVE_SOUNDFILE = True
except (ImportError, OSError):
    HAVE_SOUNDFILE = False


# ------------------------------------------------------------------ a hand-made Vorbis stream

class _Bits:
    def __init__(self):
        self.bits: list[int] = []

    def put(self, value: int, count: int):
        self.bits += [(value >> i) & 1 for i in range(count)]

    def bytes(self) -> bytes:
        out = bytearray((len(self.bits) + 7) // 8)
        for i, b in enumerate(self.bits):
            out[i >> 3] |= b << (i & 7)
        return bytes(out)


def vorbis_ident(channels=2, rate=44100, bs0=256, bs1=2048) -> bytes:
    sizes = (bs1.bit_length() - 1) << 4 | (bs0.bit_length() - 1)
    return (b"\x01vorbis" + struct.pack("<IBIiii", 0, channels, rate, 0, 0, 0)
            + bytes([sizes, 1]))


def vorbis_setup(blockflags) -> bytes:
    """A setup header whose codebooks etc. are filler, ending in real mode fields."""
    bits = _Bits()
    bits.put(0x3FF, 10)  # filler (not zeros, so it can't pass for a mode)
    bits.put(len(blockflags) - 1, 6)
    for flag in blockflags:
        bits.put(flag, 1)
        bits.put(0, 16)
        bits.put(0, 16)
        bits.put(0, 8)
    bits.put(1, 1)  # framing
    return b"\x05vorbis" + b"\xAB\xCD\xEF" + bits.bytes()


def audio_packet(mode: int, mode_bits: int, size: int) -> bytes:
    bits = _Bits()
    bits.put(0, 1)
    bits.put(mode, mode_bits)
    head = bits.bytes()
    return head + bytes([0x5A]) * (size - len(head))


def ogg_pages(pages, serial=1234) -> bytes:
    """pages: [(granule, flags, [segment lacing values], body bytes)] -> Ogg bytes (no CRC)."""
    out = bytearray()
    for seq, (granule, flags, lacing, body) in enumerate(pages):
        out += b"OggS" + bytes([0, flags]) + struct.pack("<qIII", granule, serial, seq, 0)
        out += bytes([len(lacing)]) + bytes(lacing) + body
    return bytes(out)


def lacing_for(size: int) -> list[int]:
    return [255] * (size // 255) + [size % 255]


def build_stream(modes, sizes, per_page, bs=(256, 2048), split_last=False):
    """An Ogg Vorbis stream of audio packets with these modes and sizes, `per_page` a page.

    split_last: the last packet of each page carries on to the next page (continued pages).
    Returns (ogg, the end sample of each audio packet, the page each packet starts on).
    """
    flags = [0, 1]
    mode_bits = 1
    headers = [vorbis_ident(bs0=bs[0], bs1=bs[1]), b"\x03vorbis" + b"\x00" * 8, vorbis_setup(flags)]
    pages = [(0, 2, lacing_for(len(headers[0])), headers[0])]
    pages.append((0, 0, lacing_for(len(headers[1])) + lacing_for(len(headers[2])), headers[1] + headers[2]))
    packets = [audio_packet(m, mode_bits, s) for m, s in zip(modes, sizes)]
    ends, sample, previous = [], 0, None
    for m in modes:
        size = bs[flags[m]]
        if previous is not None:
            sample += previous // 4 + size // 4
        previous = size
        ends.append(sample)
    starts_on = []
    carry = b""  # the part of a split packet still to write
    carried = False
    i = 0
    while i < len(packets) or carry:
        lacing, body = [], b""
        flag = 1 if carried else 0
        last_end = None
        if carry:
            lacing += lacing_for(len(carry))
            body += carry
            last_end = ends[i - 1]
            carry = b""
            carried = False
        count = 0
        while i < len(packets) and count < per_page:
            pkt = packets[i]
            starts_on.append(len(pages))
            if split_last and count == per_page - 1 and i + 1 < len(packets):
                # the first 255 bytes here (a lacing value of 255: not ended), the rest next page
                lacing.append(255)
                body += pkt[:255]
                carry = pkt[255:]
                carried = True
                i += 1
                count += 1
                break
            lacing += lacing_for(len(pkt))
            body += pkt
            last_end = ends[i]
            i += 1
            count += 1
        granule = last_end if last_end is not None else -1
        is_last = i >= len(packets) and not carry
        pages.append((granule, flag | (4 if is_last else 0), lacing, body))
    return ogg_pages(pages), ends, starts_on


class MoggTest(unittest.TestCase):
    def test_mode_blockflags_read_from_the_end(self):
        self.assertEqual(M.vorbis_mode_blockflags(vorbis_setup([0, 1])), [0, 1])
        self.assertEqual(M.vorbis_mode_blockflags(vorbis_setup([1, 0, 0, 1])), [1, 0, 0, 1])
        self.assertEqual(M.vorbis_mode_blockflags(vorbis_setup([1])), [1])

    def test_packet_samples_and_page_starts(self):
        modes = [1] * 40 + [0] * 8 + [1] * 40
        ogg, ends, starts_on = build_stream(modes, [600] * len(modes), per_page=7)
        st = M.analyse(ogg)
        self.assertEqual((st.channels, st.rate), (2, 44100))
        self.assertEqual(st.total_samples, ends[-1])
        # each page's seek sample: the end of the first packet that starts on it
        first_on: dict[int, int] = {}
        for index, page in enumerate(starts_on):
            first_on.setdefault(page, ends[index])
        for page, sample in first_on.items():
            self.assertEqual(st.start_sample[page], sample)
        # long-long packets are 1024 samples, long-short 576, short-short 128
        self.assertEqual(ends[1] - ends[0], 1024)
        self.assertEqual(ends[40] - ends[39], 576)
        self.assertEqual(ends[41] - ends[40], 128)

    def test_continued_pages_seek_past_the_carried_packet(self):
        modes = [1] * 60
        ogg, ends, starts_on = build_stream(modes, [700] * 60, per_page=5, split_last=True)
        st = M.analyse(ogg)
        pages = st.pages
        for index, page in enumerate(pages):
            if page.continued and st.start_sample[index] is not None:
                # the first packet starting here is the one after the carried one
                first = starts_on.index(index)
                self.assertEqual(st.start_sample[index], ends[first])

    def test_seek_map_entries(self):
        modes = [1] * 2000
        ogg, ends, _ = build_stream(modes, [300] * 2000, per_page=10)
        st = M.analyse(ogg)
        entries = M.seek_map(st)
        self.assertEqual(len(entries), st.total_samples // M.GRANULARITY + 1)
        self.assertEqual(entries[0], (0, 0))
        offsets = [p.offset for p in st.pages]
        for k, (offset, sample) in enumerate(entries):
            self.assertEqual(offset % M.SEEK_ALIGN, 0)
            self.assertLessEqual(sample, k * M.GRANULARITY)
            if offset:
                # the first page at or after the offset starts a packet ending at `sample`
                page = next(i for i, o in enumerate(offsets) if o >= offset)
                self.assertEqual(st.start_sample[page], sample)
        # and as late as it can be: the next 32 KB point would be past the target
        for k, (offset, sample) in enumerate(entries):
            later = [e for e in entries if e[0] > offset]
            if later:
                self.assertGreater(later[0][1], k * M.GRANULARITY)

    def test_header_layout(self):
        ogg, _, _ = build_stream([1] * 500, [400] * 500, per_page=8)
        mogg = M.make_mogg(ogg)
        version, ogg_offset, map_version, gran, count = struct.unpack_from("<5I", mogg)
        self.assertEqual((version, map_version, gran), (10, 0x10, 20000))
        self.assertEqual(ogg_offset, 20 + 8 * count)
        self.assertEqual(mogg[ogg_offset:], M.set_serial(ogg))
        self.assertEqual(M.read_mogg_header(mogg)["entries"], M.seek_map(M.analyse(ogg)))
        self.assertEqual(M.make_mogg(ogg, serial=None)[ogg_offset:], ogg)

    def test_ogg_crc_and_serial(self):
        # CRC-32/CKSUM's check value is this CRC's with its end inverted
        self.assertEqual(M.ogg_crc(b"123456789"), 0x765E7680 ^ 0xFFFFFFFF)
        ogg, _, _ = build_stream([1] * 30, [300] * 30, per_page=6)
        fixed = M.set_serial(ogg, 77)
        changed = {i for i in range(len(ogg)) if ogg[i] != fixed[i]}
        allowed = {p.offset + k for p in M.ogg_pages(ogg) for k in (*range(14, 18), *range(22, 26))}
        self.assertLessEqual(changed, allowed)  # the serial and the CRC, nothing else
        for page in M.ogg_pages(fixed):
            self.assertEqual(page.serial, 77)
            raw = bytearray(fixed[page.offset:page.body_offset + sum(page.lacing)])
            crc = struct.unpack_from("<I", raw, 22)[0]
            raw[22:26] = bytes(4)
            self.assertEqual(M.ogg_crc(bytes(raw)), crc)
        self.assertEqual(len(fixed), len(ogg))

    def test_rejects_two_streams_and_garbage(self):
        ogg, _, _ = build_stream([1] * 20, [300] * 20, per_page=5)
        other = ogg_pages([(0, 2, lacing_for(30), vorbis_ident())], serial=99)
        with self.assertRaises(ValueError):
            M.analyse(ogg + other)
        with self.assertRaises(ValueError):
            M.analyse(b"not an ogg")


# ------------------------------------------------------------------ stems and layout

class StemTest(unittest.TestCase):
    def test_find_stems_any_case_first_extension(self):
        names = ["Song.OGG", "guitar.mp3", "guitar.ogg", "Drums_1.opus", "preview.ogg",
                 "vocals_explicit.ogg", "notes.chart", "album.png", "crowd.wav"]
        self.assertEqual(A.find_stems(names), {
            "song": "Song.OGG", "guitar": "guitar.ogg", "drums_1": "Drums_1.opus", "crowd": "crowd.wav"})

    def test_lone_stem_is_the_whole_song(self):
        self.assertEqual(A.assign_buses(["guitar"]), {"song": ["guitar"]})
        self.assertEqual(A.assign_buses(["song"]), {"song": ["song"]})

    def test_lone_stem_with_charted_parts_gets_silent_pairs(self):
        buses = A.assign_buses(["song"], {"guitar": True, "bass": False, "drum": True})
        self.assertEqual(buses, {"drum": [], "guitar": [], "song": ["song"]})

    def test_full_set_in_rock_band_order(self):
        stems = ["song", "guitar", "bass", "rhythm", "keys", "vocals", "vocals_1", "vocals_2",
                 "drums", "drums_1", "drums_2", "drums_3", "drums_4", "crowd"]
        buses = A.assign_buses(stems, {"guitar": True, "bass": True})
        self.assertEqual(list(buses), ["drum", "bass", "guitar", "vocals", "keys", "song", "crowd"])
        self.assertEqual(buses["drum"], ["drums_1", "drums_2", "drums_3", "drums_4"])
        self.assertEqual(buses["vocals"], ["vocals_1", "vocals_2"])
        self.assertEqual(buses["guitar"], ["guitar", "rhythm"])  # bass has its own stem
        self.assertEqual(buses["bass"], ["bass"])

    def test_rhythm_is_the_bass_when_there_is_no_bass_stem(self):
        self.assertEqual(A.assign_buses(["song", "guitar", "rhythm"], {"bass": True})["bass"], ["rhythm"])
        no_bass_part = A.assign_buses(["song", "guitar", "rhythm"], {"bass": False})
        self.assertNotIn("bass", no_bass_part)
        self.assertEqual(no_bass_part["guitar"], ["guitar", "rhythm"])
        self.assertEqual(A.assign_buses(["song", "rhythm"], {"bass": False})["guitar"], ["rhythm"])

    def test_single_drums_and_vocals_stems(self):
        buses = A.assign_buses(["song", "drums", "vocals"])
        self.assertEqual(buses, {"drum": ["drums"], "vocals": ["vocals"], "song": ["song"]})

    def test_layout_channels(self):
        layout = A.channel_layout(["drum", "bass", "guitar", "vocals", "keys", "song", "crowd"])
        self.assertEqual(layout["tracks"], {"drum": [0, 1], "bass": [2, 3], "guitar": [4, 5],
                                            "vocals": [6, 7], "keys": [8, 9]})
        self.assertEqual(layout["crowd_channels"], [12, 13])
        self.assertEqual(layout["channels"], 14)
        self.assertEqual(layout["pans"], [-1.0, 1.0] * 7)
        self.assertEqual(layout["vols"], [0.0] * 14)
        self.assertEqual(layout["cores"], [-1, -1, -1, -1, 1, 1] + [-1] * 8)

    def test_six_channels_become_eight(self):
        layout = A.channel_layout(["guitar", "vocals", "song"])
        self.assertEqual(layout["channels"], 8)
        self.assertEqual(layout["tracks"], {"guitar": [0, 1], "vocals": [2, 3]})
        self.assertEqual(len(layout["pans"]), 8)
        self.assertEqual(len(layout["cores"]), 8)
        self.assertEqual(A.channel_layout(["guitar", "song"])["channels"], 4)


# ------------------------------------------------------------------ resampling

class ResampleTest(unittest.TestCase):
    def _sine_error_db(self, rate_in, freq):
        t = np.arange(rate_in * 2) / rate_in
        x = (0.5 * np.sin(2 * np.pi * freq * t)).astype(np.float32)
        y = A.resample(x, rate_in)[:, 0]
        self.assertEqual(len(y), -(-len(x) * 44100 // rate_in))
        n = np.arange(len(y)) / 44100
        ref = 0.5 * np.sin(2 * np.pi * freq * n)
        mid = slice(300, len(y) - 300)
        err = np.sqrt(np.mean((y[mid] - ref[mid]) ** 2))
        return 20 * math.log10(err / (0.5 / math.sqrt(2)))

    def test_sines_come_through(self):
        for rate in (48000, 22050, 32000, 96000, 11025, 8000):
            for freq in (440.0, 3000.0):
                with self.subTest(rate=rate, freq=freq):
                    self.assertLess(self._sine_error_db(rate, freq), -70.0)

    def test_above_the_new_nyquist_is_removed(self):
        t = np.arange(48000) / 48000
        x = np.sin(2 * np.pi * 23500 * t).astype(np.float32)  # above 22050
        y = A.resample(x, 48000)[1000:-1000, 0]
        self.assertLess(float(np.sqrt(np.mean(y ** 2))), 0.01)

    def test_dc_and_identity(self):
        y = A.resample(np.full(10000, 0.25, np.float32), 48000)[200:-200, 0]
        self.assertTrue(np.allclose(y, 0.25, atol=1e-4))
        x = np.random.default_rng(1).standard_normal((1000, 2)).astype(np.float32)
        self.assertTrue(np.array_equal(A.resample(x, 44100), x))

    def test_streaming_matches_whole(self):
        x = np.random.default_rng(2).standard_normal((50000, 2)).astype(np.float32)
        whole = A.resample(x, 48000)
        r = A.Resampler(48000, 44100, 2)
        parts = []
        for i in range(0, len(x), 3001):
            r.feed(x[i:i + 3001], last=i + 3001 >= len(x))
            parts.append(r.take())
        self.assertTrue(np.array_equal(np.concatenate(parts), whole))


# ------------------------------------------------------------------ encoding (needs soundfile)

def write_wav(path: Path, data: np.ndarray, rate: int):
    data = np.asarray(data, np.float32)
    if data.ndim == 1:
        data = data[:, None]
    pcm = (np.clip(data, -1, 1) * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(data.shape[1])
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())


@unittest.skipUnless(HAVE_SOUNDFILE, "soundfile isn't installed (Content Import's runtime has it)")
class EncodeTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def _read(self, song):
        import soundfile as sf
        data, rate = sf.read(io.BytesIO(song.ogg), dtype="float32", always_2d=True)
        self.assertEqual(rate, 44100)
        return data

    def test_layout_shift_and_mono(self):
        t = np.arange(48000) / 48000
        write_wav(self.dir / "song.wav", np.stack([np.sin(2 * np.pi * 220 * t)] * 2, 1) * 0.3, 48000)
        write_wav(self.dir / "guitar.wav", np.sin(2 * np.pi * 330 * t) * 0.3, 48000)  # mono
        sources = {"song": self.dir / "song.wav", "guitar": self.dir / "guitar.wav"}
        song = A.convert(sources, audio_shift_ms=500, parts={"guitar": True, "drum": True})
        self.assertEqual(song.layout["tracks"], {"drum": [0, 1], "guitar": [2, 3]})
        self.assertEqual(song.layout["channels"], 8)  # 6 made 8
        data = self._read(song)
        self.assertEqual(data.shape[1], 8)
        self.assertEqual(len(data), 44100 + 22050)
        self.assertLess(float(np.abs(data[:22000]).max()), 0.01)  # the half second of silence
        self.assertLess(float(np.abs(data[:, 0:2]).max()), 0.01)  # silent drums
        self.assertGreater(float(np.abs(data[30000:, 2]).max()), 0.2)  # guitar, both sides
        self.assertGreater(float(np.abs(data[30000:, 3]).max()), 0.2)
        self.assertGreater(float(np.abs(data[30000:, 4]).max()), 0.2)  # song
        self.assertLess(float(np.abs(data[:, 6:8]).max()), 0.01)  # the padding pair

    def test_negative_shift_cuts_and_min_length_pads(self):
        x = np.zeros(44100, np.float32)
        x[22050:] = 0.5
        write_wav(self.dir / "song.wav", x, 44100)
        song = A.convert({"song": self.dir / "song.wav"}, audio_shift_ms=-250, min_seconds=2.0)
        data = self._read(song)
        self.assertEqual(len(data), 88200)
        # the step from silence was at 0.5 s; cut by 0.25 s it is at 0.25 s
        level = np.abs(data[:, 0])
        self.assertLess(float(level[5000:10000].max()), 0.05)
        self.assertGreater(float(level[13000:20000].mean()), 0.3)

    def test_mixing_that_would_clip_is_scaled(self):
        t = np.arange(44100) / 44100
        loud = np.sin(2 * np.pi * 100 * t) * 0.9
        for n in (1, 2, 3):
            write_wav(self.dir / f"drums_{n}.wav", loud, 44100)
        write_wav(self.dir / "song.wav", loud * 0.5, 44100)
        sources = {f"drums_{n}": self.dir / f"drums_{n}.wav" for n in (1, 2, 3)}
        sources["song"] = self.dir / "song.wav"
        song = A.convert(sources)
        self.assertLess(song.gain, 0.4)
        self.assertGreater(song.gain, 0.3)
        data = self._read(song)
        self.assertLess(float(np.abs(data).max()), 1.02)

    def test_libsndfile_pages_check_with_our_crc(self):
        write_wav(self.dir / "song.wav", np.zeros(44100, np.float32), 44100)
        ogg = A.convert({"song": self.dir / "song.wav"}).ogg
        for page in M.ogg_pages(ogg):
            raw = bytearray(ogg[page.offset:page.body_offset + sum(page.lacing)])
            crc = struct.unpack_from("<I", raw, 22)[0]
            raw[22:26] = bytes(4)
            self.assertEqual(M.ogg_crc(bytes(raw)), crc)

    def test_seek_map_points_decode_where_they_say(self):
        """Decoding from an entry's page gives the full stream's samples from its sample on."""
        import soundfile as sf
        rng = np.random.default_rng(3)
        x = (rng.standard_normal((44100 * 12, 2)) * 0.1).astype(np.float32)
        write_wav(self.dir / "song.wav", x, 44100)
        song = A.convert({"song": self.dir / "song.wav"})
        full, _ = sf.read(io.BytesIO(song.ogg), dtype="float32", always_2d=True)
        st = M.analyse(song.ogg)
        entries = [e for e in M.seek_map(st) if e[0] > 0]
        self.assertTrue(entries)
        header_end = next(p.offset for i, p in enumerate(st.pages) if p.granule > 0)
        for offset, sample in sorted(set(entries))[:4]:
            page = next(i for i, p in enumerate(st.pages) if p.offset >= offset)
            ogg = song.ogg[:header_end] + song.ogg[st.pages[page].offset:]
            part, _ = sf.read(io.BytesIO(ogg), dtype="float32", always_2d=True)
            n = 2048
            err = np.abs(part[:n] - full[sample:sample + n]).max()
            self.assertLess(float(err), 1e-4, f"entry ({offset}, {sample})")


if __name__ == "__main__":
    unittest.main()
