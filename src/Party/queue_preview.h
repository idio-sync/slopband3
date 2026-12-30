#pragma once
#include <string>

namespace band3::party_queue {

// While the queue screen covers the song list, the next song's preview plays
// there without its vocals and muffled, in place of the highlighted song's.
// party.cpp says which song; src/Hooks/queue_preview.cpp has the game play it,
// and the audio hook (groovy_audio.cpp) muffles the mix. Any thread.

// the song to preview, by its shortname; empty for the song list's own
void SetPreviewSong(const std::string& shortname);
std::string PreviewSong();
// whether the Music Library is open, between its OnEnter and OnExit
void SetSongListOpen(bool open);
// whether there is a song to preview, and the list to play it
bool Previewing();

}  // namespace band3::party_queue
