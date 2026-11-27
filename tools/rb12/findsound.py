"""Find known sounds in a recording of the game's mix (record_audio), by normalized
cross-correlation: is this exact sample in there, and when?

usage: findsound.py <recording.wav> <label=sample.wav> [...]
Prints per sample its best match: the correlation (1 = the very same waveform; music
around it lowers it, so compare the samples' scores against each other) and the time.
"""
import sys

import numpy as np

sys.path.insert(0, __file__.rsplit("\\", 1)[0])
import audiolook  # noqa: E402


def resample(x, src, dst):
    if src == dst:
        return x
    n = int(round(len(x) * dst / src))
    return np.interp(np.linspace(0, len(x) - 1, n), np.arange(len(x)), x).astype(np.float32)


def best_match(rec, tpl):
    n = len(rec) + len(tpl)
    size = 1 << (n - 1).bit_length()
    corr = np.fft.irfft(np.fft.rfft(rec, size) * np.conj(np.fft.rfft(tpl, size)), size)[: len(rec) - len(tpl) + 1]
    energy = np.cumsum(np.concatenate([[0.0], rec.astype(np.float64) ** 2]))
    win = np.sqrt(np.maximum(energy[len(tpl):] - energy[: len(energy) - len(tpl)], 1e-12))
    score = corr / (win * np.linalg.norm(tpl))
    i = int(np.argmax(score))
    return float(score[i]), i


def main():
    rate, rec = audiolook.load(sys.argv[1])
    for item in sys.argv[2:]:
        label, path = item.split("=", 1)
        r, tpl = audiolook.load(path)
        tpl = resample(tpl, r, rate)
        tpl = tpl[np.argmax(np.abs(tpl) > 0.01):][: rate * 2]   # its first 2 s, from where it starts
        score, i = best_match(rec, tpl)
        print(f"{label:24s} best {score:5.3f} at {i / rate:6.2f}s")


if __name__ == "__main__":
    main()
