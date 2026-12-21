# Native renderer

band3's own renderer draws the game's picture with the game's own shaders and no emulated Xbox
360 GPU. It's the default on Windows and on a Steam Deck. It's faster than the emulated GPU,
draws at the window's resolution instead of the console's 720p, and fills ultrawide windows.
It's checked pixel by pixel against the emulated GPU's picture.

For contributors: [internals](dev/native-renderer-internals.md) and
[render checks](dev/render-checks.md).

## Choosing the renderer

**Renderer** (`renderer`, Settings > Graphics) is one of:

- **Native**: the native renderer alone. The default on Windows and on a Steam Deck.
- **Emulated**: the emulated GPU. The default on other Linux machines, where the native renderer
  is untested (it runs on the Deck's Vulkan driver, RADV).
- **Both (debug)**: both, with **F8** switching pictures. For comparing them; it costs the GPU
  both. It isn't in the list: set `renderer = "both"` in band3.toml, or start band3 with
  `--renderer=both`. Settings > Advanced > Graphics then has **Emulated GPU's work**.

Changing to or from Native restarts band3 at Play.

**If the picture is wrong or band3 crashes,** try Emulated, and please
[report it](settings.md#pause-menu-and-in-game-settings). A GPU hang under Native ends band3,
and the next start suggests switching.

### Which settings apply

Settings shows only what the chosen renderer uses. The emulated GPU's own settings (resolution
scale, FXAA, vsync) appear after band3 restarts on Emulated.
[The full table](dev/render-checks.md#which-settings-apply).

## Settings

In Settings > Display and Settings > Graphics:

- **Picture shape** **Fill** (`native_fill_window`, the default): draws at the window's shape,
  with no black bars ([below](#filling-the-window)). **Keep 16:9** and **Stretch** don't.
- **Render size cap** (`native_max_height`, 0): the most lines drawn; a taller window's picture
  is scaled up. 0 draws at the window's size.
- **Sharper scaling (FSR)** (`native_fsr`, off): with a render size cap, scales the picture up
  to the window with AMD FidelityFX Super Resolution 1 (edge-adaptive upscaling, then
  sharpening) rather than stretching it, for sharper edges and text. **FSR sharpening**
  (`native_fsr_sharpness`, 90%) sets how much. A 4:3 window, VR and the CRT output keep their own
  scaling. Windows needs the FSR shaders built for Direct3D 12 (`tools/shaders/build_shaders.py
  fsr.hlsl`); a build without them logs `native_fsr: no FSR` and stretches as before.
- **Bloom, depth of field, motion blur** (`native_post_effects`, on), and with it on each of them
  alone: **Bloom** (`native_bloom`), **Depth of field** (`native_depth_of_field`) and **Motion
  blur** (`native_motion_blur`), all on.
- **Texture filtering** (`native_anisotropic`) and **Anti-aliasing** (`native_view_msaa`, 2 as
  RB3 does). Anti-aliasing smooths the HUD, tracks and menus only: RB3 draws the venue and band
  without it.
- **Edge smoothing (FXAA)** (`native_fxaa`, off): smooths the venue's and band's edges for well
  under a millisecond of GPU work, a little softer.
- **Keep shadows soft** (`native_soft_shadows`, off): with **Shadows** above the game's 512x512,
  the self-shadows' edges stay as soft as the game's rather than getting harder.
- **Per-pixel lighting** (`native_per_pixel_lighting`, off): lights per pixel what the game
  lights per vertex. The drum kits change most: cymbals get round, smooth highlights instead of
  triangular ones, and shells and stands get glints. Venues, the crowd and the band look the
  same. Not how the game looks.
- **Less colour banding** (`native_less_banding`, off): the venue drawn at 16 bits a channel
  and the picture dithered, for smoother smoke, haze, glows and dark fades.
- **Supersampling** (`native_supersampling`, off): the picture drawn 1.5 or 2 times its size
  each way and scaled down, which smooths the venue's and band's edges too. 2x is four times
  the GPU work.
- **Draw ahead** (`native_world_ahead_auto` and `native_world_ahead`): **Auto** (the default)
  draws the venue ahead on a laptop's or handheld's graphics and the Steam Deck, which cuts
  latency and repeated frames, and not on other graphics cards. **On** does it on any graphics
  card; on a fast discrete GPU it made things worse. **Off** never does.

Settings > Advanced > Native renderer has the rest, mostly for measuring: leave them at their
defaults. The [settings reference](settings-reference.md#native-renderer) describes each, and
[details](dev/render-checks.md#native-settings-in-detail) has more on the ones above.

## Filling the window

RB3 draws 16:9. With **Picture shape** at **Fill**, the native renderer draws at the window's
shape:

- A wider window (21:9, 32:9) shows more of the venue to the sides.
- A taller one (16:10, 4:3) shows more above and below.
- The HUD, highways and menus keep their size in the middle 16:9. Menu art that runs a little
  past 16:9 is stretched to the edge; the song list keeps its 16:9 look.

Resizing the window applies at once. The emulated GPU's picture stays 16:9, letterboxed or
stretched (**Picture shape**, `present_letterbox`).

## What still differs

- **Lens flares aren't hidden** behind characters or the set, where a 360 dims or hides them,
  unless **Hide lens flares behind things** (`native_flare_occlusion`, off) is on: then they are,
  a frame or two late.
- **Edges above 720p** shimmer a little, where the emulated GPU's stretched picture blurs them.
- **120 Hz:** at a 120 Hz `video_mode_refresh_rate` it shows about two in three of the game's
  frames in a song, where at 60 Hz it shows nearly all.
- **Not checked:** the store and other online screens, RB3's error screens, and Linux drivers
  other than the Steam Deck's.

## Renderer native: no emulated GPU

Under Native, band3 doesn't load the emulated GPU at all. Things you may notice:

- While the window is minimized nothing is drawn.
- Creating a character takes about 0.6 s longer, as its portrait is drawn again on the CPU.
  Art Library pictures and portraits are right under every renderer.
- `compress_character_textures` is ignored.
