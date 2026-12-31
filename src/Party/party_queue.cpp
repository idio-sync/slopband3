#include "party_queue.h"
#include <algorithm>
#include <map>
#include "src/Net/http_request.h"
#include "src/Net/json.h"

namespace band3::party_queue {

namespace {

constexpr std::string_view kNames[kParts] = {"guitar", "bass", "drums", "keys", "vocals", "harm2", "harm3"};
constexpr std::string_view kSpoken[kParts] = {"guitar", "bass",   "drums",    "keys",
                                              "vocals", "harmony 2", "harmony 3"};

constexpr std::string_view kDifficulties[] = {"easy", "medium", "hard", "expert"};

std::string_view Spoken(Part part) { return kSpoken[static_cast<size_t>(part)]; }

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

const char* Bool(bool b) { return b ? "true" : "false"; }

std::string SongJson(const Song& s) {
    return "\"song\":" + http::JsonString(s.shortname) + ",\"title\":" + http::JsonString(s.title) +
           ",\"artist\":" + http::JsonString(s.artist) + ",\"length_ms\":" + std::to_string(s.length_ms) +
           ",\"parts\":" + std::to_string(s.parts);
}

std::string EntryJson(const Entry& e) {
    std::string out = "{\"id\":" + std::to_string(e.id) + ",\"by\":" + std::to_string(e.by) + "," +
                      SongJson(e.song) + ",\"played_at\":" + std::to_string(e.played_at) + ",\"slots\":[";
    for (size_t i = 0; i < kParts; i++) {
        if (i) out += ',';
        // the host's choices negative
        out += std::to_string(e.slots[i].by_host ? -e.slots[i].guest : e.slots[i].guest);
    }
    out += "],\"difficulty\":[";
    for (size_t i = 0; i < kParts; i++) out += (i ? "," : "") + std::to_string(e.slots[i].difficulty);
    return out + "],\"moved\":" + Bool(e.moved) + "}";
}

int Int(const json::Value& v, int fallback = 0) {
    const double d = v.Number(fallback);
    return d >= -2e9 && d <= 2e9 ? static_cast<int>(d) : fallback;
}
int64_t Int64(const json::Value& v) {
    const double d = v.Number(0);
    return d >= -9e15 && d <= 9e15 ? static_cast<int64_t>(d) : 0;
}

// each part's; what isn't one is none (saves from before there were any)
template <typename Set>
void ReadDifficulties(const json::Value& v, const Set& set) {
    const auto& items = v.Items();
    for (size_t i = 0; i < kParts && i < items.size(); i++) {
        const int d = Int(items[i], kNoDifficulty);
        set(i, static_cast<int8_t>(d >= 0 && d <= 3 ? d : kNoDifficulty));
    }
}

Entry ReadEntry(const json::Value& v) {
    Entry e;
    e.id = Int(v["id"]);
    e.by = Int(v["by"]);
    e.song.shortname = v["song"].Text();
    e.song.title = v["title"].Text();
    e.song.artist = v["artist"].Text();
    e.song.length_ms = Int(v["length_ms"]);
    e.song.parts = static_cast<uint8_t>(Int(v["parts"]) & kAllParts);
    e.played_at = Int64(v["played_at"]);
    e.moved = v["moved"].Bool();
    const auto& slots = v["slots"].Items();
    for (size_t i = 0; i < kParts && i < slots.size(); i++) {
        const int guest = Int(slots[i]);
        e.slots[i] = {guest < 0 ? -guest : guest, guest < 0};
    }
    ReadDifficulties(v["difficulty"], [&](size_t i, int8_t d) { e.slots[i].difficulty = d; });
    return e;
}

}  // namespace

std::string_view PartName(Part part) { return kNames[static_cast<size_t>(part)]; }

std::optional<Part> PartFromName(std::string_view name) {
    for (size_t i = 0; i < kParts; i++) {
        if (kNames[i] == name) return static_cast<Part>(i);
    }
    return std::nullopt;
}

std::string_view DifficultyName(int difficulty) {
    return difficulty >= 0 && difficulty <= 3 ? kDifficulties[difficulty] : std::string_view();
}

int DifficultyFromName(std::string_view name) {
    for (int i = 0; i < 4; i++) {
        if (kDifficulties[i] == name) return i;
    }
    return kNoDifficulty;
}

// ---- guests

std::string Queue::CleanName(std::string_view name, size_t max) {
    std::string out;
    for (const char c : http::ToUtf8(name)) {
        const auto byte = static_cast<uint8_t>(c);
        if (byte <= 0x20 || byte == 0x7F) {
            // runs of spaces and control characters become one space
            if (!out.empty() && out.back() != ' ') out += ' ';
        } else {
            out += c;
        }
    }
    if (out.size() > max) {
        size_t end = max;
        while (end > 0 && (static_cast<uint8_t>(out[end]) & 0xC0) == 0x80) end--;
        out.resize(end);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void Queue::Accept(int guest) {
    for (Guest& g : guests_) {
        if (!g.waiting || (guest && g.id != guest)) continue;
        g.waiting = false;
        Touch();
    }
}

std::string Queue::Join(std::string_view name, const std::string& token, const std::string& client, int& id,
                        bool waits) {
    const std::string clean = CleanName(name);
    if (clean.empty()) return "Enter a name first";
    size_t here = 0;
    for (const Guest& g : guests_) {
        if (client.empty() || g.client != client) continue;
        if (g.blocked) return "The host removed you from the queue";
        here++;
    }
    for (Guest& g : guests_) {
        if (Lower(g.name) != Lower(clean)) continue;
        if (token.empty()) return "Someone is already called " + g.name + ". Try another name";
        if (g.blocked || (!g.token.empty() && g.client != client)) {
            return "Someone is already called " + g.name +
                   ". Try another name, or if that's you, ask the host to let you back in";
        }
        g.token = token;
        g.client = client;
        id = g.id;
        Touch();
        return {};
    }
    if (!client.empty() && here >= kMaxNamesFrom) return "This phone has too many names. Use one of them";
    if (guests_.size() >= kMaxGuests) return "The guest list is full. Ask the host";
    Guest guest;
    guest.id = next_guest_++;
    guest.name = clean;
    guest.token = token;
    guest.client = client;
    guest.waiting = waits;
    id = guest.id;
    guests_.push_back(std::move(guest));
    Touch();
    return {};
}

std::string Queue::Rename(int guest, std::string_view name) {
    Guest* g = Find(guest);
    if (!g) return "No such guest";
    const std::string clean = CleanName(name);
    if (clean.empty()) return "Enter a name first";
    for (const Guest& other : guests_) {
        if (other.id != guest && Lower(other.name) == Lower(clean)) {
            return "Someone is already called " + other.name + ". Try another name";
        }
    }
    g->name = clean;
    Touch();
    return {};
}

void Queue::Release(int guest) {
    Guest* g = Find(guest);
    if (!g || g->token.empty()) return;
    g->token.clear();
    g->client.clear();
    Touch();
}

void Queue::SetClient(int guest, const std::string& client) {
    Guest* g = Find(guest);
    if (!g || g->client == client) return;
    g->client = client;
    Touch();
}

Guest* Queue::Find(int id) {
    for (Guest& g : guests_) {
        if (g.id == id) return &g;
    }
    return nullptr;
}
const Guest* Queue::Find(int id) const { return const_cast<Queue*>(this)->Find(id); }

const Guest* Queue::ByToken(std::string_view token) const {
    if (token.empty()) return nullptr;
    for (const Guest& g : guests_) {
        if (g.token == token) return &g;
    }
    return nullptr;
}

void Queue::SetBlocked(int guest, bool blocked) {
    Guest* g = Find(guest);
    if (!g) return;
    g->blocked = blocked;
    if (blocked) {
        std::vector<int> theirs;
        for (Entry& e : entries_) {
            if (e.by == guest) theirs.push_back(e.id);
            for (Slot& s : e.slots) {
                if (s.guest == guest) s = {};
            }
        }
        for (const int id : theirs) Remove(id, 0, true);
    }
    Touch();
}

void Queue::ClearNotes(int guest) {
    Guest* g = Find(guest);
    if (!g || g->notes.empty()) return;
    g->notes.clear();
    Touch();
}

void Queue::Note(int guest, std::string text) {
    Guest* g = Find(guest);
    // nobody's phone to show it on
    if (!g || g->token.empty()) return;
    g->notes.push_back(std::move(text));
    if (g->notes.size() > kMaxNotes) g->notes.erase(g->notes.begin());
}

// ---- the queue

Entry* Queue::Mutable(int entry) {
    for (Entry& e : entries_) {
        if (e.id == entry) return &e;
    }
    return nullptr;
}
const Entry* Queue::Get(int entry) const { return const_cast<Queue*>(this)->Mutable(entry); }

int Queue::FindSong(std::string_view shortname) const {
    for (const int id : Order()) {
        if (Get(id)->song.shortname == shortname) return id;
    }
    return 0;
}

std::string Queue::Add(int by, const Song& song, const std::vector<Part>& parts, bool host, int* id) {
    if (by != 0 && !Find(by)) return "No such guest";
    if (song.shortname.empty()) return "No such song";
    if (entries_.size() >= kMaxEntries) return "The queue is full";
    if (!host) {
        if (!rules.open) return "The host has closed the queue";
        if (FindSong(song.shortname)) return "That song is already in the queue";
        if (!rules.repeats) {
            const auto played = [&](const Entry& e) { return e.song.shortname == song.shortname; };
            if ((current_ && played(*current_)) || std::ranges::any_of(history_, played)) {
                return "That song has already been played";
            }
        }
        if (rules.max_requests > 0) {
            const auto waiting = std::ranges::count_if(entries_, [&](const Entry& e) { return e.by == by; });
            if (waiting >= rules.max_requests) {
                return "You have " + std::to_string(waiting) + (waiting == 1 ? " song" : " songs") +
                       " in the queue. Add another after one plays";
            }
        }
    }
    Entry entry;
    entry.id = next_entry_++;
    entry.by = by;
    entry.song = song;
    entries_.push_back(entry);
    // the song stays in even if a part can't be had: say why
    std::string problem;
    if (by != 0) {
        for (const Part part : parts) {
            const std::string why = SignUp(entry.id, part, by, host);
            if (problem.empty()) problem = why;
        }
    }
    if (!problem.empty()) {
        // nothing half done
        entries_.pop_back();
        return problem;
    }
    if (id) *id = entry.id;
    Touch();
    return {};
}

std::string Queue::Remove(int entry, int guest, bool host) {
    const Entry* e = Get(entry);
    if (!e) return "That song is no longer in the queue";
    if (!host && e->by != guest) return "Only the host or whoever added it can remove it";
    for (const Slot& s : e->slots) {
        if (s.guest != 0 && s.guest != guest) Note(s.guest, e->song.title + " was removed from the queue");
    }
    if (host && e->by != 0 && e->by != guest &&
        std::ranges::none_of(e->slots, [&](const Slot& s) { return s.guest == e->by; })) {
        Note(e->by, e->song.title + " was removed from the queue");
    }
    std::erase(pinned_, entry);
    std::erase_if(entries_, [&](const Entry& x) { return x.id == entry; });
    Touch();
    return {};
}

int Queue::PlayersOn(const Entry& entry) const {
    int players = 0;
    bool vocals = false;
    for (size_t i = 0; i < kParts; i++) {
        if (!entry.slots[i].guest) continue;
        if (IsVocals(static_cast<Part>(i))) vocals = true;
        else players++;
    }
    return players + (vocals ? 1 : 0);
}

// how many songs before `entry` (and the one playing) `guest` is on `part`'s
// instrument for
int Queue::SignUpsBefore(int guest, Part part, int entry, const std::vector<int>& order) const {
    const auto on = [&](const Entry& e) {
        for (size_t i = 0; i < kParts; i++) {
            const Part p = static_cast<Part>(i);
            if ((p == part || (IsVocals(p) && IsVocals(part))) && e.slots[i].guest == guest) return 1;
        }
        return 0;
    };
    int count = current_ ? on(*current_) : 0;
    for (const int id : order) {
        if (id == entry) break;
        count += on(*Get(id));
    }
    return count;
}

bool Queue::Yields(int entry, Part part, int to) const {
    const Entry* e = Get(entry);
    if (!e || !rules.fair) return false;
    const Slot& slot = e->At(part);
    if (!slot.guest || slot.guest == to || slot.by_host || slot.guest == e->by) return false;
    const std::vector<int> order = Order();
    if (!order.empty() && order.front() == entry) return false;
    const int theirs = SignUpsBefore(slot.guest, part, entry, order);
    return theirs >= std::max(1, rules.max_signups) && SignUpsBefore(to, part, entry, order) < theirs;
}

std::vector<std::array<bool, kParts>> Queue::Yielding(int to, const std::vector<int>& order) const {
    std::vector<std::array<bool, kParts>> out(order.size());
    if (!rules.fair || !to) return out;
    // SignUpsBefore for everyone, counted along the order
    std::map<std::pair<int, size_t>, int> before;
    const auto kind = [](size_t part) {
        return IsVocals(static_cast<Part>(part)) ? static_cast<size_t>(Part::kVocals) : part;
    };
    const auto count = [&](const Entry& e) {
        std::map<std::pair<int, size_t>, int> on;
        for (size_t i = 0; i < kParts; i++) {
            if (e.slots[i].guest) on[{e.slots[i].guest, kind(i)}] = 1;
        }
        for (const auto& [key, one] : on) before[key] += one;
    };
    const auto of = [&](int guest, size_t part) {
        const auto it = before.find({guest, kind(part)});
        return it == before.end() ? 0 : it->second;
    };
    if (current_) count(*current_);
    for (size_t n = 0; n < order.size(); n++) {
        const Entry* e = Get(order[n]);
        if (!e) continue;
        for (size_t i = 0; n > 0 && i < kParts; i++) {
            const Slot& slot = e->slots[i];
            if (!slot.guest || slot.guest == to || slot.by_host || slot.guest == e->by) continue;
            const int theirs = of(slot.guest, i);
            out[n][i] = theirs >= std::max(1, rules.max_signups) && of(to, i) < theirs;
        }
        count(*e);
    }
    return out;
}

void Queue::Release(Entry& entry, Part part, const std::string& note) {
    Slot& slot = entry.At(part);
    if (slot.guest && !note.empty()) Note(slot.guest, note);
    slot = {};
}

void Queue::SetDifficulty(int guest, Part part, int difficulty) {
    Guest* g = Find(guest);
    if (!g || difficulty < 0 || difficulty > 3) return;
    for (size_t i = 0; i < kParts; i++) {
        const Part p = static_cast<Part>(i);
        if (p == part || (IsVocals(p) && IsVocals(part))) g->difficulty[i] = static_cast<int8_t>(difficulty);
    }
    Touch();
}

std::string Queue::SignUp(int entry, Part part, int guest, bool host) {
    Entry* e = Mutable(entry);
    const Guest* g = Find(guest);
    if (!e) return "That song is no longer in the queue";
    if (!g) return "No such guest";
    if (!(e->song.parts & Bit(part))) return e->song.title + " has no " + std::string(Spoken(part)) + " part";
    if (!host) {
        if (!rules.open) return "The host has closed the queue";
        if (!(rules.parts & Bit(part))) return "The host has turned off " + std::string(Spoken(part));
    }
    Slot& slot = e->At(part);
    if (slot.guest == guest) {
        slot.by_host = slot.by_host || host;
        slot.difficulty = g->difficulty[static_cast<size_t>(part)];
        Touch();
        return {};
    }
    if (slot.guest && !host && !Yields(entry, part, guest)) {
        const Guest* holder = Find(slot.guest);
        return (holder ? holder->name : std::string("Someone")) + " has " + std::string(Spoken(part)) +
               " on that song";
    }
    // one instrument each, and singing along with it is fine: signing up for
    // another of the same sort moves you
    std::optional<Part> from;
    for (size_t i = 0; i < kParts; i++) {
        const Part p = static_cast<Part>(i);
        if (e->slots[i].guest == guest && IsVocals(p) == IsVocals(part)) from = p;
    }
    // the band's room, as it would be after the move
    Entry after = *e;
    if (from) after.At(*from) = {};
    after.At(part) = {guest, host};
    if (PlayersOn(after) > rules.max_players) {
        return "The band is full. Up to " + std::to_string(rules.max_players) + " can play at once";
    }
    if (slot.guest) {
        Release(*e, part,
                host ? "The host gave " + std::string(Spoken(part)) + " on " + e->song.title + " to " + g->name
                     : g->name + " took " + std::string(Spoken(part)) + " on " + e->song.title +
                           " because you already have it on an earlier song");
    }
    if (from) e->At(*from) = {};
    e->At(part) = {guest, host, g->difficulty[static_cast<size_t>(part)]};
    Touch();
    return {};
}

std::string Queue::Leave(int entry, Part part, int guest, bool host) {
    Entry* e = Mutable(entry);
    if (!e) return "That song is no longer in the queue";
    Slot& slot = e->At(part);
    if (!slot.guest) return {};
    if (!host && slot.guest != guest) return "Someone else has that spot";
    Release(*e, part,
            host ? "The host took you off " + std::string(Spoken(part)) + " on " + e->song.title : std::string());
    Touch();
    return {};
}

std::vector<int> Queue::Order() const {
    std::vector<int> out = pinned_;
    out.reserve(entries_.size());
    // whose turn it is, as if each song played in turn
    std::map<int, int64_t> last{{0, host_turn_}};
    for (const Guest& g : guests_) last[g.id] = g.last_turn;
    struct Waiting {
        int id;
        int64_t* last;
    };
    std::vector<Waiting> rest;
    std::vector<int> aside;
    for (const Entry& e : entries_) {
        if (!e.aside.empty()) aside.push_back(e.id);
        else if (!Pinned(e.id)) rest.push_back({e.id, &last[e.by]});
    }
    if (rules.fair) {
        int64_t turn = turns_;
        for (const int id : pinned_) last[Get(id)->by] = ++turn;
        while (!rest.empty()) {
            // min_element's first of equals is the oldest request
            const auto next = std::ranges::min_element(rest, {}, [](const Waiting& w) { return *w.last; });
            *next->last = ++turn;
            out.push_back(next->id);
            rest.erase(next);
        }
    } else {
        for (const Waiting& w : rest) out.push_back(w.id);
    }
    out.insert(out.end(), aside.begin(), aside.end());
    return out;
}

int Queue::Next() const {
    const std::vector<int> order = Order();
    return order.empty() || !Get(order.front())->aside.empty() ? 0 : order.front();
}

void Queue::SetAside(int entry, std::string why) {
    Entry* e = Mutable(entry);
    if (!e || e->aside == why) return;
    e->aside = std::move(why);
    if (!e->aside.empty()) {
        std::erase(pinned_, entry);
        e->moved = false;
        std::vector<int> told;
        const auto tell = [&](int guest) {
            if (!guest || std::ranges::find(told, guest) != told.end()) return;
            told.push_back(guest);
            Note(guest, e->song.title + " couldn't be started, so it was skipped");
        };
        tell(e->by);
        for (const Slot& s : e->slots) tell(s.guest);
    }
    Touch();
}

std::string Queue::Move(int entry, int to) {
    Entry* e = Mutable(entry);
    if (!e) return "That song is no longer in the queue";
    e->aside.clear();
    e->moved = true;
    std::vector<int> order = Order();
    std::erase(order, entry);
    // one that was set aside is never fixed in place
    std::erase_if(order, [&](int id) { return !Get(id)->aside.empty(); });
    const size_t at = static_cast<size_t>(std::clamp<int>(to, 0, static_cast<int>(order.size())));
    order.insert(order.begin() + static_cast<std::ptrdiff_t>(at), entry);
    // it, those before it, and those placed before
    const size_t keep = std::max(at + 1, pinned_.size() + (Pinned(entry) ? 0 : 1));
    pinned_.assign(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(std::min(keep, order.size())));
    Touch();
    return {};
}

void Queue::Unpin(int entry) {
    if (Entry* e = Mutable(entry)) e->moved = false;
    if (std::erase(pinned_, entry)) Touch();
}

bool Queue::Pinned(int entry) const { return std::ranges::find(pinned_, entry) != pinned_.end(); }

void Queue::Clear() {
    entries_.clear();
    pinned_.clear();
    Touch();
}

// ---- playing

std::string Queue::Begin(int entry, int64_t now) {
    const Entry* found = Get(entry);
    if (!found) return "That song is no longer in the queue";
    Entry e = *found;
    Finish();
    std::erase(pinned_, entry);
    std::erase_if(entries_, [&](const Entry& x) { return x.id == entry; });
    turns_++;
    if (Guest* g = Find(e.by)) g->last_turn = turns_;
    else host_turn_ = turns_;
    std::vector<int> counted;
    for (const Slot& s : e.slots) {
        Guest* g = Find(s.guest);
        if (!g || std::ranges::find(counted, g->id) != counted.end()) continue;
        counted.push_back(g->id);
        g->played++;
    }
    e.played_at = now;
    current_ = std::move(e);
    // the next one is settled now
    if (pinned_.empty()) {
        if (const int next = Next()) pinned_.push_back(next);
    }
    Touch();
    return {};
}

void Queue::Finish() {
    if (!current_) return;
    history_.insert(history_.begin(), std::move(*current_));
    current_.reset();
    if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);
    Touch();
}

void Queue::ClearHistory() {
    history_.clear();
    for (Guest& g : guests_) g.last_turn = 0, g.played = 0;
    host_turn_ = 0;
    turns_ = 0;
    // whoever's on stage has had a turn
    if (current_) {
        turns_ = 1;
        if (Guest* g = Find(current_->by)) g->last_turn = 1;
        else host_turn_ = 1;
    }
    Touch();
}

std::string Queue::PlayAgain(int entry) {
    if (entries_.size() >= kMaxEntries) return "The queue is full";
    if (current_ && current_->id == entry) Finish();
    const auto it = std::ranges::find(history_, entry, &Entry::id);
    if (it == history_.end()) return "That song is no longer in the played list";
    Entry e = *it;
    history_.erase(it);
    e.played_at = 0;
    const Guest* by = Find(e.by);
    if (e.by && (!by || by->blocked)) e.by = 0;
    for (Slot& s : e.slots) {
        Guest* g = Find(s.guest);
        if (!g || g->blocked) s = {};
        else if (g->played > 0) g->played--;
    }
    const int id = e.id;
    entries_.push_back(std::move(e));
    return Move(id, 0);
}

void Queue::StartOver() {
    Queue fresh;
    fresh.rules = rules;
    // ids go on, so a page still showing the old party can't change the new one
    fresh.next_guest_ = next_guest_;
    fresh.next_entry_ = next_entry_;
    fresh.revision_ = revision_ + 1;
    *this = std::move(fresh);
}

// ---- saved between runs

std::string Queue::ToJson() const {
    std::string out = "{\"version\":1,\"next_guest\":" + std::to_string(next_guest_) +
                      ",\"next_entry\":" + std::to_string(next_entry_) + ",\"turns\":" + std::to_string(turns_) +
                      ",\"host_turn\":" + std::to_string(host_turn_);
    out += std::string(",\"rules\":{\"open\":") + Bool(rules.open) + ",\"fair\":" + Bool(rules.fair) +
           ",\"max_requests\":" + std::to_string(rules.max_requests) +
           ",\"max_signups\":" + std::to_string(rules.max_signups) + ",\"repeats\":" + Bool(rules.repeats) +
           ",\"parts\":" + std::to_string(rules.parts) + ",\"max_players\":" + std::to_string(rules.max_players) +
           ",\"approve\":" + Bool(rules.approve) + "}";
    out += ",\"guests\":[";
    for (size_t i = 0; i < guests_.size(); i++) {
        const Guest& g = guests_[i];
        if (i) out += ',';
        out += "{\"id\":" + std::to_string(g.id) + ",\"name\":" + http::JsonString(g.name) +
               ",\"token\":" + http::JsonString(g.token) + ",\"client\":" + http::JsonString(g.client) +
               ",\"last_turn\":" + std::to_string(g.last_turn) + ",\"played\":" + std::to_string(g.played) +
               ",\"blocked\":" + Bool(g.blocked) + ",\"waiting\":" + Bool(g.waiting) + ",\"difficulty\":[";
        for (size_t p = 0; p < kParts; p++) out += (p ? "," : "") + std::to_string(g.difficulty[p]);
        out += "]}";
    }
    const auto entries = [&](std::string_view key, const std::vector<Entry>& list) {
        out += "],\"" + std::string(key) + "\":[";
        for (size_t i = 0; i < list.size(); i++) out += (i ? "," : "") + EntryJson(list[i]);
    };
    entries("queue", entries_);
    entries("history", history_);
    out += "],\"pinned\":[";
    for (size_t i = 0; i < pinned_.size(); i++) out += (i ? "," : "") + std::to_string(pinned_[i]);
    return out + "],\"current\":" + (current_ ? EntryJson(*current_) : std::string("null")) + "}";
}

bool Queue::FromJson(std::string_view text) {
    const auto v = json::Parse(text);
    if (!v || Int((*v)["version"]) != 1) return false;
    Queue q;
    const json::Value& r = (*v)["rules"];
    q.rules.open = r["open"].Bool(true);
    q.rules.fair = r["fair"].Bool(true);
    q.rules.max_requests = std::clamp(Int(r["max_requests"], 3), 0, 99);
    q.rules.max_signups = std::clamp(Int(r["max_signups"], 1), 1, 99);
    q.rules.repeats = r["repeats"].Bool(true);
    q.rules.parts = static_cast<uint8_t>(Int(r["parts"], kAllParts) & kAllParts);
    q.rules.max_players = std::clamp(Int(r["max_players"], 4), 1, 4);
    q.rules.approve = r["approve"].Bool();
    q.turns_ = Int64((*v)["turns"]);
    q.host_turn_ = Int64((*v)["host_turn"]);
    int top_guest = 0, top_entry = 0;
    for (const json::Value& g : (*v)["guests"].Items()) {
        Guest guest;
        guest.id = Int(g["id"]);
        guest.name = g["name"].Text();
        guest.token = g["token"].Text();
        guest.client = g["client"].Text();
        guest.last_turn = Int64(g["last_turn"]);
        guest.played = Int(g["played"]);
        guest.blocked = g["blocked"].Bool();
        guest.waiting = g["waiting"].Bool();
        ReadDifficulties(g["difficulty"], [&](size_t i, int8_t d) { guest.difficulty[i] = d; });
        if (guest.id <= 0 || guest.name.empty() || q.Find(guest.id)) continue;
        top_guest = std::max(top_guest, guest.id);
        q.guests_.push_back(std::move(guest));
    }
    const auto take = [&](const json::Value& value, std::vector<Entry>& into) {
        Entry e = ReadEntry(value);
        if (e.id <= 0 || e.song.shortname.empty()) return;
        if (!q.Find(e.by)) e.by = 0;
        for (Slot& s : e.slots) {
            if (!q.Find(s.guest)) s = {};
        }
        top_entry = std::max(top_entry, e.id);
        into.push_back(std::move(e));
    };
    for (const json::Value& e : (*v)["queue"].Items()) take(e, q.entries_);
    for (const json::Value& e : (*v)["history"].Items()) take(e, q.history_);
    if ((*v)["current"].IsObject()) {
        std::vector<Entry> one;
        take((*v)["current"], one);
        if (!one.empty()) q.current_ = one.front();
    }
    for (const json::Value& p : (*v)["pinned"].Items()) {
        if (q.Get(Int(p)) && !q.Pinned(Int(p))) q.pinned_.push_back(Int(p));
    }
    q.next_guest_ = std::max(Int((*v)["next_guest"], 1), top_guest + 1);
    q.next_entry_ = std::max(Int((*v)["next_entry"], 1), top_entry + 1);
    q.revision_ = revision_ + 1;
    *this = std::move(q);
    return true;
}

}  // namespace band3::party_queue
