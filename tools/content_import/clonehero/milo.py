"""The song milo (`songs/<s>/gen/<s>.milo_xbox`) for a converted Clone Hero song.

A Rock Band song's milo holds its venue (a BandDirector PropAnim, `song.anim`) and its lip
sync. A converted song's milo holds its venue only: venue_milo.py builds it from the VENUE
the importer generated or kept (fix_midi, `song_milo_name`). Without a venue there is no
milo: checked in band3 on 2026-11-28 with a converted song and no milo in its package, the
game looks for the file twice as the song loads, logs that it isn't there, and plays the song
to its end (a singer's mouth then doesn't follow the words, as it wouldn't with an empty lip
sync either; a lip sync is a later improvement).
"""
from __future__ import annotations


def song_milo(prepared) -> bytes | None:
    """The song's milo (a PreparedChart's), or None to leave it out of the package."""
    return getattr(prepared, "milo", None)
