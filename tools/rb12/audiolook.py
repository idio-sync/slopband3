"""Measure WAV files and draw their spectrograms, to compare sounds without hearing them.

usage: audiolook.py <out png> <label=wav> [<label=wav> ...]
Prints per file: length, peak and RMS (dBFS), spectral centroid (brightness) and flatness
(near 1 = noise-like, near 0 = tonal), clipped samples. The PNG stacks one spectrogram per
file (0-16 kHz, log magnitude), each with its waveform under it, on a shared time axis.
"""
import sys
import wave

import numpy as np
from PIL import Image, ImageDraw


def load(path):
    with wave.open(path) as w:
        rate, n, ch = w.getframerate(), w.getnframes(), w.getnchannels()
        x = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float32) / 32768.0
    if ch > 1:
        x = x.reshape(-1, ch).mean(axis=1)
    return rate, x


def stats(rate, x):
    peak = float(np.max(np.abs(x))) if len(x) else 0.0
    rms = float(np.sqrt(np.mean(x ** 2))) if len(x) else 0.0
    spec = np.abs(np.fft.rfft(x * np.hanning(len(x)))) + 1e-12
    freqs = np.fft.rfftfreq(len(x), 1 / rate)
    centroid = float(np.sum(freqs * spec) / np.sum(spec))
    flat = float(np.exp(np.mean(np.log(spec))) / np.mean(spec))
    clipped = int(np.sum(np.abs(x) >= 0.999))
    db = lambda v: 20 * np.log10(max(v, 1e-9))  # noqa: E731
    return len(x) / rate, db(peak), db(rms), centroid, flat, clipped


def spectrogram(rate, x, width, height=160, fmax=16000.0, secs=None):
    n, hop = 1024, 256
    if len(x) < n:
        x = np.pad(x, (0, n - len(x)))
    frames = 1 + (len(x) - n) // hop
    win = np.hanning(n)
    s = np.array([np.abs(np.fft.rfft(x[i * hop:i * hop + n] * win)) for i in range(frames)]).T
    s = 20 * np.log10(s + 1e-6)
    freqs = np.fft.rfftfreq(n, 1 / rate)
    s = s[freqs <= fmax]
    s = np.clip((s + 80) / 80, 0, 1)
    img = Image.fromarray((s[::-1] * 255).astype(np.uint8)).resize(
        (max(1, int(width * (len(x) / rate) / secs)), height))
    return img


def main():
    out = sys.argv[1]
    items = [a.split("=", 1) for a in sys.argv[2:]]
    loaded = [(label, *load(path)) for label, path in items]
    secs = max(len(x) / r for _, r, x in loaded)
    W, H, WAVE_H = 900, 160, 50
    sheet = Image.new("RGB", (W + 160, len(loaded) * (H + WAVE_H + 10)), "white")
    d = ImageDraw.Draw(sheet)
    for i, (label, rate, x) in enumerate(loaded):
        length, peak, rms, cen, flat, clip = stats(rate, x)
        print(f"{label:28s} {length:6.3f}s  peak {peak:6.1f} dB  rms {rms:6.1f} dB  "
              f"centroid {cen:6.0f} Hz  flatness {flat:.3f}  clipped {clip}")
        y = i * (H + WAVE_H + 10)
        d.text((4, y + 4), label, fill="black")
        d.text((4, y + 20), f"{length:.2f}s rms {rms:.0f} dB", fill="black")
        sheet.paste(spectrogram(rate, x, W, H, secs=secs).convert("RGB"), (160, y))
        # waveform
        cols = max(1, int(W * (len(x) / rate) / secs))
        chunks = np.array_split(x, cols)
        mid = y + H + WAVE_H // 2
        for c, ch in enumerate(chunks):
            if len(ch):
                a = float(np.max(np.abs(ch)))
                d.line([(160 + c, mid - a * WAVE_H / 2), (160 + c, mid + a * WAVE_H / 2)], fill="navy")
    sheet.save(out)


if __name__ == "__main__":
    main()
