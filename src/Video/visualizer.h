#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

#include "src/Video/movie_planes.h"
#include "src/Video/music_video.h"

// The music visualizer: a video venue showing, in place of its background
// clips, a picture drawn from the song as it plays (visualizer_styles.h's
// looks), for songs whose music video isn't showing. The venue is picked for
// it visualizer_venue_chance percent of the time while visualizers is on
// (patches.cpp's MetaPerformer::SetVenue, video_venue.h's rule), or by
// forced_venue visualizer.
//
// What it draws from, read on a thread of its own as the song is picked: the
// song's MIDI file (its beats, sections, notes and lyrics), its album art
// (its colours) and genre (its look, picked for the song), and its audio
// (each part's loudness, from the mogg's channels). While those are read, it
// draws from what it has; a song whose audio can't be read follows the
// game's mix as it plays instead. The venue's lights (the Stage Kit's
// commands) and the band's overdrive and broken streaks come from the game
// as they happen.
//
// The same thread draws each frame a little ahead, at the song's clock, and
// the venue's movie draw (src/Hooks/music_video.cpp) shows the newest.

namespace band3::visualizer {

// whether a visualizer can show: visualizers on, or forced_venue naming
// visualizer; rb3e_events.cpp then reads each song for SetSong
bool Wanted();

// The venue picked is a visualizer venue (patches.cpp, at each venue pick)
void SetVenue(bool on);
bool Venue();

// The song played, as its Game is made (or GamePanel::Enter enters one a
// setlist plays on), and its ID; empty as it ends. Read while a visualizer
// venue is picked for it.
void SetSong(std::string_view shortname, int32_t song_id);

// From the game's thread: a Stage Kit command (JoypadStageKitSetRaw's), a
// player's overdrive beginning or ending (by its streak meter), a streak broken
void NoteStageKit(uint8_t left, uint8_t right);
void NoteOverdrive(uint32_t meter, bool on);
void NoteStreakBroken();

// From the audio thread, while a visualizer shows: a block of the game's mix
// (XAudio's six planes of 256 big-endian floats, mix_recorder.h)
bool WantsMix();
void NoteMix(const uint8_t* big_endian_planes);

// For the game's thread, as a video venue's movie draws: the frame to show
// at `song_time` at these plane sizes; false when it isn't a visualizer venue
// or there's no song (the venue's own clips show).
bool Frame(double song_time, const video::PlaneSizes& sizes,
           std::shared_ptr<const video::PlaneSet>& out);

// whether a visualizer frame was shown in the last half second (for
// visualizer_hide_band)
bool Showing();

// 60 while a visualizer shows with music_video_full_rate on, so the venue is
// drawn every frame (graphics.cpp's ProcCounter::SetEmulateFPS hook); 0 else
double FrameRate();

// The visualizer style key: the look showing changed to the next, kept for
// this song (visualizer in its .ini in the videos folder), and a banner says
// which. Nothing while no visualizer shows.
void StepStyle();

// The visualizer preset key: while the milkdrop look shows, the next MilkDrop
// preset, kept for this song (visualizer_preset in its .ini), and a banner
// says which. Nothing otherwise.
void StepPreset();

}
