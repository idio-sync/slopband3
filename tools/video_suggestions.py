#!/usr/bin/env python3
"""Make the table of suggested music videos for one game's songs.

The Music Videos screen offers these for the songs of an import (The
Beatles: Rock Band's...): footage of that game's own venues, from a YouTube
playlist, never downloaded unless the player picks it. This pairs each
playlist video with the game's songs, by title, and writes
src/Video/video_suggestions_<game>.inc for video_suggestions.cpp.

The songs are band3's own list of the game's songs (band3_game_songs.json in
the user data folder, written as the game lists them), so run band3 with the
import once first. A song is keyed by its shortname without the import's
version (tbrb_heybulldogv2 is tbrb_heybulldog), so a later version of the
import still matches. Each video's offset (its video_start_time), measured
once, comes from tools/video_offsets_<game>.json (tools/video_offsets.py's,
{"<shortname without its version>": {"offset": seconds, ...}}); a song
without one syncs by its sound, as any link does.

Usage:
  python tools/video_suggestions.py --game tbrb|gdrb [--songs path/band3_game_songs.json]
  python tools/video_suggestions.py --game tbrb --check   (print, write nothing)
"""

import argparse
import json
import os
import re
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

GAMES = {
    'tbrb': {
        # the songs offered it: their game_origin, artist (as the table's
        # collection in video_suggestions.cpp) and shortnames' start
        'origins': ['beatles'],
        'artist': 'The Beatles',
        'prefix': 'tbrb_',
        'playlists': [
            'https://www.youtube.com/playlist?list=PL4gzBaaOEpUYWhXyNkvM33EDrlTf8VusY',  # the disc's
            'https://www.youtube.com/playlist?list=PL4gzBaaOEpUYbff0-cROk0QK7_N0kSP-e',  # the DLC's
        ],
        # the uploads' title, before the song's
        'title_prefix': re.compile(r'^The Beatles Rock Band( DLC)? - '),
        'title_suffix': re.compile(r'\(60fps\)'),
        # an upload's title as its song's chart has it
        'aliases': {
            "sgt peppers lonely hearts club band a little help from my friends":
                "sgt peppers lonely hearts club band with a little help from my friends",
            "sun king mr mustard": "sun king mean mr mustard",
        },
        # a medley's parts as songs of their own: the medley's video, the part
        # found in it as it syncs
        'parts': {
            'golden slumbers': 'golden slumbers carry that weight the end',
            'carry that weight': 'golden slumbers carry that weight the end',
            'sun king': 'sun king mean mr mustard',
            'mean mr mustard': 'sun king mean mr mustard',
            'polythene pam': 'polythene pam she came in through the bathroom window',
            'she came in through the bathroom window': 'polythene pam she came in through the bathroom window',
            'sgt peppers lonely hearts club band': 'sgt peppers lonely hearts club band with a little help from my friends',
            'with a little help from my friends': 'sgt peppers lonely hearts club band with a little help from my friends',
        },
    },
    'gdrb': {
        # the game's 44, and the 21st Century Breakdown songs it shared with
        # Rock Band's DLC (as which band3 lists them)
        'origins': ['greenday', 'rb1_dlc'],
        'artist': 'Green Day',
        'prefix': '',
        'playlists': [
            'https://www.youtube.com/playlist?list=PL4gzBaaOEpUZHYfGbSB1Zss1q2HNxD2kj',
        ],
        'title_prefix': re.compile(r'^Green Day Rock Band - '),
        'title_suffix': re.compile(r'\(4K - 60fps\)'),
        'aliases': {},
        'parts': {},
    },
}

# a match further off than this is printed, to look at
LENGTH_WARN_S = 15


def normalized(title):
    t = title.lower().replace('&', ' and ')
    t = re.sub(r"[.'’]", '', t)  # U.S.S.R. as ussr, Pepper's as peppers
    t = re.sub(r'[^a-z0-9]+', ' ', t)
    return ' '.join(t.split())


def stem(shortname):
    """A shortname without the import's version: tbrb_heybulldogv2 -> tbrb_heybulldog."""
    return re.sub(r'v\d+$', '', shortname.lower())


def playlist_videos(url):
    cmd = [sys.executable, '-m', 'yt_dlp', '--no-update', '--flat-playlist',
           '--print', '%(id)s\t%(duration)s\t%(title)s', url]
    out = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', check=True).stdout
    for line in out.splitlines():
        vid, duration, title = line.split('\t', 2)
        yield vid, float(duration) if duration not in ('NA', 'None') else 0.0, title


def default_songs_path():
    return os.path.join(os.path.expanduser('~'), 'Documents', 'band3', 'band3_game_songs.json')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--game', required=True, choices=sorted(GAMES))
    p.add_argument('--songs', default=default_songs_path())
    p.add_argument('--check', action='store_true')
    args = p.parse_args()
    game = GAMES[args.game]

    with open(args.songs, encoding='utf-8') as f:
        listed = json.load(f)['songs']
    songs = {}
    for s in listed:
        if (s.get('origin') in game['origins'] and s.get('artist') == game['artist']
                and s['shortname'].lower().startswith(game['prefix'])):
            songs.setdefault(stem(s['shortname']), s)

    videos = {}  # normalized title -> (id, seconds, title)
    for url in game['playlists']:
        for vid, duration, title in playlist_videos(url):
            name = game['title_suffix'].sub('', title)
            name = normalized(game['title_prefix'].sub('', name))
            name = game['aliases'].get(name, name)
            videos.setdefault(name, (vid, duration, title))

    rows, used, unmatched = [], set(), []
    for key, s in sorted(songs.items()):
        name = normalized(s['title'])
        whole = name in videos
        found = videos.get(name) or videos.get(game['parts'].get(name, ''))
        if not found:
            unmatched.append(s)
            continue
        vid, duration, title = found
        used.add(vid)
        off = duration - s['length_ms'] / 1000
        flag = '' if not whole or abs(off) <= LENGTH_WARN_S else f'   <-- {off:+.0f} s'
        print(f"{key:34} {vid}  {'' if whole else '(part) '}{title}{flag}")
        rows.append((key, vid, whole))
    for s in unmatched:
        print(f"no video: {s['shortname']} ({s['title']})")
    for name, (vid, duration, title) in sorted(videos.items()):
        if vid not in used:
            print(f'no song: {vid} {title}')
    print(f'{len(rows)} of {len(songs)} songs have a video')
    if args.check:
        return

    offsets_path = os.path.join(REPO, 'tools', f'video_offsets_{args.game}.json')
    offsets = {}
    if os.path.exists(offsets_path):
        with open(offsets_path, encoding='utf-8') as f:
            offsets = json.load(f)
    out = os.path.join(REPO, 'src', 'Video', f'video_suggestions_{args.game}.inc')
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write(f'// Made by tools/video_suggestions.py --game {args.game}: run it again rather\n'
                '// than editing. {shortname without its version, YouTube video id, whole,\n'
                '// offset in ms or kUnmeasured}\n')
        for key, vid, whole in rows:
            offset = offsets.get(key, {}).get('offset')
            ms = 'kUnmeasured' if offset is None else str(round(offset * 1000))
            f.write(f'{{"{key}", "{vid}", {"true" if whole else "false"}, {ms}}},\n')
    print(f'{sum(1 for k, _, _ in rows if k in offsets)} of {len(rows)} with a measured offset')
    print(out)


if __name__ == '__main__':
    main()
