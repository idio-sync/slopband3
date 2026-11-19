# LAN Play: several PCs in one room, one band

Date: 2026-11-18. Status: design, approved approach A, not started.

## Intent

Several PCs in one room, each with one or more players and their instruments, play one
song as one band. The host's PC plays the song through the room's speakers, so the room
hears one sound and nobody's timing suffers from echoes between machines. Over time,
other PCs should be able to play the song out loud as well (extra speakers), still in
step.

Joining should feel like a LAN game: the host starts, the others see it in a list and
pick it. No room code, no server, no router setup.

## How this differs from online play today

Liveless ([docs/online.md](../../online.md)) is RB3's own Xbox Live play pointed at
another band3. Each PC runs the whole game: it plays the song on its own audio device,
draws its own tracks, and judges its players against its own song clock (TaskMgr's
timeline, read in `src/Hooks/frame_counter.cpp` and `src/Hooks/music_video.cpp`). The
network carries band state (overdrive, scores, band energy), about 8 kbit/s during a song
([measurements](2026-11-16-online-measurements.md)). Network lag never touches a player's
timing.

So over a LAN with everyone on headphones, Liveless already works today, by
`liveless_connect` or a Rooms code. What's missing is:

1. **Finding the host without a server or an address.** That's stage 1.
2. **One shared clock.** A guest PC that's muted, with its players listening to the
   host's speakers, is still judged against its own clock. That clock starts at a
   slightly different moment from the host's (start skew, not yet measured) and runs at
   its own sound device's rate (drift: typically 20-100 ppm, so 6-30 ms over a
   5-minute song). That's stages 2 and 3.

## Goals

- Stage 1, headphones: a host on the LAN is found and joined from band3's menu, with no
  code, server, port mapping or typed address. Every PC plays its own audio
  (headphones).
- Stage 2, one shared speaker: guests mute and their players hear the host's speakers.
  Each guest's song clock follows the host's closely enough that its players' timing is
  as good as playing on the host itself (target: within 5 ms through the whole song).
- Stage 3, extra speakers: guests may play out loud too, and every speaker in the room
  is in step (target: within 2 ms of each other at the ear, so no audible echo).

## Non-goals

- Playing with RB3Enhanced consoles over LAN. Discovery is band3-only. (Online
  Liveless and Rooms keep working with RB3Enhanced as they do now.)
- Streaming the host's mix to guests (approach B, below). It's only reconsidered if
  approach A can't reach stage 3's target.
- Sending a mic's sound to the host's speakers. A singer on a guest PC hears their
  monitored mic on that PC's own output (headphones), or uses the room's own mic setup.
- Changing how RB3 syncs band state. That stays RB3's own, over the Liveless connection.
- Internet play. LAN Play is local network only. Anything over the internet stays with
  Liveless and Rooms.

## Anti-goals (a failure even if it technically works)

- A guest's players feel late or early compared with playing on the host. Stage 2 exists
  to prevent this. A stage 2 that adds a constant offset is a failure.
- Audible effects from the clock correction on a guest playing its own audio (pitch
  wobble, clicks, skips during the song).
- LAN Play opening anything to the internet. Its ports never go through the router's
  port mapping.
- Any regression in online Liveless, Rooms or Ask to Join.

## Constraints

- Each PC runs a full band3 with `liveless` (Play online) on. LAN Play reuses
  Liveless's join (`band3::liveless_join::Join(address, port, who)` in
  `src/Net/liveless_join.h`), the same path Rooms and Discord use. The usual RB3 online
  flow follows: both pick Play Now → Quickplay → Choose Songs, and the host waits for the
  guests.
- Rock Band 3 Deluxe's four-slot rule applies to each PC, as for any online join.
- The band is RB3's online band: each PC's own controllers and players join it. There's
  nothing new to build for instruments: each PC keeps its own instrument setup.
- Windows and Linux (Steam Deck). `band3::net::LocalInterfaces` is empty on Windows, so
  a broadcast there goes to 255.255.255.255 by the default route. The Steam Deck's
  own hotspot is covered by `OtherNetworkBroadcasts`.
- Two band3s on one PC (harness ports, `liveless_port` 9103 and 9203) must still work
  for tests, so the LAN Play port has to be shareable or offset as `liveless_port` is.
- The song clock: a guest PC's sound device paces its game's mix (the SDK's audio worker
  releases one 256-frame block at a time; `src/Audio/pw_audio.h`), and the game's song
  time very likely follows the audio it has played. That's unconfirmed, and stage 0
  confirms it.

## Approaches

Decided with the user on 2026-11-18.

- **A. Each PC plays its own audio, and guests follow the host's clock (picked).** A
  band3 clock channel next to RB3's own traffic keeps each guest's song time locked to
  the host's: aligned at the start, then held by speeding the guest's audio up or
  slowing it down by a fraction of a percent. For stage 3, each PC's output latency is
  measured and allowed for. It adds no latency and almost no traffic, each headphone
  player keeps their own mix, and it matches how RB3 already works. The risk: stage 3
  needs a lock of about 2 ms. Also, missed-note track muting happens on each PC on its
  own, so a guest speaker may briefly play a track the host has cut. That's probably
  inaudible at those levels, but not guaranteed.
- **B. The host streams its mix to the guests.** Every speaker plays identical audio,
  but the stream's 20-40 ms buffer delays the host's speakers by the same amount, moves
  everyone's calibration, and takes away headphone players' own mix. It's also more work
  in band3's audio code. Not picked. It's reconsidered only if A's stage 2 clock data
  shows a 2 ms lock isn't reachable.
- **C. Wire extra speakers to the host.** This gives extra speakers for free, but not on
  the guests' PCs. It's worth mentioning to users. It's not a feature.

The user picked A, built in stages, headphones first.

## Design

### Stage 0: measure (before stage 2)

Stage 1 doesn't depend on these numbers and is built first (designer's call). Stage 0
runs before stage 2 is designed in detail.

Two band3s on the LAN (the harness can run two on one PC, but they share an audio
device, so drift needs two PCs or two different devices). Find out:

1. **Does the song clock follow the audio played?** Read TaskMgr's timeline against the
   frames the sound device has played, through a song. This decides stage 2's
   mechanism.
2. **Start skew:** both PCs' song time against one shared clock (one PC's clock, with
   the round trip measured) at the song's start.
3. **Drift:** the same through a 5-minute song.

Write the numbers into this doc. If start skew is already a few ms, stage 2 is mostly
drift correction. If it's tens of ms or varies, look at how RB3 starts an online song.

### Stage 0 findings (2026-11-18, one PC)

From rb3-xenon (`src/band3/game/Game.cpp`, `system/obj/Task.cpp`,
`system/synth/StandardStream.cpp`, `system/utl/DeJitter.cpp`,
`band3/meta_band/ProfileMgr.cpp`), checked against band3's recompiled TU5 code in
`generated/`, and a probe (a scratch patch, not committed) that logged every
`DeJitter::NewMs` and song-stream `StandardStream::UpdateTime` with the QPC time, in
two games playing 20th Century Boy together by `tools/lan_play_song.py`, three runs.
The games ran at 32 fps (the rate of this PC's Remote Desktop display); the mechanism
doesn't depend on it. The probe and its scripts are kept in `out/lan_stage0/`.

**1. The song clock: a CPU timer slaved to the audio played, then smoothed per frame.**
Each frame `Game::Poll` (0x8267C9B8) does:

    audioMs = mMaster->GetAudio()->GetTime()            // MasterAudio::GetTime, virtual
    in      = Game::GetSongToTaskMgrMs() + audioMs      // 0x82676DA8
    songMs  = TheGamePanel->mDeJitter.NewMs(in, raw)    // DeJitter::NewMs 0x827D0A10
    TheTaskMgr.SetSeconds(songMs / 1000, false)         // the timeline frame_counter reads
    ... mMaster->Poll(songMs); mBand->Poll(songMs, pos); mTrackerManager->Poll(songMs)

(During the intro before the audio starts, `Game` is "realtime" and `audioMs` is its
own CPU timer instead; `Game::Go` switches it to the audio.) `MasterAudio::GetTime` is
the song stream's `StandardStream::GetTime`, `mLastStreamTime` (+0x3C), plus
`MasterAudio::mTimeOffset`. `mLastStreamTime` is a CPU timer (`mTimer`, +0x40) that
`StandardStream::UpdateTime` (0x827028A8, virtual, from `PollStream` every synth poll;
`UpdateTimeByFiltering` is never called) pulls toward the audio played: `GetRawTime` =
channel 0's bytes played / rate. Raw time moves in 5.333 ms blocks (256 frames at
48 kHz: the probe saw steps of 26.64/26.69, 31.97/32.04, 37.37 ms, i.e. 5, 6, 7 blocks),
and whenever the two disagree by a block the timer is moved 10% of the way. So: a
system clock synced to the audio played. A sound device running fast or slow carries
the song time with it (drift), and audio blocks lost in a hitch do too (see 4).

**Steps (Task 5's question): smooth, not in audio blocks.** Song 20-60 s, per frame:

| | host | guest |
|---|---|---|
| frame interval (wall), p5/p50/p95 | 29.6 / 31.2 / 33.0 ms | 29.8 / 31.3 / 32.7 ms |
| stream time step − wall step, p5/p95 | −0.33 / +0.29 ms | −0.30 / +0.31 ms |
| `in` (pre-de-jitter) step − wall step, p5/p95 | −0.38 / +0.38 ms | −0.39 / +0.42 ms |
| `in` vs a straight line in wall time, p5/p95 | −2.8 / +2.1 ms | −3.6 / +2.1 ms |
| TaskMgr step − wall step, p5/p95 | −1.8 / +1.7 ms | −1.4 / +1.4 ms |
| TaskMgr vs a straight line in wall time, p5/p95 | −8.5 / +8.6 ms | −2.6 / +2.4 ms |

The audio played steps in 5.333 ms blocks, the stream timer and `in` don't. TaskMgr's
time (what frame_counter reads and the tracks and judging use) is `in` de-jittered:
`DeJitter::NewMs` advances it by the average step of the last 30 frames, clamped to
±16 ms of `in` and never backwards. That is smooth per frame, but its offset from `in`
is never pulled back: it sits wherever it was pushed, anywhere in ±16 ms. In run 1 the
host's sat at −8.6 ms for 45 s, a hitch moved it to +7.8 ms for the rest of the song;
the guest's sat near −1 ms. That's RB3's own behaviour (the host's players have it
too), but it means **song time read from TaskMgr is not a precise function of the
audio**: compare `in`, not TaskMgr, between games.

**2. The hook: `DeJitter__NewMs`, the call from `Game::Poll` only.** Everything that
moves with the song reads what `Game::Poll` sets: TaskMgr's seconds (tracks, the
vocal HUD, lyrics, TaskTimeline tasks) and the `songMs` it polls the players and
watchers (`TrackWatcherImpl` judging), the MIDI parsers and the trackers with. The
audio stream never reads it (`BeatMaster::Poll`/`MasterAudio::Poll` only mute tracks
and mash-mode faders; the stream moves only on `MasterAudio::Jump`, which a rollback
calls). `DeJitter::NewMs` is also called by `GameTimePanel::Poll`, `DeJitterPanel::Poll`
and `DeJitterSetter`'s constructor, each with its own `DeJitter`; Game's is the one whose `this` is
`TheGamePanel->mDeJitter`: `*(uint32_t*)0x82E02604 + 0x124` (`GamePanel::mDeJitter`,
0x124 in rb3-xenon; the probe's `this` test matched exactly the calls returning to
0x8267CB40 in Game::Poll, 3,233 of 5,157 calls on the host; the rest come from 0x827B3100
and 0x827B320C).

    extern "C" void __imp__DeJitter__NewMs(PPCContext& ctx, uint8_t* base);
    // float DeJitter::NewMs(this, float ms, float& raw_delta)
    extern "C" REX_FUNC(DeJitter__NewMs) {
        const uint32_t panel = REX_LOAD_U32(0x82E02604);           // TheGamePanel
        const bool game = panel && ctx.r3.u32 == panel + 0x124;    // its mDeJitter
        const float in = float(ctx.f1.f64);  // uncorrected: GetSongToTaskMgrMs + audio ms
        // if (game): hand `in` and the QPC time now to the Follower / clock channel
        __imp__DeJitter__NewMs(ctx, base);
        if (game) ctx.f1.f64 = float(ctx.f1.f64) + correction_ms;
    }

- **The uncorrected time** is `in`, read on entry with the QPC time; the Follower takes
  that. The host publishes its own `in` too, not TaskMgr's seconds, so neither side's
  de-jitter offset (above) gets into the measurement.
- **The correction goes on the output**, not the input: the de-jitter's state stays
  the game's own, a jump takes effect at once (put on the input, the clamp would hold
  it 16 ms short, or never let it go back, and leave the de-jitter stuck at its edge),
  and a slew of at most 0.2% is far below what anyone sees. The guest keeps its own
  de-jitter offset (±16 ms, as any RB3 player has against their own audio).
- To use the Follower's formula as written (`host - host lag + own lag`), give it
  audio-domain times: `song_ms = in − GetSongToTaskMgrMs` on each side, where
  `GetSongToTaskMgrMs = ProfileMgr+0x5C − ProfileMgr+0x24` (no practice speeds online;
  −5 ms by default). The correction is the same in either domain.
- Only a backward jump moves the song time backwards. The first jump comes as the
  audio starts (see 4), before any notes; arm the Follower when `in − GetSongToTaskMgrMs`
  passes 0 rather than during the intro, whose clock is a different one.

**3. The lags: ProfileMgr, a static object at 0x82DFD818** (`TheProfileMgr`; the
address `Game::GetSongToTaskMgrMs` passes; the same object `joypad_lag.cpp` catches).
Floats: +0x1C platform audio latency (5), +0x20 platform video latency (22), +0x24
in-game extra video latency (22), +0x28 in-game sync offset adjustment (50), +0x58
`mSyncOffset` (−22 by default), +0x5C `mSongToTaskMgrMs` (17). Calibration stores them
as `mSyncOffset = −(excess video lag + platform video)` and `mSongToTaskMgrMs =
−(excess audio lag + mSyncOffset + platform audio)`, so the session's
- audio lag (what the player's ear is behind the audio played) = excess audio lag +
  platform audio = **−(PM+0x5C + PM+0x58)**, 5 ms by default;
- video lag = −PM+0x58, 22 ms by default.

Read them from any hook with `REX_LOAD_U32` (they're big-endian floats), as
`frame_counter.cpp` reads TaskMgr. The per-controller table at +0x2C (joypad_lag) is the
instrument's lag: it goes into the watchers' sync offset (`GetSyncOffset`, +0x58 + 0x28 −
pad lag) and stays the guest's own. Both games in the probe had the defaults.

**4. Start skew on one PC** (host minus guest at the same QPC instant, in ms, median;
p5 to p95 in brackets; two games sharing one sound device, so no drift). "Audio
played" is each song stream's `GetRawTime`, interpolated between its updates:

| run | intro (CPU timers) | audio played, first 7 s | audio played, 20-230 s | `in`, 20-230 s | TaskMgr, 20-230 s |
|---|---|---|---|---|---|
| 1 | 11.8 | 26.2 (24.0 to 32.7) | 15.1 (12.5 to 24.1) | 16.7 (12.8 to 20.0) | 23.7 (8.5 to 28.1) |
| 2 | 46.5 | 22.5 (14.5 to 25.0) | −18.1 (−26.2 to 6.0) | −19.3 (−23.2 to 4.3) | −18.1 (−22.9 to 3.5) |
| 3 | 57.9 | −9.2 (−18.4 to −3.3) | 2.9 (−9.6 to 12.4) | 1.2 (−9.7 to 11.8) | 1.0 (−8.7 to 12.6) |

- **At the start** the skew is −9 to +26 ms and unrelated to the intro's (12 to 58 ms):
  the intro runs on each game's own CPU timer, and when the audio starts each game
  switches to its own audio clock. RB3 lines neither up between the games.
- **It moves during the song, in steps.** Run 1: the host's audio played fell about
  11 ms (two 5.33 ms blocks) behind wall time 7.5 s in, during the heavy first seconds,
  and the guest's didn't. Runs 2 and 3: the audio device held both games' audio still
  for 1.3 to 2 s at once (5 times in run 2, twice in run 3; the song clock stood still
  with it, as it follows the audio), and most such stalls moved the skew by 7 to 9 ms,
  so run 2 went from +22 to −20 over 100 s. These runs played to RDP's "Remote Audio"
  endpoint (the PC is used over Remote Desktop), whose stalls a local sound card
  probably doesn't have, but a hitch on either PC that loses audio blocks does the same.
- The de-jitter adds its own sticky ±16 ms per game on top of `in`, so TaskMgr's skew
  moved between 8 and 28 ms in run 1 while `in`'s held at about 16.5.
- Every run's games ran at 32 fps (the RDP display's rate; one game in a restored
  window ran at 32 too, its de-jitter offset sitting at −10.7 ms for 50 s).

**What this means for stage 2.** The skew is tens of ms and moves, so stage 2 is a start
jump and then correction, as designed. Steps of 7 to 11 ms (lost blocks, device stalls)
are what the 0.2% slew takes 3.5 to 5.5 s to work off, so the 5 ms target is missed for
a few seconds after each; a faster slew (say 1%, still invisible on a muted guest) or a
second, lower jump threshold (10 ms) would hold it. A whole-PC audio stall on the host
stops the host's song clock while the guest's runs on: the Follower sees it as an error
over 50 ms and jumps, as designed. The de-jitter's sticky offset (up to ±16 ms
against the game's own audio, on any PC) is larger than the 5 ms target and is RB3's,
not LAN Play's; anchoring it (pulling TaskMgr's offset from `in` slowly back to 0) would
help every band3 player and is worth considering on its own.

### Stage 1: find and join on the LAN (headphones)

**Who announces (designer's call).** Only a game that started its own band is listed: a
game that has joined another (by the LAN list, a Rooms code, Discord, `liveless_connect`
or RB3's own search) doesn't announce until it leaves that band. band3 sees its own
outgoing joins (`liveless_join::Join`, and the search's address resolving to a game
other than this one), so it can tell without reading Quazal's session state. If that
proves unreliable, the fallback is to announce every online game (as Discord's
`WhyNotJoinable` decides joinability), with joining a guest checked by test first. A
host doesn't have to be in Find Online Players to be announced: it needs what a Rooms
join needs today.

**Announcing.** While a band3 is online (Play Online), has room in its band, and hasn't
joined another game, it broadcasts a small UDP announcement once a second on its LAN (a band3 port, offset by
`liveless_port`'s distance from 9103 as Liveless's ports are). The announcement holds a
magic and version, the host's name (player 1's profile), its `liveless_port`, its band3
version, how many players are in the band and which parts, and whether a song is
playing. It's not sent while a song is playing (nobody can join then) or once the band
is full. It goes to 255.255.255.255 and `OtherNetworkBroadcasts()`.

**Setting (designer's call).** A setting, "Show this game on the LAN", on by default, so
a host can turn it off. It has no effect unless `liveless` is on, which is already
opt-in. Announcements only leave by interfaces with a private address (10/8,
172.16/12, 192.168/16, 100.64/10), so a player's name isn't broadcast on, say, a
public network with a public address.

**Listening.** While the LAN list is on screen, band3 listens on the same port and keeps
the hosts heard in the last 3 s. It drops its own announcements.

**Menu.** In band3's own Rooms menu (`src/Launcher/ui/rooms_screen.*`, opened with F10,
the pause menu, or Online Options → Invite Friends), a **LAN GAMES** item opens a list:
each host's name, its band and its state. Picking one calls
`liveless_join::Join(address, liveless_port, "lan")`, with the same banners Rooms shows
("Going online to join...", "Joining host..."). The menu has to open with
`liveless_rooms` off, since LAN Play needs no Rooms server. With Rooms off, the menu shows
only LAN items. Putting a **LAN Play** entry into RB3's own menus next to Play Online is
a later option, not part of this design.

**Hosting** needs no new step: a host that's online and searching (as today) is
announced. Whether the host must also pick Find Online Players before a LAN join is
taken, as plain Liveless needs, is whatever Rooms joins need today. Stage 1 doesn't
change it, and the docs say which.

**Docs:** a LAN Play section in `docs/online.md`, and the setting(s) in
`docs/settings-reference.md`.

### Stage 2: guests follow the host's clock (one shared speaker)

**Who is a LAN guest (designer's call).** Only a game that joined from the LAN GAMES
list. A game that joined by a Rooms code, Discord, `liveless_connect` or RB3's own
search plays as it does today, with its own audio and no clock following, even when the
host happens to be on the same network. That way a player who can't hear the host's
speakers is never muted by surprise. The clock channel goes to the address the LAN join
used.

**Clock channel.** On the same band3 LAN port, once joined, each guest exchanges small
timestamped packets with the host several times a second: guest send time, host receive
and reply times in the host's monotonic clock, and the host's song time at a known host
instant. The guest estimates the host's clock as NTP does, trusting the samples with the
shortest round trips. A LAN round trip of about 1 ms gives an offset good to well under
1 ms.

**Target.** What a player hears is song time minus that PC's audio lag (RB3's audio
calibration). A muted guest whose players hear the host's speakers should therefore run
at:

    guest_song_time = host_song_time - host_audio_lag + guest_audio_lag

The host sends its audio lag over the clock channel. The guest's own audio lag and video
lag stay as they are, so its screen calibration still holds and no calibration is
overwritten.

**Correcting.** At song start, the guest jumps to the target: it drops or holds audio
until it lines up. During the song, it trims its rate toward the target, at most 1%
(10 ms a second; first planned as 0.2%, as `src/Groovy/crt_audio.h`'s `kMaxDrift`, but
stage 0 saw the song clock step 7 to 11 ms at a time, which 0.2% takes 3.5 to 5.5 s to
work off, and a muted guest's picture moving 1% faster or slower is still unseen). How it
trims depends on stage 0's answer:

- If the song clock follows the audio played: resample the guest's mix on its way to
  the sound device, so the device takes the game's blocks slightly faster or slower. This
  works with the guest's audio on or off.
- If it doesn't: adjust the song time the game reads.

If the guest is too far off to trim (over about 50 ms, e.g. a stall), it jumps again,
which is audible on a guest playing its own audio, and logs it.

**Settings (stage 2).** A guest setting for whether a LAN guest plays the song's audio
(default: no, listen to the host). With it on, the guest plays as in stage 1: its own
audio, its own clock, no following (designer's call, 2026-11-18). Following the host
while playing its own audio would put a headphone player's audio and judging up to the
drift apart, until stage 3 moves the audio too. Exact names are left to the builder,
following `docs/settings-reference.md`'s conventions.

**Applying the correction (designer's call).** Since a following guest is muted, the
correction can shift the song time the guest's tracks and judging use, without moving
its (silent) audio. Stage 0's first question finds where that time is set. The mix
resampling above is stage 3's, when a guest's audio has to move too.

**Seeing it work.** The harness's state reports each guest's offset from its target,
round trip and `correction_ms` (what's added to its song time), and the log has a line per
song with the worst offset.

**Built (2026-11-18).** A LAN guest with `lan_guest_audio` off is muted (its mix scaled by 0 after band3's volume) and adds the Follower's correction (1% slew, a jump only after 150 ms over 50 ms) to `DeJitter::NewMs`'s output; a test-only `BAND3_TEST_LAN_DRIFT_PPM` simulates drift.

**One-PC runs (2026-11-18, two games on this PC, 20th Century Boy on autoplay; all same band score on both):**

| run | start skew | worst 1 s mean | jumps | guest's mix in the song |
|---|---|---|---|---|
| `--clock --drift-ppm 1000` | −102 ms | 39.5 ms | 6 | silent (0.0000) |
| `--clock` | −43 ms | **0.92 ms** | 1 | silent (0.0000) |
| `--clock --guest-audio` | — (not following, by design) | — | — | heard (up to 0.75) |

The drift run's correction trended −1.24 ms/s against the 1 ms/s injected; its extra jumps and worst came with this PC's audio stalls (Remote Desktop audio, then a console session), not seen in the plain run. **A host leaving mid-song crashes the guest** (`--host-quits`): an access violation in `Hmx::Object::Release` from a gem hit's script (`GemPlayer::Hit` → `DataSwitch` → `ObjDirPtr` destructor) on the frame Quazal tears down the host's session (`JobTerminateFacade`), about 5 s after the host's process ended, before LAN Play's own 5 s quiet-host rule fired. The same crash, same stack, happens with `--guest-audio` (no correction, not muted), so it isn't LAN Play; it hit a Rooms or Discord join the same way. Found and fixed after: Rock Band 3 Deluxe's note callbacks (`dx_track_callbacks.dta`'s hit handler) read the global `$player`, which Deluxe's `color_me_milo_lite` leaves on the host's player, and the game frees that player when Quazal ends the host's session (`Band::RemoveUser`, on the game thread: no race). Deluxe fixed it upstream on 2026-11-18 (`[player]`); band3 makes the same change in older Deluxe scripts (`src/Hooks/deluxe_own_player.cpp`; integrations-internals.md, "A player leaving mid-song"), and `--host-quits` passes, the guest playing on. The quiet-host rule itself is unit-tested only. After the branch review, the guest is muted and follows only while the host answers its clock requests (a reply in the last 5 s), a song's first jump over 2 s is refused (another song's clock: not followed that song), both sockets take datagrams from private addresses only, and clock replies with impossible values are dropped; `lan_play_song.py --host-quits` checks the host leaving.

**Done check (designer's call).** The reported offset is measured against the target
formula, so it can't see a constant error in that formula: song time not matching what
comes out of the speaker, or RB3's audio lag meaning something other than what's
assumed. A constant offset is stage 2's main anti-goal, so stage 2 needs both:

1. the guest stays within 5 ms of its target through a 5-minute song on two PCs (the
   self-report); and
2. an independent check that the target itself is right: a real player plays the same
   drum chart on the host and on a muted LAN guest, listening to the host's speakers,
   and reports whether the timing feels the same. The builder may substitute a mic
   measurement if one is cheap by then. Stage 3 needs that tooling anyway.

### Stage 3: extra speakers

Stage 3's design is written after stage 2's clock data shows how tight the lock is. Its
outline:

- Guests may play out loud, using stage 2's correction with no jumps.
- Each PC's real output latency has to be accurate, not only "good enough to play to".
  This needs a way to measure each PC's speaker against the host's: a click test with a
  mic, or a guided by-ear nudge. That's to be designed.
- Target: every speaker within 2 ms at the ear. If A can't reach it, approach B comes
  back for review.

## Testing

- Unit tests: announcement encoding and parsing, the host list's expiry, the clock
  estimator (with simulated jitter and drift), and the trim controller (converges, holds
  its limit, never jumps under a threshold).
- Harness, one PC: two band3s (host 9103, guest 9203). The guest finds the host in the
  LAN list, joins, and both play a song on autoplay. Stage 2's offset is reported. One
  PC's shared device can't show drift.
- Two PCs (stage 0's drift and stage 2's done check): the user tests these on two PCs
  once the work is merged to main, and does the drum-feel check (decided 2026-11-18).
  Everything that can run on one PC is done before then: stage 1 in full, stage 0's
  first two questions (whether the clock follows the audio, and start skew, which two
  games on one PC share a clock for), and stage 2 with drift simulated by a test-only
  bias on the guest's rate.
- Regressions: the existing Rooms and Liveless harness tests
  (`tools/liveless_rooms_play.py`) still pass.

## Left to the builder

- The LAN port number and how it's offset for a second band3 on one PC; the wire format.
- The menu's exact layout and copy, following the Rooms menu's style.
- How the trim is implemented in band3's audio path (where the mix is resampled, on
  Windows and on Linux PipeWire), once stage 0 says which mechanism applies.
- Setting names and defaults beyond those stated.
