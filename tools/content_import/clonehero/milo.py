"""The song milo (`songs/<s>/gen/<s>.milo_xbox`) for a converted Clone Hero song: none, for now.

A Rock Band song's milo holds its lip sync (and Harmonix's own venue bits). Checked in band3
on 2026-11-28 with a converted song and no milo in its package: the game looks for the file
twice as the song loads, logs that it isn't there, and plays the song to its end, with a
guitarist alone and with a singer on vocals (whose mouth then doesn't follow the words, as it
wouldn't with an empty lip sync either). So the package leaves it out until there's a lip
sync worth writing (open mouth on sung notes, a later improvement); `song_milo` is where it
would be made.
"""
from __future__ import annotations


def song_milo(vocal_parts: int = 0) -> bytes | None:
    """The song's milo, or None to leave it out of the package (as now)."""
    return None
