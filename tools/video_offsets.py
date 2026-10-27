#!/usr/bin/env python3
"""Measure the offsets of a game's suggested videos (video_suggestions.py's table).

YouTube mutes most of these uploads (the recording matched), leaving a few
seconds of sound at the start or end. Each video's offset, its
video_start_time, is found by matching what sound is left against the song's
own audio, read from the import's package: each frequency band's onsets,
compared near 0, as every upload of a game's playlist starts its song alike.
A match is taken when it stands clear of the next best; a video with too
little sound gets the median of those taken. A medley's part gets its
medley's video offset plus where the part starts in the medley, found from
the two songs' own audio, which nothing mutes.

--validate checks the method on the uploads YouTube left their sound: each
one's offset from its whole soundtrack against the one from its first
seconds alone, as a muted upload gives.

The result is tools/video_offsets_<game>.json, {"<shortname without its
version>": {"offset": seconds, "how": "...", "check": bool}}, which
video_suggestions.py puts in the table; "check" marks one worth watching in
game (an offset far from the others', a weak medley part). Needs numpy,
ffmpeg and ffprobe on PATH, and yt-dlp.

Usage:
  python tools/video_offsets.py --game tbrb --pack "T:/.../TheBeatlesRockBand3"
  python tools/video_offsets.py --game tbrb --pack ... --validate
  python tools/video_offsets.py --game gdrb --pack "T:/.../Green-Day-Rock-Band-Export"
"""

import argparse
import json
import os
import re
import struct
import subprocess
import sys

import numpy as np

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SR, HOP, N = 16000, 160, 1024  # 100 frames a second
RATE = SR // HOP
EDGES = np.geomspace(80, 7000, 49)
SILENT_DB = -50
# where a match is looked for, seconds, around the song's start
SEARCH = 2.0
# a match is taken when it scores this, and this much above the best more
# than 0.3 s away (on the uploads with their sound, every wrong one of a few
# seconds' sound fell below both, every right one above)
MIN_SCORE, MIN_RATIO = 0.06, 1.5
# taken offsets this far from the median are marked to check, and taken
# only on a match this strong (every upload with its sound starts as the
# others do, so a weak far one is likelier wrong)
CHECK_FROM_MEDIAN = 0.3
FAR_SCORE = 0.3
# a match on this much sound stands on its own, wherever it falls (Green
# Day: Rock Band's uploads lead in by 3 to 6 s, each its own)
FULL_SOUND_S = 60


# --- a package's files (STFS, read-only CON/LIVE as the import's) ---

class Stfs:
    def __init__(self, path):
        self.f = open(path, 'rb')
        self.header = struct.unpack('>I', self.read(0x340, 4))[0]
        vd = self.read(0x379, 0x24)
        self.shift = 0 if vd[2] & 1 else 1
        blocks, start = struct.unpack('<H', vd[3:5])[0], int.from_bytes(vd[5:8], 'little')
        self.entries = {}
        b = start
        for i in range(blocks):
            data = self.read(self.offset(b), 0x1000)
            for j in range(0x40):
                e = data[j * 0x40:(j + 1) * 0x40]
                if e[0x28] & 0x3F:
                    self.entries[i * 0x40 + j] = {
                        'name': e[:e[0x28] & 0x3F].decode('latin1'), 'flags': e[0x28],
                        'start': int.from_bytes(e[0x2F:0x32], 'little'),
                        'parent': struct.unpack('>h', e[0x32:0x34])[0],
                        'size': struct.unpack('>I', e[0x34:0x38])[0]}
            b = self.next_block(b)

    def read(self, off, n):
        self.f.seek(off)
        return self.f.read(n)

    def offset(self, block):
        b, base = block, 0xAA
        for _ in range(3):
            b += ((block + base) // base) << self.shift
            if block < base:
                break
            base *= 0xAA
        return ((self.header + 0xFFF) & ~0xFFF) + (b << 12)

    def next_block(self, block):
        table = self.offset(block - block % 0xAA) - (0x1000 << self.shift)
        e = self.read(table + (block % 0xAA) * 0x18, 0x18)
        return int.from_bytes(e[0x15:0x18], 'big')

    def path(self, i):
        e = self.entries[i]
        return e['name'] if e['parent'] < 0 else self.path(e['parent']) + '/' + e['name']

    def file(self, want):
        for i, e in self.entries.items():
            if not e['flags'] & 0x80 and self.path(i).lower() == want.lower():
                out, left, b = bytearray(), e['size'], e['start']
                while left > 0:
                    out += self.read(self.offset(b), min(left, 0x1000))
                    left -= 0x1000
                    b = b + 1 if e['flags'] & 0x40 else self.next_block(b)
                return bytes(out)
        raise KeyError(want)


def song_paths(pack):
    """shortname without its version -> its audio's path in the package"""
    dta = pack.file('songs/songs.dta').decode('latin1')
    out = {}
    for m in re.finditer(r"^\(\s*'?([A-Za-z0-9_]+)'?\s*$.*?\"(songs/[^\"]+)\"", dta, re.M | re.S):
        out.setdefault(re.sub(r'v\d+$', '', m.group(1).lower()), m.group(2))
    return out


# --- sound ---

def decode(data=None, path=None):
    src = ['-f', 'ogg', '-i', 'pipe:0'] if data is not None else ['-i', path]
    probe = subprocess.run(['ffprobe', '-v', 'error', '-show_entries', 'stream=channels', '-of', 'csv=p=0'] + src,
                           input=data, capture_output=True).stdout.decode().split()
    mix = 'pan=mono|c0=' + '+'.join(f'c{i}' for i in range(int(probe[0])))
    out = subprocess.run(['ffmpeg', '-v', 'error'] + src + ['-af', mix, '-ar', str(SR), '-f', 'f32le', '-'],
                         input=data, capture_output=True).stdout
    return np.frombuffer(out, dtype='<f4')


def onsets(x):
    """each band's rises, RATE frames a second, and which frames have sound"""
    n = (len(x) - N) // HOP
    if n <= 0:
        return np.zeros((0, len(EDGES) - 1), np.float32), np.zeros(0, bool)
    frames = x[np.arange(N)[None, :] + HOP * np.arange(n)[:, None]] * np.hanning(N)
    mag = np.abs(np.fft.rfft(frames, axis=1))
    freqs = np.fft.rfftfreq(N, 1 / SR)
    bands = np.stack([mag[:, (freqs >= lo) & (freqs < hi)].sum(axis=1)
                      for lo, hi in zip(EDGES[:-1], EDGES[1:])], 1)
    s = np.log(bands + 1e-4)
    rises = np.maximum(np.diff(s, axis=0, prepend=s[:1]), 0).astype(np.float32)
    sounded = np.sqrt((frames ** 2).mean(axis=1)) > 10 ** (SILENT_DB / 20)
    return rises, sounded


def scan(song, video, sounded, lo, hi, min_frames=RATE):
    """(score, offset, frames) at each offset, best first: video t = song t + offset"""
    res = []
    idx = np.arange(len(video))
    for k in range(int(lo * RATE), int(hi * RATE) + 1):
        si = idx - k
        ok = sounded & (si >= 0) & (si < len(song))
        if ok.sum() < min_frames:
            continue
        a, b = song[si[ok]], video[ok]
        a = (a - a.mean(axis=0)) / (a.std(axis=0) + 1e-6)
        b = (b - b.mean(axis=0)) / (b.std(axis=0) + 1e-6)
        res.append((float((a * b).mean()), k / RATE, int(ok.sum())))
    res.sort(reverse=True)
    return res


def find_part(part, medley):
    """where a part's song lies in its medley's, best first, as scan's: the
    part whole inside the medley, so one cross-correlation (FFT) does it"""
    z = lambda x: (x - x.mean(axis=0)) / (x.std(axis=0) + 1e-6)
    # its middle only: a part's own ends (a count-in, a fade) aren't the medley's
    trim = min(10 * RATE, len(part) // 4)
    a, b = z(part[trim:len(part) - trim]), z(medley)
    size = 1 << int(np.ceil(np.log2(len(a) + len(b))))
    corr = np.fft.irfft(np.fft.rfft(b, size, axis=0) * np.conj(np.fft.rfft(a, size, axis=0)), size, axis=0).sum(axis=1)
    last = len(b) - len(a)
    if last < 0:
        return []
    scores = corr[:last + 1] / (len(a) * a.shape[1])
    order = np.argsort(scores)[::-1][:2000]
    return [(float(scores[k]), (k - trim) / RATE, len(a)) for k in order]


def judge(res):
    """the best, the best more than 0.3 s from it, and whether it's taken"""
    if not res:
        return None, None, False
    top = res[0]
    nxt = next((r for r in res if abs(r[1] - top[1]) > 0.3), (0.0, 0.0, 0))
    return top, nxt, top[0] >= MIN_SCORE and top[0] >= MIN_RATIO * max(nxt[0], 1e-9)


# --- the table, the uploads, the songs ---

def table(game):
    text = open(os.path.join(REPO, 'src', 'Video', f'video_suggestions_{game}.inc'), encoding='utf-8').read()
    return [(k, v, w == 'true') for k, v, w in re.findall(r'^\{"([^"]+)", "([^"]+)", (true|false)', text, re.M)]


def upload_sound(ytdlp, vid, folder):
    os.makedirs(folder, exist_ok=True)
    have = [f for f in os.listdir(folder) if f.startswith(vid + '.')]
    if not have:
        subprocess.run(ytdlp + ['-q', '--no-warnings', '-f', 'bestaudio', '-o', os.path.join(folder, '%(id)s.%(ext)s'),
                                f'https://www.youtube.com/watch?v={vid}'], check=True)
        have = [f for f in os.listdir(folder) if f.startswith(vid + '.')]
    return onsets(decode(path=os.path.join(folder, have[0])))


class Songs:
    def __init__(self, pack_path, folder):
        self.pack = Stfs(pack_path)
        self.paths = song_paths(self.pack)
        self.folder = folder

    def onsets(self, key):
        npy = os.path.join(self.folder, key + '.onsets.npy')
        if os.path.exists(npy):
            return np.load(npy)
        mogg = self.pack.file(self.paths[key] + '.mogg')
        if mogg[0] != 0x0A:
            raise SystemExit(f'{key}: its mogg is encrypted (type {mogg[0]:#x}); only plain ones are read here')
        rises, _ = onsets(decode(data=mogg[int.from_bytes(mogg[4:8], 'little'):]))
        os.makedirs(self.folder, exist_ok=True)
        np.save(npy, rises)
        return rises


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--game', required=True)
    p.add_argument('--pack', required=True, help="the import's package, its songs' audio unencrypted")
    p.add_argument('--yt-dlp', default='yt-dlp', help='yt-dlp to run (a path, or "python -m yt_dlp")')
    p.add_argument('--work', default=None, help='where the sounds are kept (default out/video_offsets/<game>)')
    p.add_argument('--search', type=float, default=SEARCH, help='how far from the song\'s start to look, seconds')
    p.add_argument('--validate', action='store_true')
    args = p.parse_args()
    work = args.work or os.path.join(REPO, 'out', 'video_offsets', args.game)
    ytdlp = args.yt_dlp.split() if ' ' in args.yt_dlp and not os.path.exists(args.yt_dlp) else [args.yt_dlp]
    songs = Songs(args.pack, os.path.join(work, 'songs'))
    search = args.search
    rows = table(args.game)
    # songs of the table from other packages (Green Day's DLC) aren't
    # measured: they sync by their sound when fetched
    for key in sorted(k for k, _, _ in rows if k not in songs.paths):
        print(f'{key:28} not in the package: left to sync by its sound')
    rows = [r for r in rows if r[0] in songs.paths]
    whole = [(k, v) for k, v, w in rows if w]

    if args.validate:
        print('upload with its sound: offset from all of it | from its first 3 / 5 / 8 s (score/next, taken)')
        errors = []
        for key, vid in whole:
            v, sounded = upload_sound(ytdlp, vid, os.path.join(work, 'uploads'))
            if sounded.mean() < 0.8:
                continue
            song = songs.onsets(key)
            truth, _, ok = judge(scan(song, v, sounded, -search, search, 20 * RATE))
            line = f'{key:28} {truth[1]:+.2f}'
            for secs in (3, 5, 8):
                cut = sounded.copy()
                cut[int(secs * RATE):] = False
                top, nxt, taken = judge(scan(song, v, cut, -search, search))
                if top is None:
                    line += f' | {secs} s: no sound'
                    continue
                err = top[1] - truth[1]
                line += f' | {secs} s: {top[1]:+.2f} ({top[0]:.2f}/{nxt[0]:.2f}, {"taken" if taken else "left"})'
                if taken:
                    errors.append(abs(err))
            print(line, flush=True)
        if errors:
            print(f'taken from a few seconds: {len(errors)}, the furthest {max(errors):.3f} s from the truth')
        return

    found = {}
    for key, vid in whole:
        v, sounded = upload_sound(ytdlp, vid, os.path.join(work, 'uploads'))
        top, nxt, taken = judge(scan(songs.onsets(key), v, sounded, -search, search))
        found[key] = (top, nxt, taken, sounded.sum() / RATE)
        say = 'no sound left' if top is None else f'{top[1]:+.2f} s ({top[0]:.2f}/{nxt[0]:.2f}, {sounded.sum() / RATE:.1f} s of sound)'
        print(f'{key:28} {say}{"" if taken else "  -- left"}', flush=True)
    taken = [f[0][1] for f in found.values() if f[2]]
    median = round(float(np.median(taken)), 3)
    out = {}
    for key, (top, nxt, ok, secs) in found.items():
        far = ok and abs(top[1] - median) > CHECK_FROM_MEDIAN and secs < FULL_SOUND_S
        if far and top[0] < FAR_SCORE:
            # far from every other upload's, on little: likelier wrong than not
            out[key] = {'offset': median, 'check': True,
                        'how': f'the median: its {secs:.1f} s of sound gave {top[1]:+.2f} s, far from the others, '
                               f'on only {top[0]:.2f} against {nxt[0]:.2f}'}
        elif ok:
            out[key] = {'offset': round(top[1], 3), 'check': far,
                        'how': f'its {secs:.1f} s of sound, {top[0]:.2f} against {nxt[0]:.2f}'
                               + (', far from the others' if far else '')}
        else:
            out[key] = {'offset': median, 'check': False,
                        'how': 'the median: ' + ('no sound left' if top is None else
                                                 f'its {secs:.1f} s of sound unsure, {top[0]:.2f} against {nxt[0]:.2f}')}
    # a medley's parts: the medley's video, from where the part starts in it
    medley_of = {v: k for k, v in whole}
    for key, vid, w in rows:
        if w:
            continue
        medley = medley_of[vid]
        part, all_of = songs.onsets(key), songs.onsets(medley)
        top, nxt, ok = judge(find_part(part, all_of))
        base = out[medley]['offset']
        out[key] = {'offset': round(base + top[1], 3), 'check': not ok,
                    'how': f'{medley} at {base:+.3f} s, the part from {top[1]:.2f} s in it '
                           f'({top[0]:.2f} against {nxt[0]:.2f})'}
        print(f'{key:28} part of {medley}, from {top[1]:.2f} s{"" if ok else "  -- unsure"}', flush=True)
    path = os.path.join(REPO, 'tools', f'video_offsets_{args.game}.json')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(dict(sorted(out.items())), f, indent=1)
        f.write('\n')
    print(f'{len(taken)} measured, {len(whole) - len(taken)} at the median {median:+.3f} s; to check in game: '
          + ', '.join(k for k, v in sorted(out.items()) if v['check']))
    print(path)


if __name__ == '__main__':
    main()
