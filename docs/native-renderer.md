# Native renderer

band3's own renderer draws the game's picture, by default on Windows with no emulated Xbox
360 GPU at all. This page covers choosing it, its settings and what still differs from the
game's picture. [Native renderer internals](dev/native-renderer-internals.md) has how it
works and the measurements behind its defaults, and [Render checks](dev/render-checks.md) how
it's checked against the game.

## Choosing the renderer

`renderer` (Settings > Graphics, on the launcher or in game) picks what draws the game's
picture:

| `renderer` | In Settings | |
|---|---|---|
| `native` | Native | band3's own renderer alone, at the window's size, under the SDK's overlays. There's no emulated GPU ([below](#renderer-native-no-emulated-gpu)). The default on Windows, and on a Steam Deck (its [presets](settings.md#steam-deck)) |
| `emulated` | Emulated | the emulated Xbox 360 GPU (the SDK's xenos plugin) alone. The default elsewhere: on Linux the native renderer has run on a Steam Deck (Vulkan, RADV), not yet on other drivers |
| `both` | Both (debug) | the two side by side, the native picture shown; **F8** (`bind_renderer`) switches to the emulated GPU's picture and back. For comparing them; it costs the GPU both |

- A change to or from `native` applies at the next start (the launcher's Play restarts band3
  for it); between `emulated` and `both` it applies at once.
- F8 only switches the picture under `both`; under the others it logs why not.
- A build that can present with neither Direct3D 12 nor Vulkan runs `native` as `emulated`.
- The log names each run's renderer (`renderer native: ...`, `renderer emulated: ...`,
  `renderer both (debug): ...`).

### Which settings apply

| Group (Settings > Display and Graphics, on the launcher and in game) | `native` | `emulated` | `both` |
|---|---|---|---|
| Display: monitor, window mode, resolution, aspect (`present_letterbox`), frame rate cap (`frame_cap`) | yes | yes | yes |
| Native renderer (Band3 → Graphics → Native): `native_fill_window`, `native_view_msaa`, `native_anisotropic`, `native_max_height`, `native_post_effects` | yes | no | yes |
| Emulated GPU, the plugin's own (Every SDK setting: GPU): `resolution_scale`, `swap_post_effect` (FXAA), `anisotropic_override`, `vsync` (shown with the frame cap off, which turns it off otherwise) | no | yes | yes (the emulated picture) |
| Emulated GPU, band3's (Band3 → Graphics → Emulated): `emulated_gpu_while_native` | no | no | yes |
| Game (Band3 → Graphics): `rnd_sync`, `background_fps`, `disable_hair_shader`, `disable_approximate_lights` | yes | yes | yes |
| `compress_character_textures` | no: ignored ([below](#renderer-native-no-emulated-gpu)) | yes | yes |

The launcher and the in-game settings show only the rows for the chosen renderer. The emulated
GPU's own settings belong to its plugin, which a `native` run doesn't load, so after switching
to `emulated` or `both` they appear once band3 restarts.

Art saved in the Art Library and character portraits are right under every renderer. With
`emulated` they need no setting; `compress_character_textures` outfits still need the SDK's
`readback_resolve`. ([Details](dev/render-checks.md#art-and-portraits).)

## Presenting

- **Zero-copy.** On Windows frames reach the window without leaving the GPU. Elsewhere, or with
  `native_view_backend` cpu, each frame is read back and uploaded. The log says which
  (`native present: zero-copy` or `uploading each frame`).
- **Phase lock** (`native_phase_lock`). With `frame_cap` at the display's rate (`display`, or a
  number matching it), the cap's beat is moved so each frame reaches the window a set time
  before the refresh that shows it, rather than wherever the cap's clock happens to fall
  against the display's.
- **Pacing** (`native_present_pacing`). Each frame is handed to the window a steady delay after
  it's drawn, never more than a frame, so motion steps evenly. It applies where the phase lock
  can't help: at 60 Hz, to a cap the lock can't steer (such as 100 on a 120 Hz display), and
  with `native_phase_lock` off. It's skipped on variable refresh displays, with `frame_cap`
  `auto`, and where frames already arrive ahead of their refresh, as it would only add lag.
- **Stalls.** If the GPU hasn't finished a frame in 2 s, the window keeps its last frame until
  it does.
- **Sound effects** (`audio_xapo_nonblocking`). Not the renderer's, but it sets the slowest game
  frames: band3 answers RB3's per-frame "is this voice still playing?" with the newest result
  the audio thread set, without waiting for its next pass.

Under `both`, `emulated_gpu_while_native` sets what the emulated GPU still does while the
native picture shows:

| Mode | |
|---|---|
| `skip_draws` (default) | skips the draws nobody sees; after F8 back to emulated its picture is the game's within a few frames |
| `full` | draws everything; without a frame cap its frames stall now and then |
| `swap_only` | test and performance mode: only what the game waits on. After F8 back, outfits and portraits RB3 drew once may be black until it draws them again |

RB3 composes a band's outfits once, in the main menu, so switching to the native picture after
that (`emulated` to `both` in game) shows them wrong until RB3 composes them again.

### What still differs

Every kind of screen the render checks go through matches the game's picture. The exceptions:

- **Lens flares aren't occluded:** one behind a character or the set still draws, where a 360
  dims or hides it ([why](dev/native-renderer-internals.md#lens-flares-and-occlusion-queries)).
- **Edges above 720p:** the world is drawn single-sampled at the window's size, as RB3 draws it
  at 720p, so its edges shimmer a little where the emulated GPU's stretched picture blurs them.
- **120 Hz:** at `video_mode_refresh_rate` 120 it shows about two in three of the game's frames
  in a song, where at 60 Hz it shows nearly all.
- **F8 back to emulated:** a texture pass RB3 stops drawing while the native renderer is on
  shows what the emulated GPU last drew in it.
- **Not checked:** the store and other online screens, RB3's error screens drawn over
  everything (`ModalDraw`), screens no script reaches, and Linux drivers other than the Steam
  Deck's.


### Settings

| Setting | |
|---|---|
| `renderer` (Band3 → Graphics) | `native` (the default on Windows), `emulated` (the default elsewhere) or `both` ([above](#choosing-the-renderer)) |
| `emulated_gpu_while_native` (Band3 → Graphics → Emulated) | with `renderer` both and the native picture shown: `skip_draws` (the default), `full` or `swap_only`, as above |
| `native_fill_window` (Band3 → Graphics → Native) | the game drawn at the window's shape rather than 16:9 with black bars ([below](#filling-the-window)); on by default |
| `native_max_height` (Band3 → Graphics → Native) | the most lines the native renderer draws: a taller window's picture is drawn this tall and scaled up, for 4K on a GPU that can't keep up. 0 (the default) draws at the window's size |
| `native_anisotropic` (Band3 → Graphics → Native) | anisotropic filtering, counted as `anisotropic_override` counts it: 0 off, 1 to 5 for 1x to 16x. -1 (the default) follows `anisotropic_override` where the emulated GPU runs, so the two pictures match, and keeps the game's own samplers under `native` |
| `native_view_msaa` (Band3 → Graphics → Native) | the samples a pixel of the overlay (the track, the HUD, menus drawn after the world), the only part RB3 multisamples: 2 (the default) as RB3 does, 4 smoother, 1 none |
| `native_post_effects` (Band3 → Graphics → Native; the launcher's Graphics → Performance) | the camera's post-processing effects: bloom (and glare), depth of field and camera motion blur. On by default; off leaves them out for a slower GPU, from the next frame. The composite still runs for the rest of RB3's picture (the venue's colour matrix, the spotlights' haze, soft particles, film grain, trails), and with none of those on a frame is resolved as it was drawn |


The rest are in Settings > Advanced > Native renderer, described in the
[settings reference](settings-reference.md#native-renderer). Most are there to compare or
measure; leave them at their defaults. Three to know about:

- `native_present_pipeline`: keep it off. It hangs AMD GPUs and grows video memory.
- `native_world_ahead`: on by itself on an integrated GPU (one that shares the system's
  memory, as a laptop's does) and on a Steam Deck (`native_world_ahead_auto`, on by default).
  It draws each world frame's venue right after that frame, which cuts latency and repeated
  frames there. Other GPUs leave it off, as it made things worse on a fast discrete GPU at
  120 Hz. `native_world_ahead = true` in `band3.toml` (or in Settings > Advanced > Native
  renderer) turns it on for any GPU; `native_world_ahead_auto = false` leaves it to that
  alone. The log says which applied. On Linux it does nothing unless
  `native_upload_pipeline` is off too. ([Numbers](dev/native-renderer-internals.md#native_world_ahead-measurements).)
- `native_slow_frame_ms`, `game_stall_log_ms`: log native frames slower than 12 ms and game
  frames slower than 100 ms, with where the time went.

## Filling the window

RB3 draws 16:9. With `native_fill_window` on (the default, Fill the window in Settings >
Display), the native renderer has it draw at the window's shape instead, with no black bars:

- A wider window (21:9, 32:9) shows more of the venue to the sides.
- A taller one (16:10, 4:3) shows more above and below, at 16:9's width.
- The HUD, the highways and the menus keep their size and shape in the middle 16:9; with
  more players the highways stay there too.
- Menu art drawn a little past 16:9's edges (the player bar, header banners, the results
  banner) is stretched out to the window's edge. The song list is the exception: it looks as
  it does at 16:9, with the background at the sides.

It changes what the game's cameras see, so nothing is missing at the new edges, and resizing
the window applies at once. Only the native renderer's picture fills the window: the emulated
GPU's stays 16:9, letterboxed or stretched by `present_letterbox`. The test harness's 1280x720
windows keep the render checks at 16:9.

All 32 venues were checked at 32:9. Not right yet: one orthographic camera draws to the
screen; it isn't widened, and what it draws hasn't been identified.

## Renderer native: no emulated GPU

With `renderer` native band3 doesn't load the emulated GPU at all: the native renderer is the
only picture, on the SDK's presenter with its overlays (F3, band3's menus and the rest), and
band3's own sync-only GPU answers what the game waits on and draws nothing. What a player
may notice:

- `emulated_gpu_while_native` doesn't apply, and F8 only logs that it needs `both`.
- `compress_character_textures` is ignored: with nothing drawing the outfits in guest memory, a
  created character's outfit and skin came out black.
- A GPU hang ends band3, with the crash trace: there's no device recovery to fall back on. The
  next start suggests `renderer = emulated`.
- While the window is minimized nothing is drawn; restored, the next whole frame shows a frame
  or two later. Under `both` it draws on while minimized.
- With the frame cap on (the default) the cap paces the game; off, the vertical blank paces it
  at `video_mode_refresh_rate`, unless `native_vblank_free_running` is on.
- Creating a character takes about 0.6 s longer, as the portrait is drawn again on the CPU.

How it's built, the harness's view of it and the `sync gpu:` log lines are in
[Render checks](dev/render-checks.md#renderer-native-no-emulated-gpu).

## Render checks

The native renderer is checked against the game's picture with scripts in the test harness:
see [Render checks](dev/render-checks.md).
