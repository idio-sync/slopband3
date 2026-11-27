"""SynthSample audio headers in a bank: format, rate, samples, duration; optionally dump PCM as WAV.

usage: sampleinfo.py <bank .milo_xbox> [--names a,b,...] [--wav DIR]
SampleData: rev, format (0 = big-endian PCM, 1 = little-endian PCM?, 2 = VAG ADPCM?, 3 = XMA),
num samples, sample rate, size bytes, [has data byte at rev >= 11], data.
"""
import argparse
import os
import struct
import sys
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import samplecmp  # noqa: E402

RATES = {8000, 11025, 12000, 16000, 22050, 24000, 28000, 32000, 44100, 48000}


def find_sample_data(blob):
    for k in range(0, len(blob) - 24):
        rev, fmt, n, rate, size = struct.unpack_from(">IIIII", blob, k)
        if rev < 20 and fmt < 8 and rate in RATES and 0 < size <= len(blob) - k - 20 and 0 < n < 10_000_000:
            off = k + 20 + (1 if rev >= 11 else 0)
            if off + size <= len(blob):
                return rev, fmt, n, rate, size, blob[off:off + size]
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bank")
    ap.add_argument("--names")
    ap.add_argument("--wav")
    a = ap.parse_args()
    objs = samplecmp.objects(a.bank)
    want = set(a.names.split(",")) if a.names else None
    for nm, (t, blob) in sorted(objs.items()):
        if t != "SynthSample" or (want and nm not in want):
            continue
        sd = find_sample_data(blob)
        if not sd:
            print(f"{nm:36s} (no sample data found)")
            continue
        rev, fmt, n, rate, size, data = sd
        print(f"{nm:36s} rev {rev:2d} fmt {fmt} rate {rate:5d} samples {n:7d} "
              f"{n / rate:6.3f}s bytes {size}")
        if a.wav and fmt in (0, 1) and size == 2 * n:
            os.makedirs(a.wav, exist_ok=True)
            pcm = data if fmt == 1 else b"".join(
                data[i + 1:i + 2] + data[i:i + 1] for i in range(0, len(data) - 1, 2))
            with wave.open(os.path.join(a.wav, nm.replace(".wav", "") + ".wav"), "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(rate)
                w.writeframes(pcm)


if __name__ == "__main__":
    main()
