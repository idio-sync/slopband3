"""Decode a bank's XMA SynthSamples to PCM WAV files (ffmpeg's xma2 decoder).

usage: xmadecode.py <bank .milo_xbox> <out dir> [--ffmpeg PATH] [--names a,b]
Each sample's XMA packets go in a RIFF/WAVE with an XMA2WAVEFORMATEX header (mono, the
sample's rate and length), then ffmpeg writes <out dir>/<name>.wav (16-bit PCM).
Prints name, rate, samples, and the decoded length.
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sampleinfo  # noqa: E402
import samplecmp  # noqa: E402


def xma2_riff(data, rate, samples, channels=1):
    ext = struct.pack("<HIIIIIIIBBH",
                      1,                                    # NumStreams
                      4 if channels == 1 else 3,            # ChannelMask: front centre / FL+FR
                      samples,                              # SamplesEncoded
                      len(data),                            # BytesPerBlock
                      0, samples,                           # PlayBegin, PlayLength
                      0, 0, 0,                              # LoopBegin, LoopLength, LoopCount
                      4,                                    # EncoderVersion
                      1)                                    # BlockCount
    fmt = struct.pack("<HHIIHHH", 0x166, channels, rate, rate * 2 * channels, 2048, 16, len(ext)) + ext
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


def decode(ffmpeg, data, rate, samples, out_wav):
    with tempfile.NamedTemporaryFile(suffix=".xma", delete=False) as f:
        f.write(xma2_riff(data, rate, samples))
        tmp = f.name
    try:
        p = subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", tmp,
                            "-c:a", "pcm_s16le", out_wav], capture_output=True, text=True)
        return p.returncode == 0, p.stderr.strip()
    finally:
        os.remove(tmp)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bank")
    ap.add_argument("out")
    ap.add_argument("--ffmpeg", default=r"C:\ffmpeg\bin\ffmpeg.exe")
    ap.add_argument("--names")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    want = set(a.names.split(",")) if a.names else None
    for nm, (t, blob) in sorted(samplecmp.objects(a.bank).items()):
        if t != "SynthSample" or (want and nm not in want):
            continue
        sd = sampleinfo.find_sample_data(blob)
        out = os.path.join(a.out, nm.replace(".wav", "") + ".wav")
        if sd and sd[1] in (0, 1):   # kPCM (little-endian), kBigEndPCM
            _, fmt, n, rate, _, data = sd
            pcm = data if fmt == 0 else bytes(
                b for i in range(0, len(data) - 1, 2) for b in (data[i + 1], data[i]))
            with wave.open(out, "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(rate)
                w.writeframes(pcm)
            print(f"{nm:36s} {rate:5d} Hz {n / rate:6.3f}s (PCM)")
            continue
        if not sd or sd[1] != 3:
            print(f"{nm}: not XMA or PCM ({sd[1] if sd else 'none'})")
            continue
        _, _, n, rate, _, data = sd
        ok, err = decode(a.ffmpeg, data, rate, n, out)
        if not ok:
            print(f"{nm}: FAILED {err[:200]}")
            continue
        with wave.open(out) as w:
            got = w.getnframes() / w.getframerate()
        print(f"{nm:36s} {rate:5d} Hz {n / rate:6.3f}s -> {got:6.3f}s")


if __name__ == "__main__":
    main()
