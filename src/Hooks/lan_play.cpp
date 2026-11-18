#include "src/Net/lan_play.h"
#include <rex/logging.h>
#include <algorithm>
#include <optional>
#include <string>
#include "src/Content/profiles.h"
#include "src/Hooks/band_size.h"
#include "src/Net/liveless_join.h"
#include "src/Net/liveless_rooms_client.h"
#include "src/Net/online_hooks.h"
#include "src/Render/native_view.h"
#include "src/settings.h"

// LAN Play's game side (src/Net/lan_play.h): what the game says of itself for
// its announcement (online, a song playing, the band's size, player 1's name,
// the port it plays on), and the join from the LAN list, which is Liveless's
// own, as Rooms' is: an invite to the host's game, the game going online first
// if it isn't.

namespace band3::lan {

GameInfo CurrentGameInfo() {
    GameInfo game;
    game.online = liveless_join::GameOnline();
    game.in_song = render::InSong();
    // 0 until band_size's first count, half a second after LAN Play starts
    game.players = static_cast<uint8_t>(std::clamp(band_size::Players(), 0, 4));
    game.max_players = 4;
    auto& profiles = profiles::Live();
    const std::optional<profiles::Profile> player1 =
        profiles.IsStarted() ? profiles.OnPad(0) : std::nullopt;
    game.name = player1 ? player1->name : settings::Username();
    game.liveless_port = online::LivelessPort();
    return game;
}

std::string Join(uint64_t session) {
    const std::optional<HostEntry> host = FindHost(session);
    if (!host) return "that game isn't on the LAN any more";
    // a join ends in an invite, which the game only takes while it's online
    if (!liveless_join::GameOnline()) {
        if (std::string error = online::GoOnline(); !error.empty()) return error;
    }
    liveless_join::ClearError();
    const uint16_t port = host->announcement.liveless_port;
    REXLOG_INFO("lan: joining {} at {}:{}", host->announcement.name, rooms::Ipv4Text(host->address),
                port);
    if (std::string error = liveless_join::Join(host->address, port, "lan"); !error.empty()) {
        return error;
    }
    NoteLanJoin(host->address);
    return {};
}

}  // namespace band3::lan
