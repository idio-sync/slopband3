"""A .mogg from an Ogg Vorbis stream: Rock Band's header (version 10, unencrypted) and seek map.

Layout, all little-endian u32 (as band3's src/Video/mogg.cpp and the game read it):

    version          10 (the Ogg as it is; later versions are encrypted)
    ogg_offset       where the Ogg starts: 20 + 8 * count
    map_version      0x10
    granularity      20000 samples between map entries
    count            entries
    count x (byte_offset, sample)

Entry k answers "where to start decoding to reach sample k * granularity": a byte offset into
the Ogg (from its first byte, not the file's) and the first sample the decoder puts out when it
starts reading there. The offsets are multiples of 32 KB, as in Harmonix's own moggs (the reader
syncs to the first page at or after the offset); the sample is the end of the first packet that
starts on that page, since a Vorbis decoder's first packet after a seek yields no samples. This
was checked against a Harmonix mogg: an entry at 32768 whose next page follows a page ending at
sample 74880 says 75392, 512 samples on, one packet of two 1024-sample blocks.
"""
from __future__ import annotations

from bisect import bisect_left
from dataclasses import dataclass
import struct
import zlib

MOGG_VERSION = 10
MAP_VERSION = 0x10
GRANULARITY = 20000
SEEK_ALIGN = 32768
STREAM_SERIAL = 0x62336368  # "hc3b": any fixed number does


@dataclass
class OggPage:
    offset: int
    granule: int
    continued: bool
    serial: int
    packets_ending: int  # lacing values < 255: packets that end on this page
    lacing: bytes
    body_offset: int


def ogg_pages(ogg: bytes) -> list[OggPage]:
    """Every page of an Ogg stream; raises ValueError for anything that isn't a whole page."""
    pages: list[OggPage] = []
    at = 0
    while at < len(ogg):
        if at + 27 > len(ogg) or ogg[at:at + 4] != b"OggS" or ogg[at + 4] != 0:
            raise ValueError(f"not an Ogg page at byte {at}")
        flags = ogg[at + 5]
        granule, serial = struct.unpack_from("<qI", ogg, at + 6)
        nseg = ogg[at + 26]
        lacing = ogg[at + 27:at + 27 + nseg]
        body = at + 27 + nseg
        end = body + sum(lacing)
        if len(lacing) != nseg or end > len(ogg):
            raise ValueError(f"Ogg page at byte {at} is cut short")
        pages.append(OggPage(at, granule, bool(flags & 1), serial,
                             sum(1 for v in lacing if v < 255), bytes(lacing), body))
        at = end
    return pages


def _packets(ogg: bytes, pages: list[OggPage]):
    """(packet bytes, index of the page it starts on) for every packet, in order."""
    current = bytearray()
    start_page = None
    for index, page in enumerate(pages):
        pos = page.body_offset
        for value in page.lacing:
            if start_page is None:
                start_page = index
            current += ogg[pos:pos + value]
            pos += value
            if value < 255:
                yield bytes(current), start_page
                current = bytearray()
                start_page = None


def _bit(data: bytes, index: int) -> int:
    return (data[index >> 3] >> (index & 7)) & 1


def _bits(data: bytes, start: int, count: int) -> int:
    value = 0
    for i in range(count):
        value |= _bit(data, start + i) << i
    return value


def vorbis_mode_blockflags(setup: bytes) -> list[int]:
    """The block flag of each mode in a Vorbis setup header, read from its end.

    The modes are the header's last fields (each: block flag 1 bit, window type 16 and transform
    type 16, both zero, mapping 8), after a 6-bit count and before the framing bit, so they can
    be found without decoding the codebooks before them.
    """
    if len(setup) < 8 or setup[0] != 5 or setup[1:7] != b"vorbis":
        raise ValueError("not a Vorbis setup header")
    framing = None
    for i in range(len(setup) * 8 - 1, 7 * 8 - 1, -1):
        if _bit(setup, i):
            framing = i
            break
    if framing is None:
        raise ValueError("Vorbis setup header has no framing bit")
    most = 0
    while framing - 41 * (most + 1) - 6 >= 7 * 8:
        start = framing - 41 * (most + 1)
        if _bits(setup, start + 1, 32) != 0:
            break
        most += 1
    for count in range(min(most, 64), 0, -1):
        first = framing - 41 * count
        if _bits(setup, first - 6, 6) == count - 1:
            return [_bit(setup, first + 41 * j) for j in range(count)]
    raise ValueError("could not read the Vorbis modes")


@dataclass
class VorbisStream:
    channels: int
    rate: int
    pages: list[OggPage]
    # per page: the sample at which decoding from that page starts giving samples
    # (None for header pages and pages where no packet starts)
    start_sample: list[int | None]
    total_samples: int


def analyse(ogg: bytes) -> VorbisStream:
    """Check an Ogg is one Vorbis stream and work out each page's seek sample."""
    pages = ogg_pages(ogg)
    if not pages:
        raise ValueError("empty Ogg stream")
    serials = {p.serial for p in pages}
    if len(serials) != 1:
        raise ValueError(f"Ogg has {len(serials)} logical streams; the game reads one")
    packets = list(_packets(ogg, pages))
    if len(packets) < 3:
        raise ValueError("Ogg has no Vorbis headers")
    ident, _, setup = packets[0][0], packets[1][0], packets[2][0]
    if len(ident) < 30 or ident[0] != 1 or ident[1:7] != b"vorbis":
        raise ValueError("not a Vorbis stream")
    channels = ident[11]
    rate = struct.unpack_from("<I", ident, 12)[0]
    bs0, bs1 = 1 << (ident[28] & 15), 1 << (ident[28] >> 4)
    flags = vorbis_mode_blockflags(setup)
    mode_bits = (len(flags) - 1).bit_length()

    # each audio packet's end sample (Vorbis: previous block/4 + this block/4; the first none)
    ends: list[tuple[int, int]] = []  # (start page, end sample)
    sample = 0
    previous = None
    for data, page in packets[3:]:
        if not data or data[0] & 1:
            continue  # empty or not an audio packet
        mode = _bits(data, 1, mode_bits) if mode_bits else 0
        if mode >= len(flags):
            raise ValueError("Vorbis packet names a mode the setup doesn't have")
        size = bs1 if flags[mode] else bs0
        if previous is not None:
            sample += previous // 4 + size // 4
        previous = size
        ends.append((page, sample))

    # the stream may start later than zero (a first page's granule below its packets' sum)
    first_audio_page = next((i for i, p in enumerate(pages) if p.granule > 0), None)
    shift = 0
    if first_audio_page is not None:
        last_end = None
        # the packets that end on that page: the last one's end is its granule
        ended = 0
        for i in range(first_audio_page + 1):
            ended += pages[i].packets_ending
        # packets 0-2 are headers
        index = ended - 1 - 3
        if 0 <= index < len(ends):
            last_end = ends[index][1]
        if last_end is not None:
            shift = pages[first_audio_page].granule - last_end

    start_sample: list[int | None] = [None] * len(pages)
    for page, end in ends:
        if start_sample[page] is None:
            start_sample[page] = end + shift
    total = pages[-1].granule if pages[-1].granule >= 0 else (ends[-1][1] + shift if ends else 0)
    return VorbisStream(channels, rate, pages, start_sample, max(0, total))


def seek_map(stream: VorbisStream, granularity: int = GRANULARITY,
             align: int = SEEK_ALIGN) -> list[tuple[int, int]]:
    """The map's entries for a stream: one per `granularity` samples, covering it all."""
    offsets = [p.offset for p in stream.pages]
    points: list[tuple[int, int]] = [(0, 0)]
    pos = align
    while True:
        index = bisect_left(offsets, pos)
        # the first page at or after pos at which a packet starts
        while index < len(offsets) and stream.start_sample[index] is None:
            index += 1
        if index >= len(offsets):
            break
        sample = stream.start_sample[index]
        if sample is not None and sample >= points[-1][1]:
            points.append((pos, sample))
        pos += align
    count = stream.total_samples // granularity + 1
    entries = []
    at = 0
    for k in range(count):
        target = k * granularity
        while at + 1 < len(points) and points[at + 1][1] <= target:
            at += 1
        entries.append(points[at])
    return entries


_REVERSED_BITS = bytes(int(f"{i:08b}"[::-1], 2) for i in range(256))


def ogg_crc(page: bytes) -> int:
    """An Ogg page's CRC (polynomial 0x04C11DB7, MSB first, no inversions), with its CRC
    field as given (zero it first). zlib's CRC-32 is the same polynomial bit-reflected with
    inverted ends, so it runs on the bit-reversed bytes and its result is turned around."""
    raw = zlib.crc32(page.translate(_REVERSED_BITS), 0xFFFFFFFF) ^ 0xFFFFFFFF
    return int(f"{raw:032b}"[::-1], 2)


def set_serial(ogg: bytes, serial: int = STREAM_SERIAL) -> bytes:
    """The stream with every page's serial number set (and its CRC made again).

    libsndfile picks a random serial, so the same song would make a different package each
    time; a fixed one keeps a rebuild's package byte for byte the same."""
    out = bytearray(ogg)
    for page in ogg_pages(ogg):
        end = page.body_offset + sum(page.lacing)
        struct.pack_into("<I", out, page.offset + 14, serial)
        struct.pack_into("<I", out, page.offset + 22, 0)
        struct.pack_into("<I", out, page.offset + 22, ogg_crc(bytes(out[page.offset:end])))
    return bytes(out)


def make_mogg(ogg: bytes, granularity: int = GRANULARITY, serial: int | None = STREAM_SERIAL) -> bytes:
    """A version 10 mogg: the header, its seek map, then the Ogg (its serial set, unless None)."""
    if serial is not None:
        ogg = set_serial(ogg, serial)
    stream = analyse(ogg)
    entries = seek_map(stream, granularity)
    header = bytearray(struct.pack("<5I", MOGG_VERSION, 20 + 8 * len(entries), MAP_VERSION,
                                   granularity, len(entries)))
    for offset, sample in entries:
        header += struct.pack("<II", offset, sample)
    return bytes(header) + ogg


def read_mogg_header(mogg: bytes) -> dict:
    """The header's fields (for tests and checks)."""
    version, ogg_offset, map_version, granularity, count = struct.unpack_from("<5I", mogg)
    entries = [struct.unpack_from("<II", mogg, 20 + 8 * i) for i in range(count)]
    return {"version": version, "ogg_offset": ogg_offset, "map_version": map_version,
            "granularity": granularity, "entries": entries}
