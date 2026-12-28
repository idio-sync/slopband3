// The profiles players sign in with, as on an Xbox 360, and which controller
// each is signed in on.
//
// The SDK has one profile (XUID B13EBABEBABEBABE, "User") on controller 0 and
// answers every user call for controllers 1-3 with "no such user", so players
// 2-4 could only be guests. RB3 itself handles four signed-in profiles: on
// XN_SYS_SIGNINCHANGED, PlatformMgr::UpdateSigninState reads each pad's XUID
// again, and ProfileMgr and SaveLoadManager drop the pad's profile and load
// the save of the new XUID (rb3-xenon, PlatformMgr_Xbox.cpp, ProfileMgr.cpp,
// SaveLoadManager.cpp). band3 keeps the list here, and its XAM overrides
// (src/Hooks/profile_xam.cpp) answer the game from it.
//
// The list is <user data>/profiles.toml. The first profile keeps the SDK's
// XUID, so the saves from before there were profiles stay where they are
// (<user data>/<XUID>/45410914/...). A profile is signed in on one pad at
// most, and pad 0 starts with the profile used last; a disconnected
// controller keeps its profile, as on a 360.

#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace band3::profiles {

// the SDK's own profile, the first one
inline constexpr uint64_t kSdkXuid = 0xB13EBABEBABEBABEull;
// a guest's XUID has these (PlatformMgr::IsGuestOnlineID): never a profile's
inline constexpr uint64_t kGuestBits = 0x00C0000000000000ull;
// a gamertag's buffer is 16 with its terminator
inline constexpr size_t kMaxNameLength = 15;
inline constexpr int kPads = 4;
// the system notifications the game listens for (XNotifyGetNext)
inline constexpr uint32_t kXnSysUi = 0x00000009;
inline constexpr uint32_t kXnSysSigninChanged = 0x0000000A;

struct Profile {
    uint64_t xuid = 0;
    std::string name;
    bool operator==(const Profile&) const = default;
};

struct Store {
    std::vector<Profile> profiles;
    // the one pad 0 starts with
    uint64_t last_used = kSdkXuid;
};

// sixteen upper-case hex digits, as the SDK names a profile's folder
std::string XuidText(uint64_t xuid);
std::optional<uint64_t> ParseXuid(std::string_view text);
// "" or why `name` can't be a profile's: 1-15 letters, digits and spaces, no
// space first or last, no other profile's (ignoring case) but `except`'s
std::string CheckName(std::string_view name, const Store& store, uint64_t except = 0);
// a XUID no profile has, without the guest bits, from `random`'s numbers
uint64_t NewXuid(const Store& store, const std::function<uint64_t()>& random);
const Profile* Find(const Store& store, uint64_t xuid);
// the XUIDs of the profile folders that hold Rock Band 3's content
std::vector<uint64_t> ProfileFolders(const std::filesystem::path& user_data);

// "" or why it can't be read; entries that aren't right are dropped or renamed
std::string ParseStore(std::string_view toml, Store& out);
std::string FormatStore(const Store& store);

struct LoadResult {
    Store store;
    // there was no list: made from `first_name` and the folders found
    bool created = false;
    // the list couldn't be read: kept aside (`broken`) and made again from the folders
    bool rebuilt = false;
    std::filesystem::path broken;
    std::string problem;
};
// reads <user data>/profiles.toml, or makes the list. Either way the SDK's
// profile is in it, first, and every profile folder on disk has a profile.
LoadResult LoadStore(const std::filesystem::path& user_data, std::string_view first_name,
                     std::string_view stamp);
// "" or why not; written whole (a .tmp, then renamed over the old)
std::string SaveStore(const std::filesystem::path& user_data, const Store& store);
// moves <user data>/<XUID> to save_backups/<stamp>-<XUID>; "" when done or
// when there's no folder, else why not
std::string BackUpFolder(const std::filesystem::path& user_data, uint64_t xuid,
                         std::string_view stamp);

// The list and the pads, for the game's threads and the UI's at once.
class Manager {
public:
    // told (id, data) when the game should hear of a change: XN_SYS_SIGNINCHANGED
    // with the pads signed in. Called with no lock held.
    using Notifier = std::function<void(uint32_t id, uint32_t data)>;
    void SetNotifier(Notifier notify);

    // Loads (or makes, and saves) the list for `user_data`. `started`: the game
    // runs with it, so pad 0 gets the profile used last and changes notify.
    LoadResult Open(const std::filesystem::path& user_data, std::string_view first_name,
                    std::string_view stamp, bool started);
    bool IsOpen() const;
    // opened for the running game
    bool IsStarted() const;
    std::filesystem::path UserData() const;

    Store Snapshot() const;
    // the profile on `pad`, pad 0's name as the command line set it
    std::optional<Profile> OnPad(int pad) const;
    // the pad `xuid` is signed in on, -1 for none
    int PadOf(uint64_t xuid) const;
    // bit n for pad n
    uint32_t SignedInMask() const;
    // some profile is signed in on no pad
    bool AnyFree() const;

    // each "" or why not
    std::string SignIn(int pad, uint64_t xuid);
    // signs `xuid` in on `pad` though another pad has it, signing it out there,
    // with one notice for both
    std::string Move(int pad, uint64_t xuid);
    std::string SignOut(int pad);
    std::string Create(std::string_view name, uint64_t* xuid = nullptr);
    std::string Rename(uint64_t xuid, std::string_view name);
    // not one that's signed in, nor the SDK's; its folder goes to save_backups
    std::string Delete(uint64_t xuid, std::string_view stamp);

    // the command line's username, for this session only: pad 0's name
    void SetPad0NameOverride(std::string name);
    // pad 0's name as the game started with it (online's name for the session)
    std::string StartupName() const;

    // for tests: the numbers new XUIDs are made from
    void SetRandom(std::function<uint64_t()> random);

private:
    // saves the list; "" or why not
    std::string SaveLocked();
    uint32_t MaskLocked() const;
    void Notify(uint32_t mask);

    mutable std::mutex mutex_;
    std::filesystem::path user_data_;
    bool open_ = false;
    bool started_ = false;
    Store store_;
    std::array<uint64_t, kPads> pads_{};
    std::string override_;
    std::string startup_name_;
    Notifier notify_;
    std::function<uint64_t()> random_;
};

// the process's one
Manager& Live();

}  // namespace band3::profiles
