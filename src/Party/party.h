#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include "party_screen.h"

// The party queue as the game runs it (party_queue.h has the queue, party_api.h
// what the pages say to it, menu_lock.h host mode's hold on the menus). While
// party_queue is on, the web server's address opens the guests' page, /host
// the host's and /board one for a TV; a thread here follows the game, reads
// its songs, saves the queue to party_queue.json in the user data folder, so a
// restart keeps it, and starts songs for the host. Any thread.

namespace band3::party_queue {

// `config_path` is band3.toml, for the PIN made when party_host_pin is empty
void Start(const std::filesystem::path& config_path);
// saves, and lets the instruments have the menus back
void Stop();

// party_queue is on, with the web server there to serve it
bool On();

// POST /party/api's reply. `online`: a guest's, by way of band3's server.
std::string Api(std::string_view body, const std::string& client, bool online = false);
// GET /party/songs'
std::shared_ptr<const std::string> SongsJson();
// GET /party/qr.svg's: the guests' page's address as a QR code, online while
// that works (party_relay.h); empty when no phone can reach it
std::string QrSvg();

// what the game's screen shows now, for party_screen_dialog.h; null for nothing
std::shared_ptr<const ScreenInfo> Screen();

}  // namespace band3::party_queue
