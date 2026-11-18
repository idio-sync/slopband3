# rexglue 0.11 port stubs

With `BAND3_PORT_STUBS` on (the default on the port branch), CMakeLists.txt
leaves these out of the build, and the `.cpp` files here stand in for what the
rest of band3 calls in them: each does nothing and answers "off". The headers
band3 still compiles against are in `src/sdk_compat/v010/`.

| Left out | Off at run time | Back in |
|---|---|---|
| `Hooks/ring_buffer.cpp` | the Deluxe ring-buffer write-index fix for the emulated GPU (v0.10's CommandProcessor internals, which v0.11 hides). v0.11's emulated GPU boots Deluxe without it; band3's own GPU resets its ring itself | upstream, if the stale-ring hang comes back on the emulated GPU |
| `Input/input_system.cpp` | Since B, band3's instruments are v0.11's "band3" hid driver (`src/Input/v011/`) and the player reads go through v0.11's input system (`game_input.cpp`); since D the mouse in menus and keyboard search are back. Still off: band3's player assignment (left-out controllers, Deck controls, Swap to User's remap) and live driver restarts on settings changes | a decision: band3 owning every pad |
| (launcher) | Since D the in-game UI, binds and harness input are back; the launcher is wired but off, since nothing of band3's draws before the title on v0.11.0. Also off: "Every SDK setting", achievement banners | the pre-title draw |

Back since Milestone C: band3's GPU is v0.11's "band3" graphics driver
(`src/Render/v011/`: the sync-only GPU, its own Direct3D 12 present with the
overlays, the native picture on it), with `Render/native_view.cpp` (F9, the
native renderer's present) and `Render/scene_capture.cpp`. `renderer` picks
`gpu.driver` at startup: native (the Windows default) runs band3's driver,
emulated and both the SDK's emulated GPU, under which the native renderer is
the native view's, captures' and `screenshot native`'s, and F8 has nothing to
switch (the window's picture is the startup driver's). Gamma reads of the
emulated GPU's registers are gone (captures under it have no ramp).

Back since Milestone F, no longer stubbed: `game_writes.cpp` with the game:\
routing hooks (`Hooks/game_overlay.cpp`), `Content/content_hooks.cpp` (band3's
items served over the SDK's enumerators), and band3's socket filters around the
SDK's own sockets (`Hooks/net_calls.cpp`).

Milestones are in `docs/superpowers/plans/2026-11-17-rexglue-0-11-milestone-a.md`
and the port notes, `docs/port/rexglue-0.11.md`.
