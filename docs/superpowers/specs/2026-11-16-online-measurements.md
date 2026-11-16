# Online play: bandwidth and several search results, measured

Date: 2026-11-16. Status: measured, for the relay server and matchmaking designs.

Everything was measured with two band3s on one PC through the test harness. The
host was on harness port 21181 and liveless_port 9103, and the joiner on 21182
and 9203 with its own user data. Discord was off and the mock Rooms server ran
on 127.0.0.1. Both logs (`log_net_calls`) name only 127.0.0.1, 0.0.0.0 and this
PC's LAN address 192.168.220.37. 192.0.2.1 appears too, but only as the
search's stand-in name in log lines: nothing was sent to it. Neither log has a
DNS lookup, and both say "port mapping: skipped under the test harness".

## 1. Bandwidth of an online song

The game's UDP traffic was counted in the guest socket layer
(`src/Net/net_stats.*`, hooked in `src/Hooks/net_calls.cpp`'s WSASendTo and
WSARecvFrom). The harness's `net_stats` command reports it. The run was
`tools/liveless_rooms_play.py --offline-join` (join by code, then 20th
Century Boy on autoplay, guitar and bass), with `net_stats` sampled in both
scripts. It was run twice and gave the same numbers both times, within a few
percent.

Payload is UDP data as the game sees it. "Wire" adds 28 bytes of UDP and IPv4
header per packet.

| Phase (host's view; the joiner's mirrors it) | Packets/s out / in | Payload B/s out / in | Avg payload out / in | Wire kbit/s up / down |
|---|---|---|---|---|
| Join handshake (first ~1.5 s) | 25-32 / 24-30 | 1700-2000 / 1600-2800 | 60-100 B | 20-30 / 19-30 |
| Band formed, idle at the main hub (20 s) | 2.5 / 2.5 | 54 / 51 | 22 / 20 | 1.0 / 1.0 |
| Menus: Play Now to song select | 3.9 / 3.9 | 174 / 99 | 45 / 26 | 2.2 / 1.7 |
| Song select and part/difficulty | 4-8 / 4-8 | 280-550 / 120-470 | 55-70 / 30-58 | 3-6 / 2-5.5 |
| Waiting for the song to start | 2.9 / 2.9 | 110 / 80 | 38 / 28 | 1.5 / 1.2 |
| **Song, first 60 s** | **9.5 / 9.5** | **633 / 633** | **67 / 66** | **7.2 / 7.2** |
| **Song, rest to the results (183 s)** | **10.9 / 9.8** | **749 / 642** | **69 / 65** | **8.4 / 7.3** |
| Results screen, idle (20 s) | 2.4 / 2.4 | 50 / 47 | 21 / 20 | 0.9 / 0.9 |

Over the whole ~5.5 minute session, the host sent 2858 packets (190 KB) and
received 2675 (166 KB).

### What it costs a relay that forwards everything (two players)

During a song each player sends about 8 kbit/s and receives about 8 kbit/s, on
the wire. A relay carries both directions for each player, about 16 kbit/s
(2 KB/s) in total:

- **About 7 MB per player per hour of songs (0.007 GB/h), counting relay
  ingress and egress.** Egress alone is about 3.5 MB per player per hour.
- At the menus, about 1 kbit/s each way, so 0.9 MB per player per hour.
- Packet rate is the bigger load: about 10 small packets per second each way
  per player, averaging 66 bytes.

### Topology: host-to-client or mesh

With two players this can't be told apart, and the harness runs only two
games. Each game had one peer, the other game: the host's peer was the
joiner's game port, and the joiner's peer was the host's 9103. The host sends
about 10% more packets during a song (10.9/s against 9.8/s). That fits a host
that owns the band's state. The code points to a mesh for 3-4 players:

- Quazal's Net-Z is peer-to-peer between stations.
- RB3 runs AddRemotePlayerJob for each player of every other game.
- XNetGetTitleXnAddr's address is handed to whoever joins.
- liveless.cpp's design note says each game "talks straight to the others'".

A relay should therefore expect to forward per pair: 4 players means 6 pairs.
Each player then carries about 3 × 8 kbit/s each way, about 22 MB per player
per hour at the relay. Confirm this with a 3-game test before sizing anything.

### A relay can't assume a game's port

Before the fix below, a joiner on a liveless_port other than 9103 joined from a
random port (56615 in the first run), not its liveless_port. Packets from a
joiner should be matched by where they come from, not by an expected port.

## 2. Several results from the player search

### What the game does

RB3 never shows a list. It tries the results in turn, the fullest first,
until one joins. Only when every result has failed does it search again.

From the RB3 decompilation (github.com/DarkRTA/rb3, the Wii build: its
`RVSessionSearcher` is the Wii searcher, and the shared code is the same on
both consoles):

- `SessionSearcher::StopSearching` sorts the results by
  `NumPlayersGreaterThan` (fewest open slots first) and resets `mNextResult`.
- `BandMatchmaker::OnSearchFinished` takes `GetNextResult()` while
  `!HasCompatibleInstruments(res)`. It joins the first compatible one. With
  none left, it waits `searching_interval` plus a random amount up to that
  again, then searches again, and in Quickplay it makes itself a public host.
- `BandMatchmaker::OnMsg(JoinResultMsg)`: on success it stops searching and
  clears the results. On any error while it is still searching, it calls
  `OnSearchFinished()` again, which moves to the next result.

From the Xbox code band3 recompiled (`RVSessionSearcher__Poll`, 0x823EE690,
which is really XSessionSearcher::Poll):

- The search asks XSessionSearchEx for up to 20 results (`this+156`; the log
  shows "max results 20").
- It runs one XNetQosLookup for all of them.
- A result is kept only if its QoS info has TARGET_CONTACTED set, does not have
  TARGET_DISABLED set, and has QoS data.
- **Each NetSearchResult is loaded from that result's QoS data (the host's
  XNetQosListen blob), not from XSESSION_SEARCHRESULT.** The host's address,
  settings and open slots come from the QoS data.

RB3Enhanced's QoS data is one byte, 'A', so every result loads with no address.
That gives XNetXnAddrToInAddr an all-zero XNADDR, and band3 maps it to the
stand-in 192.0.2.1 and then to liveless_connect. For matchmaking to offer
different hosts, each result needs its own QoS data, a serialized
NetSearchResult with that host's address. Changing the XSESSION_SEARCHRESULT
alone isn't enough. Because the sort uses open slots read from that data,
today's results are all equal, and with equal open slots `std::sort` doesn't
guarantee their order.

### Verified on this PC

This was a temporary experiment, since reverted. With
`BAND3_TEST_SEARCH_RESULTS=2`, the joiner's search answered with 2 results.
With `BAND3_TEST_SEARCH_DECOY=1`, its joins went to 127.0.0.3, whose packets
were dropped in the process, until a join failed. The host searched as usual
(Quickplay, Find Xbox Live Players). Joiner log, run `search2_decoy_b`:

```
16:22:23.281 XSessionSearchEx max results 20, buffer 192, answering 2
16:22:23.301 NetSession::Join, session state 0
16:22:23.734 EXPERIMENT joining the decoy 127.0.0.3      (20 connect probes, backing off)
16:23:23.763 JoinResultMsg(error 8, extra 0)            (Quazal ConnectionFailed after 60 s)
16:23:23.927 NetSession::Join, session state 0          (no new search: result 2)
16:23:24.341 liveless: joining 127.0.0.1
16:23:24.734 JoinResultMsg(error 0, extra 0)            (joined; host: CheckJoinable -> joinable)
```

The host shows the other case, the list running out. Its one result was
itself, and it failed at once with error 8. It then searched again every 15-19
s (16:22:54, 16:23:14, ...) until the joiner joined at 16:23:24.

For the matchmaking design:

- Several results do give fallback. A dead first result costs **60 seconds**
  (Quazal's connect timeout) before the next one is tried. A matchmaker should
  return only hosts it knows are alive, or put live ones first by giving them
  fewer open slots in their QoS data.
- A refused join fails faster, after one round trip, but goes through the same
  path.
- At most 20 results are read.
- `HasCompatibleInstruments` is forced true under Liveless, so instrument
  filtering would need the real host's QoS data, or it has to be done server
  side.

### A bug found on the way, fixed

The first run of the experiment failed: after the decoy failed, the joiner
never tried result 2. The cause was band3's Liveless bind hook. It moves the
game's ports 9100-9103 by liveless_port's distance from 9103, but getsockname
told the game the moved port (9203). Told that, Quazal never closed its 9200
and 9203 sockets when it started a join. The join then bound a random port, and
when the join failed, rebuilding its own session couldn't bind 9200 or 9203
("no Quazal session to be the master of"), so matchmaking stopped there.

getsockname now reports the port the game asked for (`GuestPort` in
net_calls.cpp). With that:

- the sockets close at the join;
- a failed join rebuilds the session;
- result 2 is tried and joins;
- the join-by-code song run still passes, and the joiner now plays from 9203,
  not a random port.

It only matters when liveless_port isn't 9103: the second game on one PC, or a
player who changed the port.
