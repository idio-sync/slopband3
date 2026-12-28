#include "profiles.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <random>
#include <sstream>
#include <system_error>
#include <toml++/toml.hpp>

namespace band3::profiles {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kFile = "profiles.toml";
constexpr std::string_view kTitle = "45410914";
constexpr std::string_view kDefaultName = "User";

bool SameIgnoringCase(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

bool Usable(uint64_t xuid) { return xuid != 0 && xuid != ~0ull && (xuid & kGuestBits) == 0; }

// "Profile N", N its place in the list (the SDK's profile, put first if it
// isn't there yet, counted) or the first after that no one has
std::string NumberedName(const Store& store) {
    for (size_t n = store.profiles.size() + (Find(store, kSdkXuid) ? 1 : 2);; n++) {
        std::string name = "Profile " + std::to_string(n);
        if (CheckName(name, store).empty()) return name;
    }
}

uint64_t DeviceRandom() {
    static std::mt19937_64 engine{std::random_device{}() ^ (uint64_t(std::random_device{}()) << 32)};
    return engine();
}

// the SDK's profile first, and one for each profile folder on disk
void Complete(Store& store, const fs::path& user_data, std::string_view first_name) {
    if (!Find(store, kSdkXuid)) {
        Store empty;
        std::string name(first_name);
        if (!CheckName(name, empty).empty()) name = kDefaultName;
        if (!CheckName(name, store).empty()) name = NumberedName(store);
        store.profiles.insert(store.profiles.begin(), Profile{kSdkXuid, name});
    }
    if (!user_data.empty()) {
        for (const uint64_t xuid : ProfileFolders(user_data)) {
            if (!Find(store, xuid) && Usable(xuid)) {
                store.profiles.push_back(Profile{xuid, NumberedName(store)});
            }
        }
    }
    if (!Find(store, store.last_used)) store.last_used = kSdkXuid;
}

}  // namespace

std::string XuidText(uint64_t xuid) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out(16, '0');
    for (int i = 15; i >= 0; i--) {
        out[size_t(i)] = kHex[xuid & 0xF];
        xuid >>= 4;
    }
    return out;
}

std::optional<uint64_t> ParseXuid(std::string_view text) {
    if (text.size() != 16) return std::nullopt;
    uint64_t value = 0;
    for (const char c : text) {
        int digit;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else {
            return std::nullopt;
        }
        value = (value << 4) | uint64_t(digit);
    }
    return value;
}

std::string CheckName(std::string_view name, const Store& store, uint64_t except) {
    if (name.empty()) return "A profile needs a name";
    if (name.size() > kMaxNameLength) return "A profile's name is 15 characters at most";
    for (const char c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != ' ') {
            return "A profile's name can have letters, digits and spaces";
        }
    }
    if (name.front() == ' ' || name.back() == ' ') return "A profile's name can't start or end with a space";
    for (const Profile& p : store.profiles) {
        if (p.xuid != except && SameIgnoringCase(p.name, name)) {
            return "There's a profile named " + p.name + " already";
        }
    }
    return {};
}

uint64_t NewXuid(const Store& store, const std::function<uint64_t()>& random) {
    for (;;) {
        const uint64_t xuid = random();
        if (Usable(xuid) && !Find(store, xuid)) return xuid;
    }
}

const Profile* Find(const Store& store, uint64_t xuid) {
    for (const Profile& p : store.profiles) {
        if (p.xuid == xuid) return &p;
    }
    return nullptr;
}

std::vector<uint64_t> ProfileFolders(const fs::path& user_data) {
    std::vector<uint64_t> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(user_data, ec)) {
        if (!entry.is_directory(ec)) continue;
        const auto xuid = ParseXuid(entry.path().filename().string());
        if (!xuid) continue;
        if (fs::is_directory(entry.path() / kTitle, ec)) out.push_back(*xuid);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string ParseStore(std::string_view text, Store& out) {
    out = Store{};
    toml::table table;
#if TOML_EXCEPTIONS
    try {
        table = toml::parse(text);
    } catch (const toml::parse_error& error) {
        return std::string(error.description());
    }
#else
    auto result = toml::parse(text);
    if (!result) return std::string(result.error().description());
    table = std::move(result).table();
#endif
    if (const auto* profiles = table["profile"].as_array()) {
        for (const auto& node : *profiles) {
            const auto* entry = node.as_table();
            if (!entry) continue;
            const auto xuid = ParseXuid((*entry)["xuid"].value_or(std::string()));
            if (!xuid || !Usable(*xuid) || Find(out, *xuid)) continue;
            std::string name = (*entry)["name"].value_or(std::string());
            if (!CheckName(name, out).empty()) name = NumberedName(out);
            out.profiles.push_back(Profile{*xuid, std::move(name)});
        }
    }
    if (const auto last = ParseXuid(table["last_used"].value_or(std::string()))) out.last_used = *last;
    Complete(out, {}, kDefaultName);
    return {};
}

std::string FormatStore(const Store& store) {
    std::ostringstream out;
    out << "# band3's profiles: each one's own save is in the folder named after its XUID.\n"
        << "# Edit them in band3's settings (Game > Profile).\n"
        << "last_used = \"" << XuidText(store.last_used) << "\"\n";
    for (const Profile& p : store.profiles) {
        // names are letters, digits and spaces (CheckName): nothing to escape
        out << "\n[[profile]]\nxuid = \"" << XuidText(p.xuid) << "\"\nname = \"" << p.name << "\"\n";
    }
    return out.str();
}

LoadResult LoadStore(const fs::path& user_data, std::string_view first_name, std::string_view stamp) {
    LoadResult result;
    const fs::path file = user_data / kFile;
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        result.created = true;
        Complete(result.store, user_data, first_name);
        return result;
    }
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    result.problem = in ? ParseStore(text.str(), result.store) : "it can't be opened";
    if (result.problem.empty()) {
        Complete(result.store, user_data, first_name);
        return result;
    }
    result.rebuilt = true;
    result.broken = user_data / (std::string(kFile) + ".broken-" + std::string(stamp));
    in.close();
    fs::rename(file, result.broken, ec);
    if (ec) result.broken.clear();
    result.store = Store{};
    Complete(result.store, user_data, first_name);
    return result;
}

std::string SaveStore(const fs::path& user_data, const Store& store) {
    std::error_code ec;
    fs::create_directories(user_data, ec);
    const fs::path file = user_data / kFile;
    const fs::path tmp = user_data / (std::string(kFile) + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << FormatStore(store);
        if (!out) return "can't write " + tmp.string();
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return "can't replace " + file.string();
    }
    return {};
}

std::string BackUpFolder(const fs::path& user_data, uint64_t xuid, std::string_view stamp) {
    std::error_code ec;
    const fs::path folder = user_data / XuidText(xuid);
    if (!fs::exists(folder, ec)) return {};
    const fs::path backups = user_data / "save_backups";
    fs::create_directories(backups, ec);
    const std::string base = std::string(stamp) + "-" + XuidText(xuid);
    fs::path target = backups / base;
    for (int n = 2; fs::exists(target, ec); n++) target = backups / (base + "-" + std::to_string(n));
    fs::rename(folder, target, ec);
    if (ec) return "can't move " + folder.string() + ": " + ec.message();
    return {};
}

void Manager::SetNotifier(Notifier notify) {
    std::lock_guard lock(mutex_);
    notify_ = std::move(notify);
}

void Manager::SetRandom(std::function<uint64_t()> random) {
    std::lock_guard lock(mutex_);
    random_ = std::move(random);
}

LoadResult Manager::Open(const fs::path& user_data, std::string_view first_name, std::string_view stamp,
                         bool started) {
    LoadResult result = LoadStore(user_data, first_name, stamp);
    std::lock_guard lock(mutex_);
    user_data_ = user_data;
    store_ = result.store;
    open_ = true;
    started_ = started;
    pads_ = {};
    if (started) {
        pads_[0] = store_.last_used;
        const Profile* p = Find(store_, pads_[0]);
        startup_name_ = !override_.empty() ? override_ : (p ? p->name : std::string());
    }
    if (result.created || result.rebuilt) {
        if (std::string problem = SaveLocked(); !problem.empty() && result.problem.empty()) {
            result.problem = std::move(problem);
        }
    }
    return result;
}

bool Manager::IsOpen() const {
    std::lock_guard lock(mutex_);
    return open_;
}

bool Manager::IsStarted() const {
    std::lock_guard lock(mutex_);
    return started_;
}

fs::path Manager::UserData() const {
    std::lock_guard lock(mutex_);
    return user_data_;
}

Store Manager::Snapshot() const {
    std::lock_guard lock(mutex_);
    return store_;
}

std::optional<Profile> Manager::OnPad(int pad) const {
    std::lock_guard lock(mutex_);
    if (pad < 0 || pad >= kPads || !pads_[size_t(pad)]) return std::nullopt;
    const Profile* p = Find(store_, pads_[size_t(pad)]);
    if (!p) return std::nullopt;
    Profile out = *p;
    if (pad == 0 && !override_.empty()) out.name = override_;
    return out;
}

int Manager::PadOf(uint64_t xuid) const {
    std::lock_guard lock(mutex_);
    for (int i = 0; i < kPads; i++) {
        if (xuid && pads_[size_t(i)] == xuid) return i;
    }
    return -1;
}

uint32_t Manager::SignedInMask() const {
    std::lock_guard lock(mutex_);
    return MaskLocked();
}

uint32_t Manager::MaskLocked() const {
    uint32_t mask = 0;
    for (int i = 0; i < kPads; i++) {
        if (pads_[size_t(i)]) mask |= 1u << i;
    }
    return mask;
}

bool Manager::AnyFree() const {
    std::lock_guard lock(mutex_);
    return std::any_of(store_.profiles.begin(), store_.profiles.end(), [&](const Profile& p) {
        return std::find(pads_.begin(), pads_.end(), p.xuid) == pads_.end();
    });
}

std::string Manager::SignIn(int pad, uint64_t xuid) {
    uint32_t mask = 0;
    {
        std::lock_guard lock(mutex_);
        if (!started_) return "The game isn't running";
        if (pad < 0 || pad >= kPads) return "There's no player " + std::to_string(pad + 1);
        if (!Find(store_, xuid)) return "There's no such profile";
        for (int i = 0; i < kPads; i++) {
            if (i != pad && pads_[size_t(i)] == xuid) {
                return "That profile is signed in for player " + std::to_string(i + 1);
            }
        }
        if (pads_[size_t(pad)] == xuid) return {};
        pads_[size_t(pad)] = xuid;
        if (pad == 0) {
            store_.last_used = xuid;
            SaveLocked();
        }
        mask = MaskLocked();
    }
    Notify(mask);
    return {};
}

std::string Manager::Move(int pad, uint64_t xuid) {
    uint32_t mask = 0;
    {
        std::lock_guard lock(mutex_);
        if (!started_) return "The game isn't running";
        if (pad < 0 || pad >= kPads) return "There's no player " + std::to_string(pad + 1);
        if (!Find(store_, xuid)) return "There's no such profile";
        if (pads_[size_t(pad)] == xuid) return {};
        for (auto& held : pads_) {
            if (held == xuid) held = 0;
        }
        pads_[size_t(pad)] = xuid;
        if (pad == 0) {
            store_.last_used = xuid;
            SaveLocked();
        }
        mask = MaskLocked();
    }
    Notify(mask);
    return {};
}

std::string Manager::SignOut(int pad) {
    uint32_t mask = 0;
    {
        std::lock_guard lock(mutex_);
        if (!started_) return "The game isn't running";
        if (pad < 0 || pad >= kPads) return "There's no player " + std::to_string(pad + 1);
        if (!pads_[size_t(pad)]) return {};
        pads_[size_t(pad)] = 0;
        mask = MaskLocked();
    }
    Notify(mask);
    return {};
}

std::string Manager::Create(std::string_view name, uint64_t* xuid_out) {
    std::lock_guard lock(mutex_);
    if (!open_) return "The profiles aren't loaded";
    if (std::string problem = CheckName(name, store_); !problem.empty()) return problem;
    const uint64_t xuid = NewXuid(store_, random_ ? random_ : std::function<uint64_t()>(DeviceRandom));
    store_.profiles.push_back(Profile{xuid, std::string(name)});
    if (std::string problem = SaveLocked(); !problem.empty()) {
        store_.profiles.pop_back();
        return problem;
    }
    if (xuid_out) *xuid_out = xuid;
    return {};
}

std::string Manager::Rename(uint64_t xuid, std::string_view name) {
    std::lock_guard lock(mutex_);
    auto it = std::find_if(store_.profiles.begin(), store_.profiles.end(),
                           [&](const Profile& p) { return p.xuid == xuid; });
    if (it == store_.profiles.end()) return "There's no such profile";
    if (std::string problem = CheckName(name, store_, xuid); !problem.empty()) return problem;
    std::string old = std::exchange(it->name, std::string(name));
    if (std::string problem = SaveLocked(); !problem.empty()) {
        it->name = std::move(old);
        return problem;
    }
    return {};
}

std::string Manager::Delete(uint64_t xuid, std::string_view stamp) {
    std::lock_guard lock(mutex_);
    if (xuid == kSdkXuid) return "The first profile always stays";
    auto it = std::find_if(store_.profiles.begin(), store_.profiles.end(),
                           [&](const Profile& p) { return p.xuid == xuid; });
    if (it == store_.profiles.end()) return "There's no such profile";
    if (std::find(pads_.begin(), pads_.end(), xuid) != pads_.end()) {
        return it->name + " is signed in; sign it out first";
    }
    // off the list first: a list that can't be saved leaves everything as it was
    const Store before = store_;
    store_.profiles.erase(it);
    if (store_.last_used == xuid) store_.last_used = kSdkXuid;
    if (std::string problem = SaveLocked(); !problem.empty()) {
        store_ = before;
        return problem;
    }
    return BackUpFolder(user_data_, xuid, stamp);
}

void Manager::SetPad0NameOverride(std::string name) {
    std::lock_guard lock(mutex_);
    override_ = std::move(name);
}

std::string Manager::StartupName() const {
    std::lock_guard lock(mutex_);
    return startup_name_;
}

std::string Manager::SaveLocked() { return SaveStore(user_data_, store_); }

void Manager::Notify(uint32_t mask) {
    Notifier notify;
    {
        std::lock_guard lock(mutex_);
        notify = notify_;
    }
    if (notify) notify(kXnSysSigninChanged, mask);
}

Manager& Live() {
    static Manager manager;
    return manager;
}

}  // namespace band3::profiles
