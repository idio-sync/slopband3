# VR (experimental)

band3 can show Rock Band 3 in a VR headset through OpenXR, on Windows. You see the venue in 3D,
the track as a 3D highway in front of you, and the HUD and menus on panels around it. You play
with your instruments as usual; the headset only changes what you see.

It has been played on a Steam Frame through SteamVR only. Other headsets and OpenXR runtimes
should work but are untested. It's still experimental: expect rough edges (see [Known
issues](#known-issues)).

For contributors: the VR parts of the [native renderer's internals](dev/native-renderer-internals.md).

## Setting it up

1. **Renderer** must be **Native** (Settings > Graphics), the default on Windows. VR doesn't
   work with the emulated GPU.
2. Turn on **Play in VR** in Settings > Display > VR headset (experimental), in the launcher or
   the pause menu. It applies at the next start.
3. **Start SteamVR (or your OpenXR runtime) first, with the headset connected,** and give it
   about a minute to bring its compositor up. If band3 starts SteamVR itself, starting VR
   can fail (`xrCreateInstance failed (-2)` in the log). With a Steam Frame, SteamVR won't
   start a session until the headset is connected.
4. Start band3. The game window shows the left eye.

The first time SteamVR starts on a PC it may run its room setup, which can close band3. Finish
the room setup, then start band3 again.

If VR doesn't come up, look in the log in the `logs` folder beside band3 for lines starting
`vr:`. They say why (`VR is off`) and, when it works, which runtime and headset were found
and at what size. If the runtime ends the session while you play, VR stays off until band3 is
started again.

## Where you are in the venue

**Where you stand** (`vr_viewpoint`, on the same page) picks your place during songs. It
takes effect at once.

- **Game camera** (the default): you stand where the game's camera is and see the venue in 3D
  through a large window in front of you, with darkness around it, as in a 3D cinema. Each
  camera cut fades through black. The window keeps its size at every cut, so a narrow shot is
  magnified and its depth flattened, as through a long lens. This is the lightest on the GPU.
- **Front row**: at the barrier in front of the stage, facing the band.
- **On stage**: among the band, facing the audience.
- **Behind the crowd** (`venue`): behind and above the audience.

The last three are found in each song's venue from where the band and the crowd are, and stay
put whatever the game's camera does. They draw the whole band and every crowd at once, which
costs much more (see [Performance](#performance)). The band members stay on their spots at camera
cuts instead of jumping to each shot's marks (**`vr_hold_band`**), and crowd members right next
to you aren't drawn so you don't stand inside one (**`vr_crowd_clear`**).
**`vr_viewpoint_offset`** moves the spot, as `right,ahead,up` in metres and an optional turn in
degrees, e.g. `1,-0.5,0.3,15`.

Menus and loading screens are always seen through the game camera's window.

## The track and the HUD

- **The track** is a 3D highway in front of you (**`vr_track_3d`**), its strikeline 1.2 m ahead
  and 0.3 m below your eyes. **`vr_track_forward`**, **`vr_track_down`**, **`vr_track_scale`**
  and **`vr_track_pitch`** move, size and tilt it. Several players' tracks sit side by side as
  on the screen.
- **The HUD** is split into pieces (**`vr_hud_split`**): the band meter beside the track's left
  edge, the score and stars beside its right, and the lyrics, vocals and song title in a strip
  above the window. **`vr_lyrics_height`** (through the window) and **`vr_lyrics_elevation`**
  (from a fixed viewpoint) move that strip.
- **Menus and the pause menu** show on a flat panel 1.8 m ahead (**`vr_hud_distance`**).

The panel and the window are placed where you first faced. Recentering in the headset (SteamVR's
own recenter) moves them in front of you again, and so does changing **`vr_hud_recenter`**
either way.

## Settings worth knowing

Settings > Display > VR headset (experimental) has the four you're most likely to want: **Play in
VR** (`vr`), **Where you stand** (`vr_viewpoint`), **Window width** (`vr_window_width`) and **Eye
resolution** (`vr_eye_scale`); the last three show once VR is on. The rest are in Settings >
Advanced > Developer settings, under Native renderer, by their names. They take effect at once unless noted. The
[settings reference](settings-reference.md) has every `vr_` setting.

| Setting | Default | What it's for |
|---|---|---|
| `vr` | off | VR itself. Applies at the next start |
| `vr_viewpoint` | `game_camera` | where you stand during songs (above) |
| `vr_window_width` | `100` | how wide the game camera's window looks, in degrees. Past ~100 the Steam Frame clips its inner edge |
| `vr_eye_scale` | `0.8` | each eye's resolution from a fixed viewpoint, for GPU time; 1 is full |
| `vr_window_dim` | `1` | how dark it is around the window, 0 (the venue shows) to 1 (black) |
| `vr_window_max_squeeze` | `2` | how far a close-up's depth may be flattened to fill the window; narrower shots fill only its middle |
| `vr_cut_fade_ms` | `120` | the fade to black at each cut; 0 cuts straight |
| `vr_game_rate` | `auto` | the game runs at the headset's refresh rate while in VR, so the camera moves every refresh |
| `vr_world_scale` | `1` | how much smaller than life the venue looks |

## Performance

Measured once, on a Radeon R9700 with a Steam Frame at 144 Hz (6.9 ms a frame):

- **`game_camera`**: about 3.9 ms a frame. Fits 144 Hz comfortably.
- **`front_row`, `on_stage`, `venue`**: about 7.6–8 ms a frame, too slow for 144 Hz but within
  120 Hz's 8.3 ms. Set the headset to 120 Hz for these, or lower **`vr_eye_scale`**. A later
  change that spreads the crowd's drawing over two frames (**`vr_impostor_frames`**) saves
  about 0.8 ms more but hasn't been timed in a headset yet.

When frames miss the headset's refresh, the log has a `vr: slow` line saying where the time
went, at most once a second.

## Known issues

- From `on_stage`, the audience is very dark, and the crowd members are flat pictures facing
  the game's camera rather than you.
- Particles (sparks, smoke) are flat pictures facing the game's camera.
- Depth of field, motion blur and the spotlights' haze aren't drawn in the headset.
- The lyrics strip may sit too high above the window; lower it with `vr_lyrics_height`.
- Menus that fill the screen (Play a Show's intro, calibration) show on the panel with nothing
  of the venue around them.
- No motion controllers: use your instruments or a controller as without VR.
- Windows only.

Please [report](settings.md#pause-menu-and-in-game-settings) anything else you find.
