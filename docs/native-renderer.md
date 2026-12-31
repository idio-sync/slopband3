# Native renderer

band3's native renderer runs the game's shaders directly with no Xbox 360 GPU emulation. It's the
default on Windows and Steam Deck, runs faster than the emulated GPU, renders at your window
resolution instead of 720p, and fills ultrawide windows. Output is verified pixel-by-pixel against
the emulated GPU.

For contributors: [internals](dev/native-renderer-internals.md) and
[render checks](dev/render-checks.md).

## Choosing the renderer

**Renderer** (`renderer`, Settings > Graphics) is one of:

- **Native**: the native renderer alone. The default on Windows and on a Steam Deck.
- **Emulated**: the emulated GPU. The default on other Linux machines, where the native renderer
  is untested (it runs on the Deck's Vulkan driver, RADV).
- **Both (debug)**: both, with **F8** switching pictures. For comparing them; it costs the GPU
  both. It isn't in the list: set `renderer = "both"` in band3.toml, or start band3 with
  `--renderer=both`. Settings > Advanced then has **Emulated GPU work**.

Changing to or from Native restarts band3 at Play.

**If the picture is wrong or band3 crashes,** try Emulated, and please
[report it](settings.md#reporting-a-bug). A GPU hang under Native exits band3, and the next launch
suggests switching.

### Which settings apply

Settings shows only what the chosen renderer uses. The emulated GPU's own settings (resolution
scale, FXAA, vsync) appear after band3 restarts on Emulated.
[The full table](dev/render-checks.md#which-settings-apply).

## Settings

In Settings > Display and Settings > Graphics:

- **Picture shape** **Fill** (`native_fill_window`, the default): draws at the window's shape,
  with no black bars ([below](#filling-the-window)). **Keep 16:9** and **Stretch** don't.
- **Render resolution** (`native_max_height` and `native_supersampling`): vertical resolution.
  **Window's size** is the default. Picking a lower cap scales the image up; **1.5x** and **2x the
  window** supersample the scene and scale down to smooth venue and band edges (2x takes four times
  the GPU work).
- **Sharper upscaling (FSR)** (`native_fsr`, off): with a render resolution below the window's,
  scales the picture up with AMD FidelityFX Super Resolution 1 (edge-adaptive upscaling, then
  sharpening) rather than stretching it, for sharper edges and text. **FSR sharpening**
  (`native_fsr_sharpness`, 90%, in Settings > Advanced) sets how much. A 4:3 window, VR and the
  CRT output keep their own scaling. Windows needs the FSR shaders built for Direct3D 12
  (`tools/shaders/build_shaders.py fsr.hlsl`); a build without them logs `native_fsr: no FSR` and
  stretches as before.
- **Bloom** (`native_bloom`), **Depth of field** (`native_depth_of_field`) and **Motion blur**
  (`native_motion_blur`), all on. `native_post_effects = false`, which turned all three off at
  once, becomes the three set to off when band3 starts.
- **Texture filtering** (`native_anisotropic`).
- **Anti-aliasing** (`native_view_msaa` and `native_fxaa`): **Console (2x)** (the default) and
  **4x** smooth the HUD, tracks and menus only: RB3 draws the venue and band without it.
  **FXAA**, alone or with either, smooths the venue's and band's edges as well, for well under a
  millisecond of GPU work, a little softer.
- **Soft shadow edges** (`native_soft_shadows`, off): with **Shadow detail**
  (`native_view_shadow_scale`) above the game's 512x512, the self-shadows' edges stay as soft as
  the game's rather than getting harder.
- **Smoother drum kit highlights** (`native_per_pixel_lighting`, off): lights per pixel what the
  game lights per vertex. The drum kits change most: cymbals get round, smooth highlights instead
  of triangular ones, and shells and stands get glints. Venues, the crowd and the band look the
  same. Not how the game looks.
- **Sharper crowd** (`native_sharper_crowd`, off): renders flat crowd sprites at twice the game's
  resolution in each direction so nearby crowd members stay sharp at 1440p, 4K, and in VR. At
  1080p and below, **Band and crowd detail** at **High** is nearly as good. Not original console
  appearance.
- **Smoother gradients** (`native_less_banding`, off): the venue drawn at 16 bits a channel
  and the picture dithered, for less banding in smoke, haze, glows and dark fades.
- **Draw ahead** (`native_world_ahead_auto` and `native_world_ahead`, in Settings > Advanced):
  **Auto** (the default) draws the venue ahead on a laptop's or handheld's graphics and the Steam
  Deck, which cuts latency and repeated frames, and not on other graphics cards. **On** does it on
  any graphics card; on a fast discrete GPU it made things worse. **Off** never does.

Settings > Advanced > Developer settings has the rest, under Native renderer. They're mostly for
measuring: leave them at their defaults. The
[settings reference](settings-reference.md#native-renderer) describes each, and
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
  unless **Hide lens flares behind band** (`native_flare_occlusion`, off) is on: then they are,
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
