# rexglue 0.11 port stubs

With `BAND3_PORT_STUBS` on (the default on the port branch), CMakeLists.txt
leaves these out of the build. No stand-ins are left here since Milestone E:
what the rest of band3 called in them is rebuilt on v0.11. The headers band3
still compiles against are in `src/sdk_compat/v010/`.

| Left out | Off at run time | Back in |
|---|---|---|
| `Hooks/ring_buffer.cpp` | the Deluxe ring-buffer write-index fix for the emulated GPU (v0.10's CommandProcessor internals, which v0.11 hides). v0.11's emulated GPU boots Deluxe without it; band3's own GPU resets its ring itself | upstream, if the stale-ring hang comes back on the emulated GPU |
| `Input/input_system.cpp` | Its job is done by `src/Input/v011/`: band3's "band3" hid driver, alone in hid.drivers, owns every pad (E: one seat per player over band3's devices and the SDK's SDL driver, with v0.10's player rules, left-out controllers, Deck controls, Stage Kits and Swap to User). The launcher's instrument settings restart band3's HID/MIDI drivers as they change, as on v0.10 (SeatDriver::FollowDriverSettings over DriverSlots; in game they apply at the next start, as on v0.10). A pad's SDL GUID and release number, which v0.11 doesn't give, band3 reads from SDL itself (MatchSdlGamepad), for the Steam Input copy and Santroller Stage Kit rules | not planned |
| (launcher) | Since D the in-game UI, binds and harness input are back, and since "After E" the launcher too (band3 now makes the UI system's ImGui context current for its out-of-frame work). "Every SDK setting" shows the SDK's own "settings" overlay by name (IUISystem::ShowOverlay; the name is its ui.bind.settings hotkey's). Achievement banners are band3's again (Hooks/achievement_hooks.cpp: RB3's write message unlocked quietly through the public achievement manager, so the SDK's toast doesn't fire). | upstream |

Back since Milestone C: band3's GPU is v0.11's "band3" graphics driver
(`src/Render/v011/`: the sync-only GPU, its own Direct3D 12 present with the
overlays, the native picture on it), with `Render/native_view.cpp` (F9, the
native renderer's present) and `Render/scene_capture.cpp`. `renderer` picks
`gpu.driver` at startup: native (the Windows default) runs band3's driver,
emulated and both the SDK's emulated GPU. Under the latter, with renderer both,
band3 draws the native picture over the window through the overlays
(native_view.h's DrawNativeOverlayPicture, uploaded each frame) and F8 switches
between the two pictures, as on v0.10. The emulated GPU's registers can't be
read, so captures there take the gamma ramp from the game's own
D3D__SetRawGammaRamp call (Hooks/gamma_hook.cpp).

Back since Milestone F, no longer stubbed: `game_writes.cpp` with the game:\
routing hooks (`Hooks/game_overlay.cpp`), `Content/content_hooks.cpp` (band3's
items served over the SDK's enumerators), and band3's socket filters around the
SDK's own sockets (`Hooks/net_calls.cpp`).

Milestones are in `docs/superpowers/plans/2026-11-17-rexglue-0-11-milestone-a.md`
and the port notes, `docs/port/rexglue-0.11.md`.
