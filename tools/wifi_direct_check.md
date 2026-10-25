# Windows hotspot check (Wi-Fi Direct)

What a Claude session (or a person) on a Wi-Fi laptop does to settle the unknowns in
docs/superpowers/specs/2026-10-25-windows-wifi-hotspot-design.md before band3's
Windows hotspot is trusted. tools/wifi_direct_check.ps1 does the PC side and writes a
report; the person at the laptop does the physical parts.

Run it from the repo root, in Windows PowerShell 5.1, **not as admin**:

    powershell -ExecutionPolicy Bypass -File tools\wifi_direct_check.ps1 -Minutes 10

It makes a network `band3`, password `band3test` (`-Name`, `-Password` change them),
and serves a test page on port 8321.

Already seen on the dev machine (2026-10-25, Windows 10 19045, a Realtek 8832CU USB
adapter): started without admin while on Ethernet; Windows made "Microsoft Wi-Fi Direct
Virtual Adapter #2" at 192.168.137.1/24. No device joined there.

## Run 1: the party case (no internet at all)

1. Unplug any network cable and disconnect from every Wi-Fi network (Wi-Fi on, but not
   joined to anything). Check that the report says "No default route".
2. Start the script.
3. On a phone: join `band3` with `band3test`.
   - Is the name exactly `band3`, or prefixed like `DIRECT-xx-band3`?
   - Does the phone say it got connected, or complain about no internet? Android: does
     it offer to stay connected?
   - In the phone's Wi-Fi details for the network, what IP address did it get, and
     does it show 2.4 GHz or 5 GHz (or a channel number)?
4. On the phone, open the address the script printed (`http://192.168.137.1:8321/`).
   Did the page load? (The report logs `PAGE HIT` lines.) If Windows pops a firewall
   prompt, note which networks it offered, and answer **Cancel** the first time to see
   whether the page is blocked, then run again and allow it.
5. Power a Stage Kit (Pico W) whose firmware joins `band3` / `band3test`, or set it to.
   Does it join? (The report logs `DEVICE JOINED` lines with addresses.)
6. Leave it running to the end with the script's window minimized. Note any
   `PUBLISHER STATUS CHANGED` lines.

## Run 2: also on a home network

1. Join the laptop to a Wi-Fi network, ideally a 5 GHz one, and start the script again.
2. Does the laptop stay on the home network while `band3` is up (the report's `netsh
   wlan show interfaces` sections)?
3. On the phone: is `band3` now on 2.4 GHz or 5 GHz? Can the Pico W still join it?

## Send back

Each run's report file (the script prints its path at the end), plus the answers to
the questions above, as `docs/superpowers/specs/2026-10-25-windows-wifi-hotspot-results.md`
committed on a branch (or pasted back to the session that wrote the design).
