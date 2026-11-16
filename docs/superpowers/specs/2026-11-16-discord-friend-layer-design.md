# Discord as band3's friend layer: design

Date: 2026-11-16. Status: agreed; build now, switch on for real use once the
second-account check below passes.

## Goal

Let Discord friends join each other's band3 games without typing addresses or
codes: a host's Discord activity offers **Ask to Join**, the host approves the
request in band3's overlay with a controller, and the friend's band3 joins.
Discord is the friend list, presence and invite channel; band3 builds no
accounts or friends server of its own.

## Decisions

| Question | Decision |
|---|---|
| What the join secret carries | The host's public address, Liveless port and local address. Room codes may come later under a new secret version. |
| Join or Ask to Join | Ask to Join only: every join needs the host's yes, and the address reaches only approved friends. |
| When the host is joinable | Liveless on, in the menus, room in the band, a public address known. Not during songs. Accepting takes the host online by itself. |
| Joiner's band3 not running | Not supported in v1: band3 must be open. No launch registration (registry, desktop files). |
| Transport | band3's existing plain IPC connection to the Discord client (`src/Net/discord.cpp`), app 1458963857585209450. No Social SDK, no OAuth. |

## What's known about Discord

- Discord's RPC docs describe `party`, `secrets.join`, `ACTIVITY_JOIN`
  (carries the join secret), `ACTIVITY_JOIN_REQUEST` (carries the asking
  user), `SEND_ACTIVITY_JOIN_INVITE` and `CLOSE_ACTIVITY_REQUEST`. They also
  say RPC is limited to approved apps and their testers.
- `tools/discord_join_probe.py` showed the host side works for band3's app
  without approval or OAuth: subscribing to the join events succeeds, and an
  activity with a party and join secret comes back with flags 195 (instance,
  join, joinable by friends and voice-channel members).
- Unverified: that a friend's click reaches their game as `ACTIVITY_JOIN`.
  Needs a second Discord account (the probe's `join` side).

## Pieces

### `src/Net/discord.cpp` (extended)

The one worker thread keeps all Discord I/O. After the handshake it subscribes
to `ACTIVITY_JOIN` and `ACTIVITY_JOIN_REQUEST`, and instead of discarding
incoming frames it parses them and hands events to `discord_join`. The
activity it sends gains `party` (`id`, `size: [players, 4]`), `secrets.join`
and `instance: true` while `discord_join` says the host is joinable; otherwise
it's sent without them, which removes the button. It sends
`SEND_ACTIVITY_JOIN_INVITE` / `CLOSE_ACTIVITY_REQUEST` when `discord_join`
asks. Updates keep the existing 4 s spacing. A refused subscription (error
reply) turns joining off for the session with one log line; presence carries on.

### `src/Net/discord_join.{h,cpp}` (new, no I/O, unit-tested)

- **Secret:** `b3j1:<public IPv4>:<port>:<local IPv4>`, under Discord's 128
  characters. Decoding rejects anything else: wrong version, an address of 0,
  a port outside 1-65535.
- **Joinability:** a function of Liveless on, `discord_join` on, not in a
  song, players < 4, and a known public address (band3's advertised one:
  `liveless_external_ip`, the router's mapping or a Rooms server; never a LAN
  address).
- **Requests:** a queue of (Discord user id, display name, received at), each
  expiring 30 s after it arrived, as Discord's do. Duplicates from one user
  replace the older entry.
- **Party id:** random per band3 session.

### Host pop-up (new overlay dialog, like the Rooms panel)

"*name* wants to join your band" with **Accept** and **Decline**, controller
friendly (d-pad, A, B), over the game. One request at a time; it disappears
when its request expires. Accept shows "Going online..." while the host's game
goes online.

### Shared join path (refactor)

The Rooms code's "join this address once the game is online" (`JoinGame`,
`WaitThenJoin` in `src/Hooks/liveless_rooms.cpp`) moves to a shared place, so
Rooms and Discord joins both do `SetLivelessJoin`, `GoOnline` if needed, wait
for the game's socket, then `FakeInvite`. Rooms behaviour stays the same.

## Flows

### Host

1. While joinable, each activity carries the party and secret. Friends see
   **Ask to Join**.
2. `ACTIVITY_JOIN_REQUEST` arrives: queued, pop-up shown.
3. **Accept:** if the band is now full, decline. If the game isn't online,
   `GoOnline` and wait for its socket (up to 30 s). Then
   `SEND_ACTIVITY_JOIN_INVITE` with the user's id. If going online fails
   (Deluxe's slot rule, a song starting, the wait running out), send
   `CLOSE_ACTIVITY_REQUEST` and show why.
4. **Decline:** `CLOSE_ACTIVITY_REQUEST`. **Expiry:** drop it, send nothing.
5. A song starting declines any request showing, and the next activity is no
   longer joinable.

### Joiner

1. `ACTIVITY_JOIN` arrives with the secret; decode it, or log and drop.
2. Liveless off: overlay says "Turn on Play online (Settings > Online) to
   join". In a song: "Finish the song first". Either way the join is dropped
   (Discord doesn't send it again).
3. Choose the address: the host's local one when the joiner's own public
   address (as band3 knows it) equals the host's, else the public one.
4. The shared join path takes the game there. Overlay: "Joining a Discord
   friend's game..." (the join event doesn't name the host).

## Settings

`discord_join` ("Let Discord friends ask to join", Settings > Online);
effective only with `discord_enabled` and `liveless` on. Applies at the next
start, like the other online settings. Its default is off until the
second-account check passes, then on (every join needs the host's approval).

## Failure handling

- Discord closes or restarts: pending requests and the pop-up clear; on
  reconnect band3 subscribes again and resends the activity.
- No public address: not joinable; logged once with the reason.
- The joiner can't reach the host (UDP port closed): the game's own join error,
  as with Liveless today. Docs say the host needs the port reachable.
- Discord error replies: logged; shown in the pop-up when they answer an
  Accept or Decline.

## Testing

Nothing leaves the PC.

- **Unit tests:** the secret's encoding and every rejection; the joinability
  rules; the request queue (expiry, duplicates); the activity JSON with and
  without the party and secret; parsing `ACTIVITY_JOIN`,
  `ACTIVITY_JOIN_REQUEST` and `ERROR` frames.
- **Fake Discord:** `tools/fake_discord.py`, serving the IPC protocol on a
  pipe/socket name set by a harness-only setting, so band3 under test never
  talks to the real Discord client. It records activities, and commands make
  it act as a friend: send a host a join request, and on the host's accept
  send the joiner `ACTIVITY_JOIN` with the host's secret.
- **Harness:** `discord_status` (joinable, the secret, pending requests) and
  `discord_answer accept|decline`. A two-game test: a request reaches the
  host, the host accepts, the joiner goes online and joins, and both finish a
  song with the same band score.
- **Real Discord (manual, second account):** the button shows on the host's
  profile; a request reaches the host's band3; accepting joins the friend.

## Out of scope

- Plain Join without approval; DM invites started from band3 (Discord's own
  DM invite button works on any joinable activity and needs nothing extra).
- Launching band3 from a Join click.
- Room codes in the secret, hole punching, relays, friends lists in band3,
  matchmaking.

## Risks

- Discord may not deliver `ACTIVITY_JOIN` to an unapproved app over plain IPC
  (the docs' tester restriction). The second-account check settles it before
  the default is switched on; until then `discord_join` defaults to off.
- Discord can change or drop RPC joining (the Game SDK it came from is
  archived); band3 then keeps presence only.
