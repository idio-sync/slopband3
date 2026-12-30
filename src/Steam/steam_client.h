#pragma once
#include <filesystem>
#include <optional>
#include <cstdint>

// The Steam on this PC, asked of the system: where it is, whether it runs, and
// closing and starting it. Windows and Linux; none is ever found on a Mac.

namespace band3::steam {

struct Client {
    // its folder, with config and userdata in it
    std::filesystem::path root;
    // what starts it
    std::filesystem::path program;
};
// nullopt when it isn't installed. Not Linux's Flatpak or Snap ones, which
// can't start a program outside their own box
std::optional<Client> FindClient();

// the account signed in to the Steam running now; 0 when that can't be told
uint32_t SignedInAccount();

bool ClientRunning();
// asks Steam to close, as its own Exit does; it's still running for a while
// after. False when it couldn't be asked.
bool CloseClient(const Client& client);
// starts it, and doesn't wait for it. False when it couldn't be started.
bool StartClient(const Client& client);

// this band3 was started from Steam, so closing Steam could close it
bool StartedFromSteam();
// in Steam's Game Mode (a Steam Deck's), whose Steam can't be closed
bool InGameMode();

}
