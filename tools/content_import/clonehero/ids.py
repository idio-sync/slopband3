"""Shortnames and song ids for converted Clone Hero songs (pure stdlib).

Both come from one SHA-256 of the chart file's bytes and the song's
normalized metadata (name, artist, album, charter: tags like <color=...>
removed, Unicode NFC, case-folded, whitespace collapsed), so a rebuild on
any machine gives the same ones, and a changed chart or retitled song gets
new ones:

- shortname: "ch_" + the hash's first 12 hex digits;
- song_id: the hash's next 64 bits folded into 2,100,000,000..2,147,483,647,
  the top of the positive range, away from Harmonix's and the customs' ids.

Collisions with the player's library are the caller's to check.
"""
from __future__ import annotations

import hashlib
import re
import unicodedata

SONG_ID_MIN = 2_100_000_000
SONG_ID_MAX = 2_147_483_647
_SALT = b"band3 clonehero song id v1\x00"
_TAG = re.compile(r"<[^<>]*>")
FIELDS = ("name", "artist", "album", "charter")


def normalize(value: str) -> str:
    value = _TAG.sub("", value or "")
    value = unicodedata.normalize("NFC", value).casefold()
    return " ".join(value.split())


def song_hash(chart_bytes: bytes, meta: dict[str, str]) -> str:
    h = hashlib.sha256(_SALT)
    h.update(hashlib.sha256(chart_bytes).digest())
    for key in FIELDS:
        h.update(b"\x00" + normalize(meta.get(key, "")).encode("utf-8"))
    return h.hexdigest()


def shortname_for(digest: str) -> str:
    return "ch_" + digest[:12]


def song_id_for(digest: str) -> int:
    return SONG_ID_MIN + int(digest[12:28], 16) % (SONG_ID_MAX - SONG_ID_MIN + 1)


def song_identity(chart_bytes: bytes, meta: dict[str, str]) -> tuple[str, int]:
    """(shortname, song_id) for a song: its notes.mid / notes.chart bytes and
    its song.ini metadata (ini.read_song_ini, merged with the .chart's)."""
    digest = song_hash(chart_bytes, meta)
    return shortname_for(digest), song_id_for(digest)
