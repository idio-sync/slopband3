#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The party queue: songs guests ask for from their phones, who plays what on
// each, and whose turn it is. This is the part apart from the game and the web
// server, so it can be unit tested; party_api.h speaks JSON to the pages, and
// party.h runs it with the game. Not thread safe.
//
// Two rules keep one guest from taking over the night (Rules::fair):
// - Songs take turns by who asked for them: next is the song whose requester
//   went longest without a turn, oldest request first among equals. Five
//   songs asked for in a row spread out as others ask for theirs.
// - A guest signed up for an instrument on several songs coming up can lose
//   the later ones to a guest signed up for it on fewer. A guest's own
//   requests, the next song and the host's choices are never taken.

namespace band3::party_queue {

enum class Part : uint8_t { kGuitar, kBass, kDrums, kKeys, kVocals, kHarm2, kHarm3 };
inline constexpr size_t kParts = 7;
// "guitar", "bass", "drums", "keys", "vocals", "harm2", "harm3"
std::string_view PartName(Part part);
std::optional<Part> PartFromName(std::string_view name);
constexpr uint8_t Bit(Part part) { return static_cast<uint8_t>(1u << static_cast<unsigned>(part)); }
inline constexpr uint8_t kAllParts = 0x7F;
// the lead and both harmonies share the band's one vocals spot
constexpr bool IsVocals(Part part) { return part >= Part::kVocals; }

// what a player means to play on; kNoDifficulty leaves the game to ask them
inline constexpr int kNoDifficulty = -1;
// "easy", "medium", "hard", "expert"; empty for kNoDifficulty
std::string_view DifficultyName(int difficulty);
int DifficultyFromName(std::string_view name);

struct Song {
    std::string shortname;
    std::string title;
    std::string artist;
    int32_t length_ms = 0;
    uint8_t parts = 0;  // Bit()s of the parts it has
};

struct Rules {
    bool open = true;       // guests can ask for songs and sign up
    bool fair = true;       // the two rules above; off, first come, first served
    int max_requests = 3;   // songs a guest can have waiting; 0 for no limit
    int max_signups = 1;    // songs of one instrument a guest is sure to keep
    bool repeats = true;    // a song already played can be asked for again
    uint8_t parts = kAllParts;  // the instruments there are to play
    int max_players = 4;    // the game's band: vocals count once however many sing
    bool approve = false;   // someone new over the internet waits for the host
};

struct Guest {
    int id = 0;
    std::string name;
    std::string token;    // the phone's secret, never sent to anyone else; empty for one the host added
    std::string client;   // the address they joined from
    int64_t last_turn = 0;  // when a song of theirs last came up (the queue's turn count); 0 never
    int played = 0;       // songs they've played on
    bool blocked = false;
    bool waiting = false;  // for the host to let them in (Rules::approve)
    // what they last chose for each instrument (the harmonies share the lead's)
    std::array<int8_t, kParts> difficulty{-1, -1, -1, -1, -1, -1, -1};
    std::vector<std::string> notes;  // what changed for them, until their phone has shown it
};

struct Slot {
    int guest = 0;  // 0 nobody
    bool by_host = false;
    int8_t difficulty = kNoDifficulty;
};

struct Entry {
    int id = 0;
    int by = 0;  // the guest who asked; 0 the host
    Song song;
    std::array<Slot, kParts> slots;
    int64_t played_at = 0;  // in the history: seconds since 1970
    bool moved = false;     // the host put it where it is
    // why the game couldn't start it: it's passed over, last in the order,
    // until the host puts it back. Not saved, so a restart tries it again.
    std::string aside;

    const Slot& At(Part part) const { return slots[static_cast<size_t>(part)]; }
    Slot& At(Part part) { return slots[static_cast<size_t>(part)]; }
};

class Queue {
public:
    static constexpr size_t kMaxEntries = 200;
    static constexpr size_t kMaxGuests = 200;
    static constexpr size_t kMaxHistory = 100;
    static constexpr size_t kMaxNotes = 5;
    // names from one address, for a phone passed around
    static constexpr size_t kMaxNamesFrom = 8;

    Rules rules;

    // Every change counts up, so the pages and the save know when to look
    uint64_t Revision() const { return revision_; }
    void Touch() { revision_++; }

    // guests. The calls that can be refused return why, or empty when done.
    // A name is trimmed and cut to kMaxName bytes; two guests can't share one.
    static constexpr size_t kMaxName = 40;
    static std::string CleanName(std::string_view name, size_t max = kMaxName);
    // From the page, a name whose guest has no phone, or that was entered at the
    // same address, is taken up again with what it has in the queue. An address
    // the host blocked someone at is refused. `waits`: someone new has to be let in.
    std::string Join(std::string_view name, const std::string& token, const std::string& client, int& id,
                     bool waits = false);
    // the host lets them in; 0 for everyone who's waiting
    void Accept(int guest);
    // the guest's phone gives up their name, for them to enter on another
    void Release(int guest);
    // where their phone is now
    void SetClient(int guest, const std::string& client);
    std::string Rename(int guest, std::string_view name);
    Guest* Find(int id);
    const Guest* Find(int id) const;
    const Guest* ByToken(std::string_view token) const;
    // blocks them (or lets them back), taking their songs and sign-ups out
    void SetBlocked(int guest, bool blocked);
    const std::vector<Guest>& Guests() const { return guests_; }
    void ClearNotes(int guest);

    // The queue. `host` leaves out the rules for guests. `parts`: what the
    // requester plays on it.
    std::string Add(int by, const Song& song, const std::vector<Part>& parts, bool host, int* id = nullptr);
    std::string Remove(int entry, int guest, bool host);
    // signs `guest` up; as the host, for anyone, over anyone
    std::string SignUp(int entry, Part part, int guest, bool host);
    // what they play this instrument on, from their next sign-up for it
    void SetDifficulty(int guest, Part part, int difficulty);
    // takes whoever's on it off; as a guest, only yourself
    std::string Leave(int entry, Part part, int guest, bool host);
    // whether someone else signed up there may take it from them (Rules::fair)
    bool Yields(int entry, Part part, int to) const;

    // Yields for every part of every entry in `order` (Order's) at once, which
    // is what a page draws
    std::vector<std::array<bool, kParts>> Yielding(int to, const std::vector<int>& order) const;

    // the entries' ids in the order they'll play, those set aside last
    std::vector<int> Order() const;
    // the first that can play; 0 for none
    int Next() const;
    // passes it over, telling whoever's on it; an empty `why` puts it back
    void SetAside(int entry, std::string why);
    const Entry* Get(int entry) const;
    size_t Size() const { return entries_.size(); }
    // the host puts a song at `to` (0 is next). It, and all before it, stay
    // where they are from then on, instead of taking turns.
    std::string Move(int entry, int to);
    // back to taking turns
    void Unpin(int entry);
    bool Pinned(int entry) const;
    void Clear();

    // the song playing. Begin takes it out of the queue; the one after it is
    // then settled, so a later request can't push in front of someone
    // getting ready.
    std::string Begin(int entry, int64_t now);
    // over: into the history
    void Finish();
    const std::optional<Entry>& Current() const { return current_; }
    // the first entry coming up with this song; 0 for none
    int FindSong(std::string_view shortname) const;

    // newest first
    const std::vector<Entry>& History() const { return history_; }
    void ClearHistory();
    // a song in the history (or the one playing) goes next again, with its
    // players: it was cut short
    std::string PlayAgain(int entry);

    // a new party: no guests, songs or history; the rules stay
    void StartOver();

    std::string ToJson() const;
    // replaces everything; false, changing nothing, for what isn't a queue
    bool FromJson(std::string_view text);

private:
    Entry* Mutable(int entry);
    int SignUpsBefore(int guest, Part part, int entry, const std::vector<int>& order) const;
    int PlayersOn(const Entry& entry) const;
    void Note(int guest, std::string text);
    void Release(Entry& entry, Part part, const std::string& note);

    std::vector<Guest> guests_;
    std::vector<Entry> entries_;  // as they were asked for
    std::vector<int> pinned_;     // entries the host placed, first in the order
    std::optional<Entry> current_;
    std::vector<Entry> history_;
    int next_guest_ = 1;
    int next_entry_ = 1;
    int64_t turns_ = 0;
    int64_t host_turn_ = 0;
    uint64_t revision_ = 1;
};

}  // namespace band3::party_queue
