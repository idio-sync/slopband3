# rexglue 0.11 port stubs

With `BAND3_PORT_STUBS` on (the default on the port branch), CMakeLists.txt
leaves these out of the build, and the `.cpp` files here stand in for what the
rest of band3 calls in them: each does nothing and answers "off". The headers
band3 still compiles against are in `src/sdk_compat/v010/`.

| Left out | Off at run time | Back in |
|---|---|---|
| `Render/sync_gpu/*` (native-only GPU) | `renderer native` and `both`: the game runs on the SDK's emulated GPU | C: band3's GPU as a v0.11 Xenos graphics driver |
| `Render/native_view.cpp` | the native renderer's picture, F9 native view, present pacing | C |
| `Render/scene_capture.cpp` | scene capture for the native renderer, gamma reads | C |
| `Hooks/ring_buffer.cpp` | the Deluxe ring-buffer write-index fix (emulated GPU) | C (or upstream) |
| `Input/input_system.cpp` | Since B, band3's instruments are v0.11's "band3" hid driver (`src/Input/v011/`) and the player reads go through v0.11's input system (`game_input.cpp`); since D the mouse in menus and keyboard search are back. Still off: band3's player assignment (left-out controllers, Deck controls, Swap to User's remap) and live driver restarts on settings changes | a decision: band3 owning every pad |
| (launcher) | Since D the in-game UI, binds and harness input are back; the launcher is wired but off, since nothing of band3's draws before the title on v0.11.0. Also off: "Every SDK setting", achievement banners | the pre-title draw |

Back since Milestone F, no longer stubbed: `game_writes.cpp` with the game:\
routing hooks (`Hooks/game_overlay.cpp`), `Content/content_hooks.cpp` (band3's
items served over the SDK's enumerators), and band3's socket filters around the
SDK's own sockets (`Hooks/net_calls.cpp`).

Milestones are in `docs/superpowers/plans/2026-11-17-rexglue-0-11-milestone-a.md`
and the port notes, `docs/port/rexglue-0.11.md`.
