# Rooms port check: design

Date: 2026-11-17. Status: agreed.

## Goal

A host whose UDP port is closed only finds out when a friend's join fails on
the friend's side. With a Rooms server always up, band3 can ask it to send a
test packet to the host's public address and say in the Rooms menu whether
friends can reach this game.

## Protocol (a band3-only extension)

The Rooms wire format (RB3Enhanced's LLMM: magic, size, type) has no spare
fields, and band3-rooms closes a connection on an unknown packet type. So:

- **Capability:** after the logged-in reply, band3-rooms sends a new
  server-to-client packet, *ServerFeatures* (port check supported), only to
  clients whose hello version starts with `idio-sync/band3`. RB3Enhanced
  clients never receive it. band3 asks for a check only after receiving it, so
  it never sends the new packet to RBEnhanced's server or an older band3-rooms.
- **Request:** client to server, *PortCheckRequest* { UDP port (host order on
  the wire as the protocol's other fields are), 16-byte random token }.
- **Probe:** the server sends one UDP datagram, `B3PC` + the token, to the
  **TCP connection's own source IP** on the requested port. Never any other
  address.
- **Limits:** at most one check per connection per 30 s (more are ignored, and
  logged), ports 1-65535 only. The server only sends UDP out; it needs no new
  inbound port.
- Packet type numbers are chosen clear of the protocol's existing ones in both
  directions and recorded in both repos. Golden vectors for the new packets go
  in band3's `tests/golden/liveless_rooms_packets.txt` (and its copy in
  band3-rooms' testdata), so both codecs are held to them.

## band3

- **When:** automatically each time the game's online socket opens (going
  online), and on demand from the Rooms menu's new **CHECK PORT** item (shown
  while logged in to a server with the feature and online). The port asked for
  is the one band3 hands out as its own (its advertised port, normally
  `liveless_port` as mapped).
- **Receiving:** the probe arrives on the game's own socket. band3's socket
  layer (`src/Hooks/net_calls.cpp`) recognises `B3PC` + the pending token,
  records the result and drops the datagram, so the game never sees it.
  Anything else, including a `B3PC` with the wrong token, goes to the game as
  before.
- **Result:** open if the probe arrives within 3 s, else closed. States: not
  checked (shown as "Port 9103: checked once you're online" before going
  online), checking, open, closed, not supported by this server.
- **Shown:** the Rooms menu's bottom line ("Port 9103: open" / "closed"); when
  closed, a banner: "Friends can't reach you: UDP 9103 is closed. Forward it on
  your router." Also `rooms_status` (`port_check`) and the log.

## band3-rooms

The ServerFeatures packet for band3 clients, PortCheckRequest handling with
the limits above, a log line per check (`port check #N -> ip:port`), and tests:
capability only for band3 versions, probe sent only to the connection's IP,
rate limit, bad ports. Released as v0.2.0.

## Testing

All local (127.0.0.1 and this PC's own address): unit tests for the new
packets (golden vectors) on both sides; band3-rooms server tests; a harness
run with band3 against a locally run band3-rooms checking `port_check=open`
once online, and `closed` when the probe is blocked (e.g. a test-only setting
that makes the server send to a port nothing listens on, or band3 discarding
the probe); RB3Enhanced-style clients (the mock's codec) get no
ServerFeatures. Then push band3-rooms and tag v0.2.0; the VM is updated with
the documented one-command update.
