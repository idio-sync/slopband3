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
| `Input/input_system.cpp`, `mouse_menus_driver.cpp`, `keyboard_search_driver.cpp` | band3's input system: instruments (Xbox 360/One, PS3/Wii, WinUSB, MIDI), the virtual instrument, mouse in menus, keyboard search; the SDK's own hid drivers read the pads | B: band3 input as v0.11 `hid` drivers |
| `Content/content_hooks.cpp` | band3's live content offered to the game (customs from `content_folders`), save-import content | F: content and online on v0.11 |
| `game_writes.cpp` | game:\ copy-on-write overlay: game:\ is the SDK's read-only game mount, so Deluxe's writes fail | F |
| (no file; `band3::sdk::NativeSocket`) | band3's own socket handling: the game's sockets go to the SDK's exports as they are (Rock Central works as on plain v0.11), so Liveless's port shifts and receives, and the Rooms NAT punch, are off | F |
| (no file; dialogs not made) | launcher, pause menu, in-game settings, Instrument Lab, song-list QR, FPS counter, banners, key binds | D: launcher and in-game UI |

Milestones are in `docs/superpowers/plans/2026-11-17-rexglue-0-11-milestone-a.md`.
