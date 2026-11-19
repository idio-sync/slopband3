#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace band3::online {

// The UDP port RB3 plays online on, as RB3Enhanced's Liveless has it.
inline constexpr uint16_t kGamePort = 9103;

// Whether RB3 asking Quazal for `host` means Rock Central: one of Harmonix's
// *.hmxservices.com servers, or the stand-in address Quazal logs into when it
// bypasses the Xbox Live secure gateway. RB3Enhanced sends both to GoCentral.
bool IsRockCentralHost(std::string_view host);

// Whether `username` can be a player's GoCentral account. GoCentral knows an
// Xbox player by gamertag alone, so a blank one, or the "User" every profile
// here starts as (band3_config.ini's too), would be everyone's account.
bool IsOwnAccountName(std::string_view username);

struct Endpoint {
    std::string host;
    uint16_t port;
};

// "host" or "host:port" (a name or an IPv4 address), with `default_port`
// when it has none; nothing if it's blank or the port isn't 1-65535.
std::optional<Endpoint> ParseEndpoint(std::string_view text, uint16_t default_port);

// liveless_connect's game to join. Without a port, one on this PC (127.0.0.1,
// localhost: hosting) is this game, on `own_port`, and another player's is on
// RB3Enhanced's 9103.
std::optional<Endpoint> ParseJoinAddress(std::string_view text, uint16_t own_port);

// A dotted IPv4 address (four numbers 0-255), network order; nothing for a
// host name or anything else.
std::optional<uint32_t> ParseIpv4(std::string_view text);

// Whether liveless_connect's game, `host`:`port`, is this one: on this game's
// own port (liveless_port), at 127.x, localhost or this PC's address on the
// network (`own_address`, network order). A host searching finds itself so
// (127.0.0.1, the default), and only another game's is a join; a host name
// counts as another's, as it isn't looked up on the game's thread.
bool IsThisGame(std::string_view host, uint16_t port, uint16_t own_port, uint32_t own_address);

}
