# Playing online

Rock Band 3 played online over Xbox Live and Harmonix's Rock Central, both gone. Like
[RB3Enhanced](https://github.com/RBEnhanced/RB3Enhanced), band3 has stand-ins for both:
Liveless to play together, and GoCentral for leaderboards and Battles. The settings are in
Settings > Online, on the launcher or in game; [Settings reference](settings-reference.md#online)
lists them all. How it works: [internals](dev/integrations-internals.md#online-play).

## Liveless (online play)

band3 plays straight from one player's game to another's, as RB3Enhanced's Liveless does, so
band3 players can play together (and probably with RB3Enhanced players, untested), on Windows
or Linux. So far it's been tested on one PC and on a local network, and two games on a Steam
Deck have played a song together through [Liveless Rooms](#liveless-rooms-joining-by-code).

band3's menus say "online" where Rock Band 3's said Xbox LIVE, so older guides' **Play on
Xbox LIVE**, **Xbox LIVE Options** and **Find Xbox LIVE Players** are **Play Online**,
**Online Options** and **Find Online Players** here.

**Setup:** turn on **Play online** (`liveless`), name the profile player 1 starts with
([Profiles](settings.md#profiles)) as others should see you, then restart, or press Play on the
[launcher](settings.md#the-launcher).

**Playing:**

1. The host leaves **Game to join** (`liveless_connect`) at `127.0.0.1`. Each joining player
   sets it to the host's address: the local one on the same network, the public one over the
   internet. To join by code instead, use [Liveless Rooms](#liveless-rooms-joining-by-code).
2. Everyone presses Start for the overshell, picks **Play Online**, backs out, then
   picks Play Now → Quickplay → **Find Online Players**. The host has to search too, or
   joining players are turned away.
3. Once the others show in the host's band, the host picks **Play With Current Lineup**.

There's no lobby: a search finds only the game at `liveless_connect`. Over the internet each
player needs UDP 9103 (`liveless_port`) reachable, which band3 asks the router for
([Port mapping](#port-mapping)). `liveless_port` can also move the game to another port, so
two band3s on one PC can play each other.

### Port mapping

With **Open the port on the router** (`liveless_port_mapping`, on by default), band3 asks the
router to forward UDP 9103 to this PC, as RB3Enhanced does, but only while the game is online
(from **Play Online** until you leave online or close band3). While the port is open,
anyone on the internet can send packets to the game's 2010 network code, so band3 keeps it
closed the rest of the time. Turn it off (then restart) to leave the router alone. How it
works: [internals](dev/integrations-internals.md#port-mapping).

**If it doesn't work:**

- If the router or network came up after band3 started, leave online and go online again, or
  restart band3.
- If the router won't map it, forward UDP 9103 to this PC by hand and set **Your address**
  (`liveless_external_ip`) to your public IP.
- A router can forward a port to only one PC, so two PCs behind one router can't both use 9103.
- A router behind another router (it has a private address such as 192.168.x or 100.64-127.x)
  still forwards, but band3 doesn't hand out that address.
- The forward doesn't open Windows Firewall: if you declined its prompt, allow band3.exe for
  UDP in Windows Security → Firewall & network protection → Allow an app through firewall.
- After a crash, a mapping can linger for up to an hour.
- The log's `port mapping:` lines say what the router answered.

## Liveless Rooms (joining by code)

RB3Enhanced's Liveless Rooms joins players by a room code instead of an address: each game
logs in to a Rooms server and gets a code, and the server tells joining players where the
host's game is.

**Setup:** turn on **Play online** and **Rooms** (`liveless`, `liveless_rooms`), name player
1's [profile](settings.md#profiles), then restart. **Rooms server** (`liveless_rooms_server`)
is band3's own, `rockband.idiosynchronic.com`, unless you change it to one you run; everyone
joining each other needs the same server. As with [GoCentral](#gocentral-rock-central), ask
RBEnhanced before using theirs. The server knows you by your name alone, so band3 won't log
in while it's blank or "User".

**Test connection**, under **Rooms server** in Settings > Online, connects to the server as
it's typed (saved or not, and without logging in or restarting) and shows your ping to it,
then, for a band3-rooms 0.3.0 or later, its version: `34 ms, v0.3.0`. Select the row for the
details: the round trips it timed, or why it couldn't connect. Another Rooms server (RBEnhanced's,
or an older band3-rooms) shows the ping alone. The ping is to the server, not to the friends
you play with: your game connects to theirs directly.

**Running a server:** [band3-rooms](https://github.com/idio-sync/band3-rooms) is a Rooms
server small enough to run at home: a Docker image (`ghcr.io/idio-sync/band3-rooms`), an
Unraid template, or one program to build with Go. Set its `ROOMS_ADDRESS` to the name players
will reach it by and forward TCP 19532 to it. Everyone then sets **Rooms server** to exactly
that name (with `:port` if it isn't on 19532), or the server refuses the login. The server
only tells games where to find each other: the host still needs UDP 9103 reachable
([Port mapping](#port-mapping)), which band3-rooms checks ([Checking your
port](#checking-your-port)). Its README has every setting.

**The Rooms menu** shows your code, large, to give to players joining you, then **JOIN A
FRIEND**, **CHECK PORT** and **CLOSE**, and small lines with the server, the connection's
state and whether friends can reach your game. Open it with **F10** (`bind_liveless_rooms`),
with **Rooms** in the pause menu (Escape), or once online with **Online Options** →
**Invite Friends** in the overshell.

<img src="images/rooms-menu.png" alt="Over the darkened main menu, Rock Band 3's pause container: YOUR CODE, HOST0001 in large yellow letters, JOIN A FRIEND selected, CLOSE, and 127.0.0.1, logged in" width="400"> <img src="images/rooms-code-entry.png" alt="Join a Friend in the same container: HOST00 typed so far over a 6 by 6 grid of letters and digits, then Delete and Done" width="400">

If the connection drops, band3 reconnects by itself; **RECONNECT** in the menu tries now. It
doesn't retry when the server refused the login: that needs a fix on your side.

**To join someone**, from the menus (not during a song):

1. Open the menu, pick **JOIN A FRIEND**, enter the host's code on the on-screen keyboard (or
   type it) and pick **Done** (Start, or Enter). Codes are 1-8 letters and digits, in either
   case.
2. A banner at the top of the screen follows the join. If your game isn't online yet, band3
   takes it online first, as **Play Online** does. With Rock Band 3 Deluxe that needs
   its standard four slots (guitar or keys, drums, vocals, guitar or keys), or it shows its
   warning in your overshell and the join stops: fix the slots and join again.
3. Your game joins the host's band. Then you both pick Play Now → Quickplay → **Choose
   Songs**; the host waits until the player who joined picks it too.

- **Controls:** the d-pad moves, A picks, B goes back. On the keyboard X deletes a character
  and B gives up.
- **Ports:** joins by code always go to UDP 9103, as RB3Enhanced's do, so the host keeps
  `liveless_port` at 9103 (the menu warns otherwise). `liveless_external_ip` isn't needed:
  the server supplies the public address. Players behind the same public address join over
  the local network.

### Checking your port

Each time your game goes online, band3 asks a band3-rooms server to send a test packet to your
public address, and the Rooms menu's bottom line says what came of it:

- `Port 9103: open`: friends elsewhere can reach your game.
- `Port 9103: closed`: they can't, and a banner says so too. See
  [Port mapping](#port-mapping), then pick **CHECK PORT** to check again (at most every 30 s).
- `Port 9103: this server can't check it`: the server isn't band3-rooms, or is an older one
  (RBEnhanced's has no check).

Through a band3-rooms on your own network, the check always says open, whatever the router
does: it only means something with a server elsewhere. Every line the menu can show:
[internals](dev/integrations-internals.md#rooms-port-check).

### Errors

The Rooms errors that need something from you (in the menu, or a banner):

| Error | |
|---|---|
| `no liveless_rooms_server set` | set **Rooms server** and restart |
| `no IPv4 address for <server>`, `no answer from <server>`, `<server> refused the connection` | check the server's name and the PC's connection; nothing is taking connections there (port 19532 unless it has `:port`), or a firewall is in the way. band3 keeps trying |
| `login refused: check that liveless_rooms_server matches the server's address, and username` | the server closed the connection before giving a code. **Rooms server** must be the name the server knows itself by (not, say, its IP address): fix it and restart |
| `no game with code <code>` | check the code with the host, whose game must be running with Rooms on |
| `a code is 1-8 letters and digits` | the code is empty, too long, or has something other than letters and digits |

Every error and whether band3 retries it: [internals](dev/integrations-internals.md#rooms-errors).
The log's `rooms:` lines follow the connection, each join and each port check.

## LAN Play (joining on the local network)

band3s on the same network find each other by themselves: no code, no server, no router
setup. A game that's hosting shows up in everyone else's **LAN GAMES** list, and picking it
joins its band, through [Liveless](#liveless-online-play) as any other join does.

**Setup:** turn on **Play online** (`liveless`) on every PC, name player 1's
[profile](settings.md#profiles) (the name others see in the list), then restart. **Rooms**
can stay off. **Show this game on the LAN** (`lan_play_announce`) is on by default.

**Hosting:** take your game online (**Play Online** in the overshell, then back out) and
stay in the menus. While you're online with room in your band, band3 tells the network about
your game once a second, under player 1's name. You don't have to pick Find Online Players.
It stops while a song plays, once your band is full, and while your game is in someone
else's band. It's only sent from a private address (10.x, 172.16-31.x, 192.168.x or
100.64-127.x), so a PC on a public address never puts its name on the network. To keep your
game off the list, turn **Show this game on the LAN** off and restart.

**To join a game:**

1. Be online (or let the join take you online) and in the menus, not in a song.
2. Open the Rooms menu with **F10**, with **Rooms** in the pause menu (Escape), or with
   **Online Options** → **Invite Friends**, and pick **LAN GAMES**. Each game shows its
   player's name, how many are in the band and its address. With Rooms off, the menu is
   only the LAN's.
3. Pick the game. A banner at the top of the screen follows the join ("Going online to
   join...", "Joining host..."). With Rock Band 3 Deluxe the join needs its standard four
   slots, as [Rooms](#liveless-rooms-joining-by-code) does.
4. Then you both pick Play Now → Quickplay → **Choose Songs**; the host waits until
   the player who joined picks it too.

**For now each PC plays its own audio.** Everyone plays on headphones: band3 doesn't yet
have guests hear the song from the host's speakers, which needs each guest's song to keep
step with the host's (the next stage of LAN Play). **LAN guests play the song too**
(`lan_guest_audio`) is already in the settings, but does nothing until then.

**Windows Firewall:** the first time band3 listens, Windows asks whether to let it through.
Allow it on private networks: LAN Play's announcements use UDP 9110, and the join itself
Liveless' UDP 9103 (9203 and so on if you changed `liveless_port`). If you declined,
allow band3.exe in Windows Security → Firewall & network protection → Allow an app through
firewall.

**If a game doesn't show:**

- Both PCs need **Play online** on and a restart since. The host has to be online, in the
  menus, with room in its band.
- A Wi-Fi network's guest mode or "client isolation", a VPN, or a network that blocks
  broadcasts hides other PCs. Two PCs on the same wired or Wi-Fi network see each other.
- A PC joined to someone else's band isn't listed until it leaves online.
- A game drops off the list 3 s after its last announcement.
- With several networks, Windows announces on the one it uses to reach the internet.
- band3 can't listen if another program already holds UDP 9110 (the list says so).

How it works, and how to test it: [internals](dev/integrations-internals.md#lan-play).

## Ask to Join

With **Let Discord friends ask to join** (`discord_join`) on, Discord friends join each
other's games without addresses or codes: Discord is the friend list and the invite, and the
game goes through [Liveless](#liveless-online-play). Both players need **Play online**
(`liveless`) and [Discord status](integrations.md#discord-rich-presence) (`discord_enabled`)
on, then restart.

**Off by default for now:** it works against a stand-in for Discord on one PC, but hasn't yet
been tried between two real Discord accounts. Discord's documentation says only approved apps
get join events, so a friend's click may not reach their band3 yet.

**Hosting.** Your Discord profile shows **Ask to Join** on band3's activity while you're in
the menus with room in the band, and band3 knows your public address (from the router, a
Rooms server or `liveless_external_ip`). As for any Liveless host, UDP 9103 has to be
reachable. When a friend asks, a **Join Request** box comes up:

<img src="images/discord-join-request.png" alt="Over the darkened main menu, a Join Request box in Rock Band 3's pause container: Stagehand wants to join your band, a countdown to answer, and Accept and Decline" width="640">

- **Accept** (A) takes your game online if it isn't (with Deluxe, its four-slot rule
  applies), and your friend's band3 joins your band.
- **Decline** (B) turns the request down. So does leaving it 30 s, or starting a song.

Banners at the top of the screen say what's happening, without taking the controller:

<img src="images/discord-join-going-online.png" alt="A banner at the top of the main menu: Discord, Going online..." width="400"> <img src="images/discord-join-joining.png" alt="The friend's game at its main menu, a banner at the top: Discord, Joining a Discord friend's game..." width="400">

**Joining.** With band3 running and in the menus, press **Ask to Join** on a friend's band3
activity in Discord (band3 isn't started for you). When the host accepts, your band3 goes
online by itself and joins. If **Play online** is off, or a song is playing, a banner says so
and the join is dropped: ask again. Then both pick Play Now → Quickplay → **Choose Songs**.

If Discord refuses the join events, band3 logs `Discord: refused the join events` and carries
on with presence alone. More: [internals](dev/integrations-internals.md#ask-to-join).

## GoCentral (Rock Central)

Rock Band 3's online features (leaderboards, Battles, setlists shared with friends, Rock
Central's goals) talked to Harmonix's Rock Central, which closed.
[GoCentral](https://github.com/ihatecompvir/GoCentral) is a fan-run, open source replacement.

**Setup:** name the profile player 1 starts with after yourself ([Profiles](settings.md#profiles)),
turn on **Leaderboards and battles** (`gocentral`), set **Server** (`gocentral_address`) to
the server you'll use, then restart, or do it in the [launcher](settings.md#the-launcher) and
press Play. band3 then sends the game's Rock Central traffic to that server, as RB3Enhanced
does on a console with Xbox Live blocked.

- band3 doesn't come with a server set. Use one you run yourself, from GoCentral's source, or
  one whose operator has said band3 may connect. RBEnhanced's servers (GoCentral and Liveless
  Rooms) are for RB3Enhanced on real consoles and the emulators they approve, and band3 is
  neither: ask them before connecting to one.
- GoCentral knows Xbox players by their name alone, with no password: anyone using your name
  logs in as you. band3 won't connect while player 1's profile is named "User", the first
  profile's name until you change it.
- To see how a connection goes, turn on `log_net_calls` (Settings > Advanced > Logging): the
  log then has each of the game's network calls and each step of its Rock Central login.
