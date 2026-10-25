# Windows Wi-Fi hotspot — design

Date: 2026-10-25. Status: design agreed in chat, not yet built.

## Intent

band3 already runs a Wi-Fi network of its own on the Steam Deck (`wifi_hotspot`,
`src/Lights/hotspot.h`), so the wireless Stage Kits (Pico W) have something to join
where there's no Wi-Fi. This brings the same feature to Windows PCs that have Wi-Fi.

The case that matters: **a Windows laptop taken to a party somewhere else, with no
internet at all.** One setting on, and while band3 runs the laptop makes its own
network. The Stage Kits join it and get their light cues; guests' phones join it and
open the song library page from the Music Library's QR code. Nobody touches Windows
settings or installs anything.

## Goals

- `wifi_hotspot` works on Windows 10 and Windows 11 PCs whose Wi-Fi card supports it,
  with **no internet connection and no other network present**.
- The Stage Kits on the hotspot get the lights broadcasts.
- Phones on the hotspot can reach band3's web page (song library, /karaoke, etc.).
- While the hotspot is on, the Music Library shows a note beside the QR code telling
  guests which network to join and its password. On both Windows and the Steam Deck.
- Clear words in Settings when it can't work (card can't do it, came up on 5 GHz,
  firewall blocking phones, no password).

## Non-goals

- Sharing internet to the devices that join.
- Choosing the Wi-Fi band or channel (Windows doesn't let an app do that for this
  kind of network; see below).
- PCs without Wi-Fi, or Wi-Fi cards that can't run a network of their own.
- Changing how the Deck hotspot itself works (only the QR note is added there).

## Anti-goals (a failure even if it technically works)

- Needs admin rights, a driver install, or a fake network adapter to start.
- Leaves a network running after band3 quits or crashes.
- Changes anything for someone with the setting off: the QR and lights behave exactly
  as today.
- Silently changes Windows Firewall or other system settings.

## Decided

**Mechanism: Wi-Fi Direct "legacy" mode, not Windows Mobile Hotspot.** Windows'
Mobile Hotspot (`NetworkOperatorTetheringManager`) is built to share an existing
connection and, per Microsoft's own answers, won't start with none — which is the
main use case. Wi-Fi Direct's legacy mode (`WiFiDirectAdvertisementPublisher` with
`Advertisement.LegacySettings`: `IsEnabled`, `Ssid`, `Passphrase`) makes an ordinary
WPA2 network any device can join, needs no upstream connection, and has been in
Windows since Windows 10 1507, so it covers both 10 and 11 through the same WinRT
calls (C++/WinRT). The network belongs to band3's process: it goes down when band3
quits or crashes, so there's nothing to clean up after a crash.

Mobile Hotspot is only added as a fallback if the laptop test (below) shows Wi-Fi
Direct can't hand out addresses or won't come up on 2.4 GHz.

**Settings: the same three cvars**, `wifi_hotspot`, `wifi_hotspot_name`,
`wifi_hotspot_password`, with their descriptions (and docs/settings-reference.md)
reworded so they're no longer Steam Deck only. Still won't start without a valid
password. Same status model as `hotspot::Status` (Off / Starting / On with name and
address / Problem in words), shown in Settings as today.

**Lifecycle**: starts with `lights::Start` when the setting is on, follows setting
changes from the Settings screen (`hotspot::Follow`), stops at `lights::Stop` / exit.
Not under the test harness (as on the Deck).

**Leaves other Wi-Fi alone.** If the laptop is also on a home network it stays on it
where the card supports both at once; if the card can't, say so as a Problem rather
than dropping the home network.

**Music Library note**: while band3's hotspot is On (either platform), a note beside
or under the Music Library QR (`src/Net/song_pick_qr*.{h,cpp}`) reads along the lines
of "Join Wi-Fi: <name> · Password: <password>", in the QR caption's existing font and
styling. With the hotspot off, the QR is unchanged and no note shows. Showing the
password is the user's explicit choice.

**QR address**: while the hotspot is On, the QR points at band3's address on the
hotspot network, not the default route's. Today the address comes from
`net::LocalAddress()` (default route, then "first other network"), and on Windows
`LocalInterfaces()` returns nothing, so with no internet the QR would have no address.

**Lights broadcasts on Windows**: `net::LocalInterfaces()` / `OtherNetworkBroadcasts()`
(`src/Net/broadcast_addresses.{h,cpp}`) are empty on Windows today, so broadcasts never
reach a network the default route doesn't. Implement them on Windows
(`GetAdaptersAddresses`) so `lights.cpp`'s `BroadcastsNow()` reaches the hotspot's
subnet, and `LocalAddress()`'s fallback works on Windows too.

**Firewall**: Windows will likely treat the hotspot as a Public network, and band3's
web server may be blocked there. band3 detects this and says so in Settings ("allow
band3 on public networks" or equivalent) rather than adding a rule itself (that needs
admin).

## Unknowns the laptop test settles (do this first, as a throwaway spike)

The user has a Wi-Fi laptop with this repo on it and runs a Claude session there; the
dev machine is a VM with no Wi-Fi. So the on-hardware checks are done by that laptop
session, with the user doing the physical parts (joining a phone, powering a Pico W).
The spike and its checklist live in the repo so that session can pick them up, and its
findings come back as a committed results file (or text the user pastes back). The
plan waits on those results before the build.

Claude's call: write the spike as a Windows PowerShell 5.1 script that calls the WinRT
Wi-Fi Direct API directly, so the laptop needs no compiler or band3 build. Only the
real feature is C++/WinRT. A small standalone program that starts a
Wi-Fi Direct legacy network with a given name/password, run on that laptop with no
network cable and no other Wi-Fi, should answer:

1. Does it start with no connection at all, and without admin?
2. Do joining devices (a phone, a Pico W) get addresses from Windows (DHCP), and from
   what range? What's the laptop's own address on it, and how does band3 find which
   adapter/address belongs to the hotspot?
3. Which band/channel does it come up on, alone and while also on a 5 GHz home network
   (single-radio cards likely share the home network's channel; a Pico W can't see
   5 GHz)? Can band3 detect the band to report it?
4. Is the SSID exactly what was set, or does Windows add a `DIRECT-xx-` prefix?
5. Is the network Public in the firewall, and does the phone reach a local HTTP server
   on it?
6. Does it keep running while the app is minimized / in the background for a long
   session?

If 2 or 3 fail, try Mobile Hotspot for that case and bring the result back before
building.

## Calls made after review (Claude's, not yet confirmed by the user)

- **Adapter listing only reaches the hotspot.** The Windows `LocalInterfaces()` work is
  used only while band3's hotspot is On, and only for the hotspot's own adapter. Lights
  broadcasts don't start going to Hyper-V/WSL/VPN/VirtualBox subnets, and the QR's
  address doesn't change, for anyone with the setting off.
- **5 GHz and the firewall are warnings, not failures.** The hotspot stays up, since
  phones still work on 5 GHz and the kits still work when the firewall blocks phones.
  `hotspot::Status` gains a warning text alongside kOn (both platforms), shown on the
  Settings status line; the QR note still shows.
- **The note shows only when joining devices get addresses.** On the Deck that means
  DHCP, not link-local (`Status::link_local`), since phones may not stay on a network
  that gives them no address. On Windows it depends on spike point 2.
- **Spike failures, other than 2 and 3:**
  - Needs admin, or won't start with no connection (point 1): stop and report back
    rather than work around it.
  - Windows prefixes the SSID (point 4): accept it. The Settings status line and the QR
    note show the real network name, and the kits are set to join that name.
  - Phones can't reach the server even with the firewall allowing it (point 5): stop
    and report back.
  - The network drops in the background (point 6): band3 restarts it on its own, and
    says so in the status line.

## As built (2026-10-25)

- `src/Lights/wifi_direct_network.{h,cpp}`: the publisher (C++/WinRT, compiles under
  band3's clang; links `windowsapp`, `iphlpapi`) and the address lookup
  (`GetAdaptersAddresses`). `hotspot_windows_plan.{h,cpp}`: the pure parts (which
  adapter, its address and broadcast, problem texts), with
  `tests/hotspot_windows_plan_test.cpp`. `hotspot.cpp`'s `WindowsRunner` runs it,
  restarting it up to 3 times in a row if Windows stops it.
- Instead of a Windows `LocalInterfaces()`, the hotspot's own `Status` carries its
  address and broadcast: lights.cpp's `BroadcastsNow` adds the broadcast, and the QR
  uses the address while `PhonesCanJoin`. Nothing changes with the setting off.
- The settings rows' `linux_only` + `deck_only` became `hotspot`: shown on a Deck
  running Linux, and on Windows off a Deck (Proton has no Wi-Fi Direct).
- The join note is two lines above the caption, "WI-FI: <name>" and
  "PASSWORD: <password>", in the game's font where it has every character as typed,
  else ImGui's.
- Seen on the dev VM's Realtek 8832CU (`tools/wifi_direct_check.ps1`): starts without
  admin, adapter "Microsoft Wi-Fi Direct Virtual Adapter #2" at 192.168.137.1/24, SSID
  as set. No device joined there yet.

Not done yet, waiting on the laptop run:
- The firewall warning: the dry run showed no connection profile at all for the
  Wi-Fi Direct adapter, so how Windows Firewall treats it is unknown until a phone
  tries the page.
- The 5 GHz warning: no way found yet to read the band of the network; the run says
  whether it matters.
- Seeing the note on screen in game.

## Left to the builder

- Code layout: Windows implementation alongside the nmcli one behind the existing
  `hotspot.h` interface, pure/testable pieces in the style of `hotspot_plan.{h,cpp}`
  with unit tests.
- How the WinRT publisher is hosted (its own thread, as nmcli runs on one today).
- Exact problem texts, and the note's exact wording and placement, checked on screen
  for readability from a distance.
- How firewall blocking is detected.
- Whether the Settings status line shows the band when it's known.
