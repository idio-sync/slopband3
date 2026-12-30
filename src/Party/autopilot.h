#pragma once
#include <chrono>
#include <optional>
#include <string>
#include <string_view>

// Starts the queue's next song without anyone at the controls: from a song's
// results or the main menu to the Music Library, then the song highlighted,
// checked and picked, up to choosing parts. It presses green as the players would, only on
// screens it knows and never on a song it hasn't seen highlighted: with the
// list filtered, the game's jump lands on Random Song instead. Anything else
// stops it and says why, for the host's remote to sort out. Apart from the
// game so it can be unit tested; party.cpp gives it the game. Not thread safe.

namespace band3::party_queue {

class Autopilot {
public:
    using Clock = std::chrono::steady_clock;

    // what it needs of the game
    class Game {
    public:
        virtual ~Game() = default;
        enum class Select {
            kHighlighted,   // the song is the one green would pick
            kNotInLibrary,  // the song list isn't up (yet)
            kUnknownSong,
            kHidden,  // the list as it's filtered or sorted doesn't have it
            kSetlist,  // a setlist is being made, which green would add it to
            kBusy,     // no answer yet: ask again
        };
        virtual Select SelectSong(const std::string& shortname) = 0;
        // from the main menu, as its Choose Songs does; not at once
        virtual void OpenLibrary() = 0;
        // green, as the first player connected; false with none
        virtual bool PressGreen() = 0;
    };

    struct View {
        std::string screen;
        bool in_game = false;
    };

    // Both replace what it was doing. `song` empty only goes to the library.
    void Start(std::string song, Clock::time_point now);
    void Cancel(std::string why = {});
    void Tick(const View& view, Game& game, Clock::time_point now);

    bool Busy() const { return step_ != Step::kIdle; }
    const std::string& Song() const { return song_; }
    // what it's doing, or why the last start failed, until the game's screen changes
    const std::string& Message() const { return message_; }
    bool Failed() const { return failed_; }
    // it failed because of the song, not the game or a controller
    bool SongsFault() const { return failed_ && songs_fault_; }

    // a song's results and what the game shows after them, which green leaves
    static bool AfterSong(std::string_view screen);

private:
    enum class Step { kIdle, kToLibrary, kSelect, kCheck, kPicked };
    void Go(Step step, Clock::time_point now) { step_ = step, since_ = now; }
    void Fail(std::string why, bool songs_fault = false);
    void Done();

    Step step_ = Step::kIdle;
    std::string song_;
    std::string message_;
    bool failed_ = false;
    bool songs_fault_ = false;
    bool was_after_song_ = false;  // on its way out of the results
    bool opening_ = false;         // on its way from the main menu
    std::string failed_screen_;    // the first with a name since it failed
    int tries_ = 0;
    Clock::time_point since_{};     // the step began
    Clock::time_point started_{};   // Start
    std::optional<Clock::time_point> pressed_;
    std::optional<Clock::time_point> library_since_;
};

}  // namespace band3::party_queue
