"""fake_groovy: a stand-in MiSTer running the Groovy_MiSTer core, for band3's CRT output.

band3's crt_output streams its picture and sound to a MiSTer (src/Groovy/groovy_sender.h)
over Groovy_MiSTer's UDP protocol as the user's MiSTer_GroovyRelay speaks it. This answers
that protocol on this PC, so the stream is tested without a MiSTer:

  python tools/fake_groovy.py --port 32100 --dump out/fake_groovy --seconds 60

and band3 started with --crt_output=true --crt_mister_address=127.0.0.1.

It answers INIT, GET_STATUS and every blit with the core's 13-byte ACK, from a raster it
runs on its own clock at the modeline's field rate (59.94 for 480i): the field it's on
(fpga_frame), the line (fpga_vcount, over 525 a field as the core counts it interlaced),
the field bit (F1), and the audio bit while INIT asked for sound. Unlike the relay's Go
fake (cmd/fake-mister), which ACKs only INIT, the ACKs are what band3's field clock locks
to, so a run shows whether it does: each blit's payload is reassembled and timed against
the raster, and every --verify-every'th decoded (raw, or LZ4 by a block decoder of its own;
pure Python can't decode 60 a second) to check it.

A locked sender lands blit N at the same point of the raster each time: its phase, where
in the raster (in fields) its payload finished less N, stays put. band3 locks it to a field's
start, as the relay does (a whole field before the core shows it), so where it falls
between fields isn't what counts but how it moves:

  gaps:    blits more than 1.5 fields after the one before (the CRT showed a field again)
  bunched: blits less than half a field after the one before
  late:    blits whose phase is more than half a field past the session's (the median of
           its 60 blits after the first 60)
  jitter:  the phase's spread, 1st to 99th percentile, in ms

It doesn't scan anything out, but the core scans frame N on field N & 1, so:

  wrong_field: blits whose field bit isn't their frame's. Raw only shows such a field late
               on the real core; LZ4 shows it on the wrong lines, as a 30 Hz shimmer

It prints a line every 5 s and a JSON summary at the end (--seconds, or Ctrl+C):
`{"fields": ..., "gaps": ..., "bunched": ..., "late": ..., "jitter_ms": ..., ...}`.
--dump DIR writes every --dump-every'th pair of fields woven into a 720x480 PNG
(field-NNNNN.png), and the last pair at the end (last.png). --no-audio-bit never asks
for sound (ACK bit 6 clear), as a core with its audio buffer full would.

Standard library only.
"""

import argparse
import json
import os
import socket
import struct
import sys
import time
import zlib

CMD_CLOSE, CMD_INIT, CMD_SWITCHRES, CMD_AUDIO, CMD_GET_STATUS = 1, 2, 3, 4, 5
CMD_BLIT_FIELD_VSYNC, CMD_GET_VERSION = 7, 8
MAX_DATAGRAM = 1472


def lz4_block_decode(src, size):
    """An LZ4 block (not frame) decoded to `size` bytes; ValueError if it's broken."""
    out = bytearray()
    i, n = 0, len(src)
    while i < n:
        token = src[i]
        i += 1
        lit = token >> 4
        if lit == 15:
            while True:
                b = src[i]
                i += 1
                lit += b
                if b != 255:
                    break
        out += src[i:i + lit]
        i += lit
        if i >= n:
            break  # the last sequence is literals only
        offset = src[i] | src[i + 1] << 8
        i += 2
        if offset == 0 or offset > len(out):
            raise ValueError("bad match offset")
        match = (token & 15) + 4
        if token & 15 == 15:
            while True:
                b = src[i]
                i += 1
                match += b
                if b != 255:
                    break
        start = len(out) - offset
        if offset >= match:
            out += out[start:start + match]
        else:
            for k in range(match):
                out.append(out[start + k])
    if len(out) != size:
        raise ValueError("decoded %d bytes, wanted %d" % (len(out), size))
    return bytes(out)


def write_png(path, width, height, rgb_rows):
    """`rgb_rows`: height rows of width*3 bytes (R G B)."""
    raw = b"".join(b"\x00" + row for row in rgb_rows)

    def chunk(kind, data):
        c = struct.pack(">I", len(data)) + kind + data
        return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


class Raster:
    """The core's raster: fields at the modeline's rate from when INIT came."""

    def __init__(self, field_rate=60000 / 1001):
        self.period = 1.0 / field_rate
        self.start = time.perf_counter()
        self.v_total = 525

    def set_rate(self, rate):
        self.period = 1.0 / rate
        self.start = time.perf_counter()

    def at(self, t=None):
        """(field, vcount over v_total) at time t."""
        t = time.perf_counter() if t is None else t
        f = (t - self.start) / self.period
        field = int(f)
        return field, int((f - field) * self.v_total)


class Fake:
    def __init__(self, args):
        self.args = args
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 * 1024 * 1024)
        self.sock.bind((args.address, args.port))
        self.raster = Raster()
        self.peer = None
        self.lz4 = False
        self.audio = False
        self.h_active, self.v_lines = 720, 240
        self.blit = None  # (frame, field, vsync, size, lz4, bytearray)
        self.last_echo = 0
        self.last_done = None  # when the last blit's payload finished
        self.phases = []  # each blit's phase (fields), this session
        self.reference = None  # the session's phase, once known
        self.stats = dict(fields=0, gaps=0, bunched=0, late=0, wrong_field=0, jitter_ms=0.0,
                          bad=0, verified=0, audio_bytes=0, inits=0, closes=0, bytes=0)
        self.sent = [None, None]  # the last field of each parity decoded, BGR
        self.packed = [None, None]  # and as it came
        self.next_report = time.monotonic() + 5

    def ack(self, frame_echo=0, vcount_echo=0):
        field, vcount = self.raster.at()
        status = 0x01 | 0x04  # vram ready, synced
        if field & 1:
            status |= 0x20
        if self.audio and not self.args.no_audio_bit:
            status |= 0x40
        pkt = struct.pack("<IHIHB", frame_echo, vcount_echo, field, vcount, status)
        self.sock.sendto(pkt, self.peer)

    def field_done(self, frame, field_bit, vsync, packed, compressed):
        # the ACK at once, as the core sends it, before any decoding here
        self.ack(frame, vsync)
        now = time.perf_counter()
        self.stats["fields"] += 1
        if (field_bit ^ frame) & 1:
            self.stats["wrong_field"] += 1
        if self.last_done is not None:
            gap = (now - self.last_done) / self.raster.period
            if gap > 1.5:
                self.stats["gaps"] += 1
            elif gap < 0.5:
                self.stats["bunched"] += 1
        self.last_done = now
        phase = (now - self.raster.start) / self.raster.period - frame
        self.phases.append(phase)
        if self.reference is None and len(self.phases) == 120:
            self.reference = sorted(self.phases[60:])[30]
        elif self.reference is not None and phase > self.reference + 0.5:
            self.stats["late"] += 1
        self.last_echo = frame
        self.packed[field_bit & 1] = (packed, compressed)
        n = self.stats["fields"]
        # decoded only now and then: pure Python can't keep up with 60 a second
        if n % self.args.verify_every == 0:
            self.decode(field_bit & 1)
        if self.args.dump and n % self.args.dump_every == 0:
            self.decode(0)
            self.decode(1)
            self.dump(os.path.join(self.args.dump, "field-%05d.png" % n))

    def decode(self, parity):
        if self.packed[parity] is None:
            return
        packed, compressed = self.packed[parity]
        raw_size = self.h_active * self.v_lines * 3
        try:
            self.sent[parity] = lz4_block_decode(packed, raw_size) if compressed else packed
            self.stats["verified"] += 1
        except (ValueError, IndexError) as e:
            self.stats["bad"] += 1
            print("field: %s" % e, flush=True)

    def dump(self, path):
        if self.sent[0] is None or self.sent[1] is None:
            return
        row = self.h_active * 3
        rows = []
        for y in range(self.v_lines * 2):
            src = self.sent[y & 1][(y // 2) * row:(y // 2 + 1) * row]
            # B G R to R G B
            rgb = bytearray(row)
            rgb[0::3], rgb[1::3], rgb[2::3] = src[2::3], src[1::3], src[0::3]
            rows.append(bytes(rgb))
        write_png(path, self.h_active, self.v_lines * 2, rows)

    def payload(self, data):
        frame, field, vsync, size, compressed, buf = self.blit
        buf += data
        if len(buf) < size:
            return
        self.blit = None
        self.field_done(frame, field, vsync, bytes(buf[:size]), compressed)

    def datagram(self, data, peer):
        self.stats["bytes"] += len(data)
        if self.blit is not None:
            self.payload(data)
            return
        if self.audio_left > 0:
            self.audio_left -= len(data)
            self.stats["audio_bytes"] += len(data)
            return
        cmd = data[0]
        if cmd == CMD_INIT and len(data) == 5:
            self.peer = peer
            self.lz4 = data[1] != 0
            self.audio = data[2] != 0 and data[3] != 0
            self.stats["inits"] += 1
            self.raster = Raster()
            # a new session counts its fields from 1 again
            self.last_done = self.reference = None
            self.phases = []
            self.blit = None
            print("INIT lz4=%d sound_rate=%d channels=%d rgb=%d from %s:%d"
                  % (data[1], data[2], data[3], data[4], peer[0], peer[1]), flush=True)
            self.ack()
        elif cmd == CMD_SWITCHRES and len(data) == 26:
            pclock = struct.unpack("<d", data[1:9])[0]
            t = struct.unpack("<8H", data[9:25])
            interlace = data[25]
            self.h_active = t[0]
            self.v_lines = t[4] // 2 if interlace else t[4]
            rate = pclock * 1e6 / (t[3] * t[7]) * (2 if interlace else 1)
            self.raster.set_rate(rate)
            self.raster.v_total = t[7]
            print("SWITCHRES %.3f MHz %dx%d%s, %.3f fields/s"
                  % (pclock, t[0], t[4], "i" if interlace else "p", rate), flush=True)
        elif cmd == CMD_GET_STATUS:
            self.peer = peer
            self.ack()
        elif cmd == CMD_GET_VERSION:
            self.sock.sendto(b"\x01", peer)
        elif cmd == CMD_CLOSE:
            self.stats["closes"] += 1
            print("CLOSE", flush=True)
        elif cmd == CMD_AUDIO and len(data) == 3:
            self.audio_left = struct.unpack("<H", data[1:3])[0]
        elif cmd == CMD_BLIT_FIELD_VSYNC and len(data) in (8, 9, 12, 13):
            frame, field, vsync = struct.unpack("<IBH", data[1:8])
            if len(data) >= 12:
                size = struct.unpack("<I", data[8:12])[0]
                self.blit = (frame, field, vsync, size, True, bytearray())
            elif len(data) == 9:
                # a duplicate: the field as it was
                old = self.packed[field & 1] or (b"", False)
                self.field_done(frame, field, vsync, old[0], old[1])
            else:
                self.blit = (frame, field, vsync, self.h_active * self.v_lines * 3, False,
                             bytearray())
        else:
            print("unknown datagram: %d bytes, first %d" % (len(data), cmd), flush=True)

    def jitter(self):
        """The phase's 1st to 99th percentile since the session settled, in ms (at each
        report: sorting every blit's would hold up the ACKs)."""
        if len(self.phases) >= 120:
            settled = sorted(self.phases[60:])
            lo = settled[len(settled) // 100]
            hi = settled[len(settled) * 99 // 100]
            self.stats["jitter_ms"] = round((hi - lo) * self.raster.period * 1000, 3)

    def run(self):
        self.audio_left = 0
        end = time.monotonic() + self.args.seconds if self.args.seconds else None
        self.sock.settimeout(0.05)
        try:
            while end is None or time.monotonic() < end:
                try:
                    data, peer = self.sock.recvfrom(65536)
                    self.datagram(data, peer)
                except socket.timeout:
                    pass
                if time.monotonic() >= self.next_report:
                    self.next_report += 5
                    self.jitter()
                    print("fields %(fields)d gaps %(gaps)d bunched %(bunched)d late %(late)d "
                          "wrong_field %(wrong_field)d "
                          "jitter %(jitter_ms).3f ms bad %(bad)d audio %(audio_bytes)d B"
                          % self.stats, flush=True)
        except KeyboardInterrupt:
            pass
        self.jitter()
        if self.args.dump:
            self.dump(os.path.join(self.args.dump, "last.png"))
        self.sock.close()
        print(json.dumps(self.stats), flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--address", default="127.0.0.1")
    p.add_argument("--port", type=int, default=32100)
    p.add_argument("--seconds", type=float, default=0, help="stop after this long (0: Ctrl+C)")
    p.add_argument("--dump", help="folder for woven field pairs as PNG")
    p.add_argument("--dump-every", type=int, default=600)
    p.add_argument("--verify-every", type=int, default=60,
                   help="decode every this many'th field to check it")
    p.add_argument("--no-audio-bit", action="store_true")
    args = p.parse_args()
    if args.dump:
        os.makedirs(args.dump, exist_ok=True)
    Fake(args).run()


if __name__ == "__main__":
    sys.exit(main())
