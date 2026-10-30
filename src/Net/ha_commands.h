#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What Home Assistant asks of the game over MQTT (band3/<id>/<key>/set), without
// a connection or the game: which commands there are, reading their payloads,
// whether each can run now and what Home Assistant is told back (the Last
// command sensor). home_assistant.cpp feeds it the broker's messages on a thread
// of its own and puts a GameControl in front of the game.
namespace band3::ha {

// the command entities' keys, as in band3/<id>/<key>/set
inline constexpr std::string_view kPauseKey = "pause";
inline constexpr std::string_view kResumeKey = "resume";
inline constexpr std::string_view kSongKey = "song_select";
inline constexpr std::string_view kVenueKey = "venue_select";
inline constexpr std::string_view kVolumeKey = "volume";
inline constexpr std::string_view kMuteKey = "mute";
inline constexpr std::string_view kQuitKey = "quit";
// the sensor that says how the last command went
inline constexpr std::string_view kLastCommandKey = "last_command";

// band3/<id>/<key>/set
std::string CommandTopic(std::string_view id, std::string_view key);
// band3/<id>/+/set: every command, in one subscription
std::string CommandFilter(std::string_view id);

// The venue select's options: forced_venue's values as the launcher names
// them (launcher_settings.cpp's kVenues), then kCustomVenue.
struct VenueOption {
    const char* value;  // forced_venue's
    const char* label;  // Home Assistant's
};
extern const std::vector<VenueOption> kVenueOptions;
// what the select shows when forced_venue is a venue or list of its own
inline constexpr std::string_view kCustomVenue = "Custom";
// the option forced_venue's value shows as: its label, or kCustomVenue
std::string VenueLabel(std::string_view value);
// a label's value, nullopt for kCustomVenue and anything not an option
std::optional<std::string> VenueValue(std::string_view label);

// the command a message asks for
struct Command {
    enum class Kind { kPause, kResume, kSong, kVenue, kVolume, kMute, kQuit };
    Kind kind;
    std::string text;  // kSong's name, kVenue's label
    int number = 0;    // kVolume's, 0-100
    bool on = false;   // kMute's
};

// how a command went, as Home Assistant is told it
struct Outcome {
    std::string command;  // the key
    std::string payload;  // as it came, cut to kShownPayload bytes
    bool ok = false;
    std::string result;  // "done", "no song playing", ...
    static constexpr size_t kShownPayload = 64;
};
// the Last command sensor's state: "<command>: <result>"
std::string OutcomeState(const Outcome& outcome);
// and its attributes: {"command":...,"payload":...,"ok":...,"result":...}
std::string OutcomeAttributes(const Outcome& outcome);

// A payload's command for the entity `key`, or why it isn't one. Buttons take
// PRESS, the switch ON or OFF, the number an integer or decimal (rounded and
// held to 0-100), the select an option's label, the text box any text
// (trimmed), up to kMaxText bytes.
struct Parsed {
    std::optional<Command> command;
    std::string error;
};
inline constexpr size_t kMaxText = 255;
Parsed ParseCommand(std::string_view key, std::string_view payload);

// The game, as the commands need it. The real one is home_assistant.cpp's;
// tests have a fake.
class GameControl {
public:
    virtual ~GameControl() = default;
    // song_pause.h's view of the song
    virtual bool Gameplay() = 0;
    virtual bool Paused() = 0;
    virtual bool PauseBusy() = 0;
    // band3's own pause menu (F4 / Escape) is up
    virtual bool PauseMenuOpen() = 0;
    virtual void Pause() = 0;
    virtual void ResumeAny() = 0;

    // the songs as the Music Library last listed them (shortname, title); may
    // be empty before the first listing
    struct Song {
        std::string shortname;
        std::string title;
    };
    virtual std::vector<Song> Songs() = 0;
    enum class Jump { kJumped, kNotInLibrary, kUnknownSong, kBusy };
    // highlights the song in the Music Library; waits for the game thread
    virtual Jump JumpTo(const std::string& shortname) = 0;

    virtual std::string ForcedVenue() = 0;
    virtual void SetSessionVenue(const std::string& value) = 0;

    virtual int Volume() = 0;
    virtual bool Muted() = 0;
    virtual void SetVolume(int percent) = 0;
    virtual void SetMuted(bool muted) = 0;

    // false when band3 can't quit yet
    virtual bool Quit() = 0;
};

// Takes the broker's messages one at a time, runs what can run, and reports
// each outcome. Pause and Resume report "pausing"/"resuming" first and their
// end later, from Poll, once the song is seen paused or resumed or the presses
// give up. Not thread safe: home_assistant.cpp's command thread owns it.
class CommandHandler {
public:
    using Clock = std::chrono::steady_clock;
    // how long Pause and Resume may take before they're called failed
    static constexpr std::chrono::seconds kSettleLimit{3};

    struct Config {
        std::string id;         // the PC's, as in band3/<id>
        bool quit = false;      // ha_commands_quit
        // each outcome, as it's known
        std::function<void(const Outcome&)> report;
        // a line for the log (without "ha: ")
        std::function<void(const std::string&, bool warning)> log;
    };

    CommandHandler(Config config, GameControl& game);

    // one PUBLISH from the subscription
    void Receive(const std::string& topic, const std::string& payload, bool retain,
                 Clock::time_point now);
    // time passing: a Pause or Resume under way may have ended
    void Poll(Clock::time_point now);
    // the text Song was last given, for its entity's state
    const std::string& SongAsked() const { return song_asked_; }
    // the broker refused the subscription: said once until it's granted again
    void SubscriptionRefused();
    void SubscriptionGranted() { refused_said_ = false; }

private:
    void Run(const Command& command, const Outcome& base, Clock::time_point now);
    void Finish(Outcome outcome);
    std::string FindSong(const std::string& name, std::string& error);

    Config config_;
    GameControl& game_;
    std::string song_asked_;
    // a Pause or Resume waiting for the song: its outcome so far, and until when
    struct Pending {
        Outcome outcome;
        bool pause = true;
        Clock::time_point until;
    };
    std::optional<Pending> pending_;
    // per command, the failure logged last, so one said again isn't logged again
    std::map<std::string, std::string> last_failure_;
    // topics whose retained message was said to be ignored
    std::map<std::string, bool> retained_said_;
    bool unknown_said_ = false;
    bool refused_said_ = false;
};

}  // namespace band3::ha
