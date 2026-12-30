#pragma once
#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// What the test harness knows about the game, kept up to date by the hooks that
// already follow it for the RB3E events (src/Hooks/rb3e_events.cpp), and read
// by the test server's thread.

namespace band3::test {

struct BandMember {
    bool exists = false;
    uint8_t difficulty = 0;
    uint8_t track_type = 0;
};

// one of band3's USB mic slots (src/Audio/usb_mic_capture.h)
struct MicSlot {
    // what records it; empty while nothing does
    std::string device;
    // the game took the connection
    bool connected = false;
    // audio handed to the game
    uint64_t bytes_fed = 0;
    // band3 plays it to the speakers itself (usb_mic_monitor), at this volume
    bool monitored = false;
    float monitor_gain = 0.0f;
    // band3's queue in front of the speakers: the last and most audio waiting
    // ahead of the newest, in ms, and the backlogs it dropped
    float monitor_queued_ms = 0.0f;
    float monitor_queued_peak_ms = 0.0f;
    uint64_t monitor_drops = 0;
};

// a Head to Head player's standing (src/Hooks/head_to_head.h), kept through a
// Score Duel and after it
struct H2HStanding {
    int slot = 0;  // the band's slot, 1-4
    double accuracy = 0.0;  // notes hit so far, 0-100
    int score = 0;
    std::string result;  // won, lost or draw, as things stand
    bool failed = false;  // dropped out, which head to head's no-fail prevents
};

// a Tug of War turn (src/Hooks/head_to_head_tug.h)
struct TugTurn {
    int slot = 0;         // whose turn, the band's slot 1-4
    int start_ms = 0;     // where it starts in the song (the first: 0)
    int notes = 0;        // the owner's notes in it
    int other_notes = 0;  // the other player's notes in it: none, their highway is empty
    int hits = -1;        // the owner's notes hit, once it's over; -1 before
};

// a Tug of War song's turns and meter, kept through it and after
struct TugState {
    std::string source;  // where the turns came from: markers, sections or time
    std::vector<TugTurn> turns;
    int turn = -1;       // the turn the song is in; -1 outside a Tug of War
    // the meter as drawn, from -1 all the way to the left player's (the first
    // in slot order) end to 1 the right's, after the turns over so far
    double meter = 0.0;
    int meter_slot = 0;  // the band slot it leans toward, 1-4; 0 dead centre
};

// Head to Head's gauge as the game thread last handed it to the UI thread
// (src/Hooks/head_to_head_gauge.h's Snapshot)
struct GaugeState {
    bool show = false;
    std::string hidden;      // why not: no_song, starting, song_over, paused, screen, no_anchor...
    std::string mode;        // score_duel, tug_of_war; empty or none outside head to head
    double lean = 0.0;       // -1 the left player's end, 1 the right's
    std::string title, sub;  // the head line
    int turn = 0, turns = 0;
    int playing_slot = 0;    // the band slot whose turn it is, 1-4; 0 none
    uint32_t turns_over = 0;
    bool anchored = false;   // the rope's place seen drawn
    float anchor_u = 0, anchor_v = 0;  // on the game's picture, 0..1
    std::array<std::string, 2> names;  // left, right
    std::array<bool, 2> readouts{};    // each readout seen drawn
    std::array<std::array<float, 4>, 2> readout_boxes{};  // u0 v0 u1 v1
    bool rope = false;       // the text rope draws too (crt_output or vr)
};

// what the singer without a controller sings (src/Hooks/auto_singer.h)
enum class AutoSinger : uint8_t { kNone, kLead, kHarmonies };

struct GameStateSnapshot {
    std::string screen;
    bool in_game = false;
    // the song is paused (Game::UpdatePausedState); false outside a song
    bool paused = false;
    // the last song entered, kept after it ends
    std::string song_name;
    std::string song_artist;
    std::string song_shortname;
    // the song's length from its metadata, and where it is (the game's song
    // clock, read each frame during it); -1 until it's read
    int32_t song_length_ms = 0;
    int32_t song_ms = -1;
    std::string venue;
    // the game mode (GameMode's mMode: init on the main menu, qp_coop in
    // Quickplay, h2h_duel...), as GameMode::SetMode last set it
    std::string game_mode;
    std::array<BandMember, 4> band{};
    // of the last song, who isn't in `band`
    AutoSinger auto_singer = AutoSinger::kNone;
    // the band's vocalist sings harmonies (MetaPerformer::IsNowUsingVocalHarmony
    // as the song starts); false with no vocalist
    bool harmonies = false;
    // a head-to-head song's players, in slot order; cleared when a song starts
    std::vector<H2HStanding> h2h;
    // a Tug of War song's turns and meter; cleared when a song starts
    TugState tug;
    // Head to Head's gauge; its mode empty outside head to head
    GaugeState gauge;
    // frames the game has drawn since it started
    uint64_t frame = 0;
    // the band's score on the song's scoreboard; 0 when a song starts, and
    // kept after it ends
    int64_t score = 0;
    // the USB mic slots, while usb_mics records; the hooks don't keep these,
    // the test server adds them
    std::vector<MicSlot> mics;
    // the Liveless Rooms connection's state, as liveless_rooms.h's StateName
    // says it; the test server adds it too
    std::string rooms_state = "off";
    // Liveless' port mapping's state, as port_mapping.h's StateName says it;
    // the test server adds it too
    std::string port_mapping_state = "off";
    // the Home Assistant connection's state, as home_assistant.h's StateName
    // says it; the test server adds it too
    std::string ha_state = "off";
    // Discord's Ask to Join: join requests waiting for an answer, and whether
    // friends can ask to join now; the test server adds them too
    int discord_requests = 0;
    bool discord_joinable = false;
    // LAN Play (src/Net/lan_play.h), while it runs: announcing this game, the
    // hosts heard, joined from the LAN list, in another game's band; the test
    // server adds them too
    bool lan_running = false;
    bool lan_announcing = false;
    int lan_hosts = 0;
    bool lan_guest = false;
    bool lan_joined_other = false;
    // a LAN guest's mix silenced, listening to its host (lan::MuteGuest)
    bool lan_muted = false;
    // a LAN guest's clock channel (lan::GetClockStatus), while it's one; the
    // test server adds it too
    struct LanClock {
        bool following = false;
        std::string why_not;
        std::optional<int64_t> offset_us, rtt_us;
        double error_ms = 0, worst_ms = 0, correction_ms = 0;
        std::optional<double> start_skew_ms;
        int jumps = 0;
        bool stale = true, playing = false;
    };
    LanClock lan_clock;
    // band3's own volume (src/Audio/master_volume.h) and the loudest sample
    // of the game's last mixed block after it; the test server adds them, and
    // a peak below 0 leaves them out
    int volume = 100;
    bool muted = false;
    float mix_peak = -1.0f;
    // an online band formed with this game in it: as the host, it let a
    // player join (NetSession::CheckJoinable); as a player joining, the host
    // said yes (JoinResultMsg, error 0). Kept once set: a script waits on it
    // to know the other game is in the band before it moves on.
    bool joined = false;
};

class GameState {
public:
    // the game's, which the hooks update
    static GameState& Get();

    void SetScreen(std::string screen);
    // entering or leaving a song also clears paused
    void SetInGame(bool in_game);
    void SetPaused(bool paused);
    void SetSong(std::string name, std::string artist, std::string shortname,
                 int32_t length_ms = 0);
    void SetSongTime(int32_t ms);
    void SetVenue(std::string venue);
    void SetGameMode(std::string mode);
    void SetBand(const std::array<BandMember, 4>& band);
    void SetHarmonies(bool harmonies);
    void SetAutoSinger(AutoSinger singer);
    void SetScore(int64_t score);
    void SetH2H(std::vector<H2HStanding> standings);
    void SetTug(TugState tug);
    void SetGauge(GaugeState gauge);
    void SetJoined();
    void CountFrame();

    GameStateSnapshot Snapshot();
    // in_game alone, without copying the rest, for the hooks that check it each frame
    bool InGame();

private:
    std::mutex mutex_;
    GameStateSnapshot state_;
};

}
