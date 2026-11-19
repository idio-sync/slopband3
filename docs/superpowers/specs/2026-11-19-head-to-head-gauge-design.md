# Head to Head gauge: design

Date: 2026-11-19. Status: design agreed with the user the same day, from the mockup; step 1
(everything but the drawing) and step 2 (the drawing) built the same day. See
[Progress](#progress).
It extends [Head to Head](2026-11-18-head-to-head-design.md), on the `head-to-head` branch.

## Intent

The user asked for "a meter ... like a gauge that shows what side is winning" in Head to Head.
Tug of War already has a meter, but it is drawn as text ("TUG OF WAR" over a rope of `|`
characters with an `O`; step 5 of the Head to Head design), because RB3's own left-right meter
(`applause_meter.grp`) is empty. Score Duel has no meter at all. The aim is one real gauge,
styled like RB3's own HUD, in both modes, so either player can see at a glance who is ahead.

The look was settled on a mockup: [2026-11-19-head-to-head-gauge-mockup.html](2026-11-19-head-to-head-gauge-mockup.html).
That file is the mockup without its background screenshots; open it in a browser to see the
gauge and its close-ups move. The user's verdict on the second version: "that looks good aside
from the slight overlapping" (a mockup bug, since fixed: the gems inside the gauge were drawn on
top of the names).

## Goals, non-goals, anti-goals

Goals:

- A gauge between the two highways, where the text rope is today, in **both** modes.
- **Tug of War:** the gauge shows the meter the mode already keeps (`MeterNow`), and the turn.
- **Score Duel:** the gauge leans toward whoever has the better accuracy, the thing that decides
  the winner.
- It looks like part of RB3's HUD: chrome, blue glass, glowing fill, the game's gems and lettering.
- It moves: the needle glides to its new place, and a turn's end flashes.

Non-goals:

- No change to either mode's rules, the meter's formula, the results, or score history.
- Vocals (Head to Head still has none).
- A stock RB3 asset for the meter: there isn't one (Battle of the Bands' meter is empty in
  `trackpanel.milo`).

Anti-goals:

- It must not cover the notes. It sits in the gap between the highways, as the rope does.
- It must not show anywhere but a Head to Head song in progress: not in other modes, not over
  the game's pause menu, not over band3's own screens, not on the results.
- It must not look like a PC overlay pasted on the game (a flat dark panel, Windows-style type).

## Approaches

Three were considered, from the conversation of 2026-11-19:

| | Approach | Trade-off |
|---|---|---|
| **1 (picked)** | **band3 draws the gauge itself** with ImGui over the game picture, as it draws the achievement banners, the fps counter and the song list's QR code | Full control of the look, and it doesn't depend on what RB3's files contain. Not part of the game's own scene, so band3 has to place it where the highways are, and hide it when something covers the game |
| 2 | Build it inside the game's HUD from RB3's own pieces (meshes copied from the overdrive bar or crowd meter into `meters.grp`) | Would look most native and follow every layout by itself; but RB3's left-right meter turned out empty, and the crowd meter's red-to-green zones read as "about to fail". Unknown whether suitable pieces exist |
| 3 | Polish the text rope | Cheapest; still not a gauge |

The user picked 1, after asking "what do you propose?" and seeing the recommendation.

## Design

### What it shows

| | Title (white) | Top right (gold) | Needle |
|---|---|---|---|
| **Tug of War** | `TUG OF WAR` | `TURN n / N` | the meter as it stands after the turns judged so far (`MeterNow(standings, false)`, shown left to right as the rope is today, `ShownLeftToRight`) |
| **Score Duel** | `SCORE DUEL` | the leader's name and lead, `PLAYER 2 +2.7%`, or `EVEN` | toward the better accuracy: lean = (left accuracy − right accuracy) / 10 points, clamped, so a 10-point lead pins it to that end |

*My call* (agreed with the mockup): the 10-point scale. Accuracy is the one the readouts show,
to 0.1%. Equal accuracy, or no notes judged yet, puts the needle at the centre and says `EVEN`,
even when the scores differ (a tie on accuracy goes to the higher score at the end; the gauge
doesn't try to show that).

Left and right are as the highways appear on screen: the left player is blue, the right orange,
whichever band slots they are.

### The look

All sizes are in percent of the game frame's width (the 1280x720 frame `song_pick_qr` places
itself in; 1% = 12.8 px at 1280 wide). From the mockup's CSS (`.gauge` and what follows it):

- **No backing panel.** RB3's HUD floats over the stage; so does the gauge.
- **Whole gauge** about 21% wide, centred where the rope's centre is today.
- **Head line:** the title on the left in white with a dark drop shadow, like the readouts'
  `100.0%`; the gold text on the right, like `PERFECT` over the strikeline (a vertical gradient,
  pale gold to orange, with a dark shadow).
- **Tube** about 1.45% tall, a capsule: a chrome bezel (a hard specular band, as on the
  strikeline rails) around a channel of very dark blue glass (darker than the multiplier badge,
  so the blue fill stands out), with an inner shadow at the top and faint step lines.
- **Fill:** from the centre to the needle, in the leader's colour, lit from inside like the
  overdrive bar (pale at the top, saturated, darker at the bottom) with a soft glow; a glossy
  highlight across the top of the whole tube.
- **Centre tick:** a small chrome bar through the tube, sticking out above and below.
- **Needle:** about 2.1% across, a small multiplier badge: a chrome ring with a thin gold rim
  around glass that is plain blue at dead centre and takes the leader's colour otherwise, with a
  highlight at the top. It travels within ±45% of the tube's width from the centre, so it never
  leaves the tube.
- **Ends, under the tube:** each player's gem (a small chrome-rimmed gem in their colour, as on
  the highway) next to their name, left gem then name, right name then gem. Names as the game
  shows them under the highways (the same names the results use).
- **Turn marker (Tug of War):** the playing side's gem glows in pulses (about 1.1 s) and
  `PLAYING` in gold blinks beside its name. The game's own `YOUR TURN` by the readouts stays.
- **Readout gems:** a gem of each player's colour beside their accuracy and score readouts
  (left of the left one, right of the right one), tying each colour to a player.
- **Lettering:** RB3's own, read from the game's fonts as `song_pick_qr` reads Pentatonic
  (`ui/resource/fonts/gen/*.milo_xbox`, `milo.h`'s `Font`); the readouts' `pentatonic_outline`
  or the nearest match. No new font in band3. (The mockup used Nunito as a stand-in.)
- **Colours** (from the mockup): blue fill `#ecf8ff → #7fd0ff → #2f95ff → #0e55cc` glowing
  `#5ab8ff`; orange fill `#fff1c4 → #ffbe4a → #f5861a → #9c4300` glowing `#ffa030`; glass
  `#010210 → #060c33 → #0d1a5a`; gems blue `#8fd0ff → #2f7fe0 → #0b2f80`, orange
  `#ffe0a0 → #f08a1d → #8a3a00`; gold text `#fffbe0 → #ffe066 → #ffb52a → #f08a12`.

### Motion

- The needle and fill glide to a new place over 0.75 s with a slight overshoot (the mockup's
  `cubic-bezier(.34, 1.35, .64, 1)`).
- When a Tug of War turn ends and the meter moves, a white-gold flash bursts at the needle's
  new place (0.8 s, fading).
- In Score Duel the needle follows accuracy as it changes, gliding the same way.
- With Windows' animations off (`ui::MotionOn` false) nothing glides, flashes or pulses: the
  needle jumps, and the playing side's gem is lit steadily.

### When it shows

Only during a Head to Head song, once the highways are up, until the song ends (when RunFrame
freezes, `g_song_over`). Hidden whenever something covers the game: RB3's pause menu, band3's
launcher, pause or settings screens (`set_hidden`, as the other dialogs), and the results.

### What goes away, and where it stays

The text rope and its title (`band3_tug_title.lbl`, `band3_tug_rope.lbl`) are no longer drawn,
except where the gauge can't be seen (below). The `YOUR TURN` labels, the readouts and everything
else in step 5 stays, including the results line "The meter ended toward ..." and the harness's
`tug`/`meter` state.

**The CRT stream and VR keep the text rope** (user, 2026-11-19). band3's ImGui overlays never
reach either: the MiSTer stream (`crt_output`, `src/Groovy`) sends the native renderer's picture,
and VR (`vr`, `xr_present.cpp`, `vr_hud.h`) places pieces of the game's own HUD in the headset.
The rope is a game label in the left track's `meters.grp`, so it travels into both. So while
`crt_output` or `vr` is on, Tug of War draws the rope as it does today (and the gauge may still
draw in the window). Score Duel shows no meter there, as today. The readout gems are window-only
too.

This is about the CRT *stream*. The 4:3 window relayout for CRTs (`aspect_model.h`'s
`RelaidWindow`) is a window layout like any other, and the gauge follows it (see Left to the
builder).

### How the game and the gauge talk

The game thread (RunFrame) already works out the standings and the meter each frame; it hands
the gauge a small snapshot (mode, the lean, the turn and the number of turns, the playing
side, the two names, whether to show, a count of turns ended for the flash) for the UI thread to
draw. The drawing and the layout live apart from ImGui where the unit tests can reach them, as
`song_pick_qr_model.h` does.

## Left to the builder

- **Placing it.** It has to sit where the rope sits in every layout the rope already follows
  (16:9, wider windows, 4:3 and the CRT menu layouts). Reading the place from the game (where
  the rope's label lands on screen) is preferred to a fixed table of places per layout; a table
  is fine if reading it proves impractical, as long as each layout is checked.
- How the chrome, glass and gems are drawn: ImGui gradients and shapes, or textures, within the
  look above.
- How to tell that RB3's pause menu or another game screen covers the song.
- Long names: shrink or cut them so the two ends never meet.

## Test plan

- Unit tests for the model: the lean in each mode (including clamping, `EVEN`, and before any
  notes), the head line's text, the layout in the 1280x720 frame, the glide and flash timing,
  and motion off.
- The existing harness tests (`head_to_head_{menu,lobby,duel,tow}.b3t`) still pass.
- Screenshots in both modes (as in step 5: a centred meter, one leaning each way, a turn's end),
  plus the pause menu (gauge hidden), the results (hidden), another mode (never shown), and a
  4:3 layout.
- With `crt_output` on (no MiSTer needed to see the switch: the rope's labels show in a
  screenshot of the game's picture), Tug of War still has its rope.
- Windows' animations off: the needle jumps.

**Screenshots that include the gauge** (*my call*). The harness's `screenshot` saves the game's
picture and may not contain ImGui; the game is also launched minimized, where ImGui may not
draw. First check whether any existing capture includes the overlays. If none does, either add
a harness capture of the window as presented (overlays included), or render the gauge's model
outside the game into an image for the visual checks; the builder picks whichever is smaller.
Hidden-state checks (pause, results, other modes) can then use the harness's state rather than
pixels, if the snapshot handed to the gauge is exposed there.

## Decisions

| Decision | By | Date |
|---|---|---|
| A gauge in Head to Head, styled like RB3, from the mockup | user ("that looks good", "you can write the design") | 2026-11-19 |
| Approach 1: band3 draws it | user picked from three | 2026-11-19 |
| Score Duel gets the gauge too | my reading: the user approved the mockup, which shows it in Score Duel, without answering the question directly | 2026-11-19 |
| 10-point accuracy lead pins the needle; equal accuracy shows `EVEN` | my call, shown in the mockup | 2026-11-19 |
| RB3's own fonts instead of bundling one | my call: band3 already reads them for the QR code | 2026-11-19 |
| The text rope goes, except on the CRT stream and in VR, where ImGui doesn't reach | user picked keeping it there (option 1 of 3; the others: no meter there, or draw the gauge into the game's picture) | 2026-11-19 |
| How to get screenshots that include the gauge | my call, left to the builder within the test plan | 2026-11-19 |

## Progress

Built in two steps by workers, without a separate plan (user, 2026-11-19): step 1 everything
but the drawing, step 2 the drawing.

### Step 1: the model, the game side, the anchor (2026-11-19)

**The model**, apart from ImGui and the game:
[src/Hooks/head_to_head_gauge.h](../../../src/Hooks/head_to_head_gauge.h) / `.cpp`
(`band3::head_to_head::gauge`), unit-tested by `tests/head_to_head_gauge_test.cpp`.

- `Snapshot`, what the game thread hands the UI thread: `show` (and why it's `hidden`), the
  mode, `song` (counts up at each start and restart: the motion starts afresh), the `lean`
  (-1 the left player's end, 1 the right's), the `turn` and `turns`, the `playing` side,
  `turns_over`, each `Side` (name, slot, accuracy, notes judged, `leads`, `playing`, and the
  readout's box on the picture), the rope's centre on the picture (`anchor`), and the head
  line's `title` and `sub`. `Finish` fills the lean (duel), `leads`, `playing` and the texts
  from the rest. `TheFeed()` is the hand-off (a mutex and a copy).
- Score Duel's lean (`DuelLean`): (left − right) / 10 points, clamped, from the accuracies
  rounded to a tenth as the readouts show them. Level to the tenth, **or either player with no
  notes judged yet**, is 0 and `EVEN` (*my call*: "nothing judged yet" taken per player, so the
  first note judged for one player doesn't pin the needle before the other's).
- The head line: `TUG OF WAR` / `TURN n / N` (turn 1 before the first starts; nothing with no
  turns); `SCORE DUEL` / `<NAME> +x.x%` (the name in capitals, the lead even past the pin) or
  `EVEN`.
- The layout (`GaugeLayout`), in the 1280x720 frame's pixels around the rope's centre (0, 0),
  every size from the mockup's CSS in units of 1% of the frame's width (12.8 px): the gauge
  21 wide, the tube 19.2 by 1.45 (bezel 0.2, glass inside it, twelve step lines), the notch,
  the needle 2.1 across (ring 0.24, gold rim 0.07) travelling ±45% of the tube's width, the
  head line's row above (title 0.95, gold 0.78) and the ends' row below (names 0.8, PLAYING
  0.62, gems 1.5 by 0.72), and the flash's ellipse (9% by 60% of a box 0.6 bigger than the tube
  each way, growing to 30% by 90%). *My call:* the **tube** is centred on the rope's centre
  (the mockup centred the whole gauge; the two differ by about a pixel, and the head line then
  sits where the rope's title was). Helpers: `NeedleX`, `FillRect`, `EndGem`, `NameScale`
  (long names shrink to 60%, past that step 2 cuts them), `ReadoutGem` (90% of an end gem,
  0.45 outside the readout's text, centred down it).
- Where it goes in the window: `PictureInWindow` (the game's picture in the window: filled by
  the native renderer, a 4:3 window's 16:9 picture at the window's height with its sides cut,
  letterboxed, or stretched), `ToWindow` (a point on the picture, after a relaid window's move
  of the tracks, to window pixels) and `FrameScale` (window pixels per frame pixel: the HUD
  keeps 16:9's size in the middle, so the smaller of width/1280 and height/720, times the
  relayout's k).
- The motion (`Motion::Update(snapshot, now, motion_on, layout)`, time passed in): the needle
  glides 0.75 s on cubic-bezier(.34, 1.35, .64, 1) (`Overshoot`, solved like CSS's; its peak
  is about 1.04), from wherever it is when the target changes; drawn clamped to -1..1, so the
  overshoot never carries it past an end. A rise in `turns_over` with the lean moved by it
  flashes for 0.8 s at the new place (ease-out: radii grow, opacity falls); the first turn's
  end, which can't move the meter, and a turn that leaves it where it was don't. The playing
  side's gem glows (1 − cos) / 2 over 1.1 s, PLAYING's opacity 1 − 0.6 × glow. Motion off: the
  needle jumps, no flash, glow 1 and PLAYING steady. A new `song` places the needle afresh.
- `SongScreen`: a screen a song is played on, song_pause.cpp's rule (game_screen and the
  like, not the results, a restart's screen or Deluxe's loading screens).

**The game side** ([head_to_head.cpp](../../../src/Hooks/head_to_head.cpp), "The gauge").
`RunFrame` hands the snapshot over every frame (`GaugeFrame`), its figures every 10 frames
with the readouts: the standings' left and right players (slot order, as the rope), Tug of
War's lean as the rope drew it (`ShownLeftToRight(MeterNow(standings, false))`: turns over
only, so it moves only at a turn's end), the turn, the turns over and whose turn it is.
The names are the results' (`NameScript`: the profile's, else Player 1 / Player 2), read once
per song through a script variable (`$band3_h2h_gauge_name_0/1`, a DataNode string read back
with `DataVariable`). It's hidden for `no_song` (no song, or not head to head), `starting`,
`no_players`, `song_over` (`g_song_over`, set by the results' first `NextSongPanel::Poll`),
`paused`, `screen` or `no_anchor`, in that order of checks after the song's.

**How covering is told.** Two checks, both on the game thread each frame:

- `paused`: `song_pause::Paused()`, Game::mIsPaused as `Game::UpdatePausedState` leaves it.
  Every pause goes through it: RB3's pause menu (the overshell's), a dropped controller's, the
  game's own `set_paused`, and band3's pause menu (which pauses with Start).
- `screen`: the UIScreen up (BandUI +0x2C, its name +0x18) isn't a song's own
  (`gauge::SongScreen`): the results, a restart, Deluxe's screens before a song.

band3's own screens (launcher, settings, pause) are left to step 2's `set_hidden`, as asked.

**The rope switch.** `TugHudScript` draws `band3_tug_title.lbl` and `band3_tug_rope.lbl` only
with `crt_output` or `vr` on (`RopeDrawn`); otherwise it hides them in the left player's track
(they may be left from an earlier song, or the setting changed mid-song). `YOUR TURN`, the
readouts and the results line are as they were.

**The anchor: read from the game.** A label with no text, `band3_h2h_anchor.lbl`, is made in
the left player's track's `meters.grp` at the rope's place (x 15.6, z 7, centred) in **both**
modes, and hidden with the readouts as a song ends. Its draw says where the game put it:
`UILabel::DrawShowing`'s hook (mouse_hover.cpp, which already projected labels for the mouse)
asks `head_to_head::GaugeWatches(label)` and, for the anchor and the two readouts, projects the
label's text box through the camera drawing it (RndCam::sCurrent's world-to-projection
transform and screen rect, as mouse_hover.h's `Project`) and hands it to
`OnGaugeLabelDrawn`. The labels' addresses come from script variables
(`{find_obj {find_obj $d track_<slot>} <label>}` into `$band3_h2h_gauge_anchor/left/right`,
read back with `DataVariable`) every 10 frames. Two things found on the way:

- A script's object is the label's **Hmx::Object**, a virtual base (+0x25C in a BandLabel),
  not the `UILabel*` DrawShowing gets; the hook converts through the vbtable (`LabelObject`,
  as overshell_pc_menu.cpp's `ListObject`). Compared as `UILabel*`, nothing ever matched.
- A label with **no text never has its world transform worked out** by its draw (the text
  draw is what calls `WorldXfm()`), so its cached `mWorldXfm` stayed at the track's origin
  (the first runs put the "rope's centre" on the left highway's strikeline, u 0.28 v 0.84).
  The hook calls `RndTransformable::WorldXfm_Force` (0x823F7A80) on the watched labels before
  reading it.

Checked against the rope: with `crt_output` set on mid-song the rope draws again and its
centre in the game's picture is at about (645, 480) of 1280x720, (0.504, 0.667); the anchor
read (0.503, 0.664). The readouts' boxes: left (0.037, 0.838)-(0.103, 0.913), right
(0.897, 0.838)-(0.945, 0.913), on "100.0% / 350" and "0.0% / 0" (the mockup's gems sit at
1.2% and 97.1% across, 84.4% down). Screenshots `h2h-gauge-anchor-rope` and
`h2h-gauge-anchor-norope`. The snapshot's `anchor` is the anchor's box
centre, on the game's picture (0..1); `anchored` is false, and the gauge hidden
(`no_anchor`), unless it was drawn in the last 8 frames, which is also how "once the highways
are up" is told. Each side's `readout_box` is the readout text's box as drawn (the text's own
width, not the label's).

Because it's the game's own projection, the anchor follows the track's camera in every
layout the game draws: 16:9, a wider or taller window filled (Hor+ and Vert+ cameras), and the
4:3 window's 16:9 picture. What it doesn't see is what the native renderer does after the game
draws: a **4:3 window's relayout** (crt_layout.h) moves and scales the tracks' draws (the left
track's `meters.grp` with them, being drawn by its camera) in clip space. For that,
[native_view.h](../../../src/Render/native_view.h) gained `WindowTracksMove()`: the tracks'
move (k, du, dv in the 16:9 picture) of the 4:3 window's last frame laid out, identity
otherwise (published by `WindowFrames::Prepare`, reset by its `Forget`).

**Test runs** (Rock Band 3 Deluxe r1774, renderer native, minimized and muted, port 21093):

- Unit tests: the whole suite, 2106 test cases, 409,081 assertions, pass; the gauge's are 16
  cases in `head_to_head_gauge_test.cpp`, plus the `gauge=` condition and `state`'s `gauge`
  in `test_commands_test.cpp`.
- `head_to_head_menu`, `_lobby`, `_duel` and `_tow` pass. Duel and tow now also check the
  gauge: `wait gauge=shown` once the highways are up (and still shown later), `wait
  gauge=song_over` on the results; tow also pauses with player 2's Start (`gauge=paused`) and
  resumes with the pause menu's Resume (`gauge=shown` again). Their intent is otherwise as
  before: tow never relied on the rope being drawn (its meter checks are `state`'s `tug`).
- With `crt_output` on mid-song (no MiSTer), `state`'s `rope` turned true and the rope and
  its title drew again in the game's picture; off, they're gone (screenshots above).

**Notes for step 2.**

- Each frame: `gauge::TheFeed().Get()`; nothing when `!show` or `!anchored`, or while band3's
  own screens are up (`set_hidden`).
- The window mapping: `fill` = the native renderer presents the window and
  `native_fill_window` is on; `letterbox` = the SDK's `present_letterbox` (both exactly as
  mouse_hover.cpp's `PictureFor` and song_pick_qr.cpp's `FrameLetterboxed` work them out).
  `picture = PictureInWindow(w, h, fill, letterbox)`; `move` = `WindowTracksMove()` only when
  `aspect::RelaidWindow(w, h, fill)` and the native renderer presents, else none; then
  `centre = ToWindow(picture, move, s.anchor)`, `scale = FrameScale(picture, move)`, and every
  `GaugeLayout()` coordinate is `centre + scale * xy`. The readout gems:
  `ToWindow` both corners of `side.readout_box` into a `Rect`, then `ReadoutGem(rect, side,
  scale)`.
- Motion: keep one `gauge::Motion`, call `Update(snapshot, now, ui::MotionOn(now), layout)` each
  draw, and draw the needle and fill at `Drawn::lean`, the flash at `flash_lean` with
  `flash_rx/ry/alpha`, the playing gem at `glow`, PLAYING at `playing_alpha`.
- Names: `NameScale` with the ends measured at full size; cut a name past
  `kMinNameScale`.
- Unchecked by step 1: the 4:3 relayout's move on a real 4:3 window (the harness's
  `native_view window 1440 1080` should draw as one), and whether a minimized test window
  draws ImGui at all (the harness's `window offscreen` / `window shot` captures overlays,
  test-harness.md).
- The harness's `state` has `gauge` (show, hidden, mode, lean, title, sub, turn/turns,
  playing slot, turns_over, names, anchor, readouts, rope), and `wait`/`expect` take
  `gauge=shown|hidden|<why>`.

### Step 2: the drawing (2026-11-19)

**The look, apart from ImGui**:
[src/Hooks/head_to_head_gauge_look.h](../../../src/Hooks/head_to_head_gauge_look.h) / `.cpp`,
unit-tested by `tests/head_to_head_gauge_look_test.cpp` (6 cases).

- The mockup's colours and gradients as stops (`kChrome`, `kGlass`, `kFill`, `kNeedleGlass`,
  `kGem`, `kGold`, ...; `GradientAt` evaluates one as CSS does).
- Lettering in **`pentatonic_outline`**, the readouts' own font (white letters in a black
  outline), read from the game's `ui/resource/fonts/gen/` as song_pick_qr reads Pentatonic.
  `SetLine` lays a line out (song_pick_qr's `Layout`, plus the mockup's letter spacing),
  `RasterizeRgba` draws it at the exact pixel height with its colours kept (song_pick_qr's
  `Rasterize` keeps only alpha, which would lose the outline), `TintRows` multiplies the
  letters by the gold gradient (the outline stays black), and `WithShadows` bakes in the
  HUD's dark drop shadows (`--hud-shadow` for white, the gold's `drop-shadow`), blurred as
  CSS does. Each line is a texture, made once per text, height and scale.
- `FitEnds`: the ends' names shrink together (`NameScale`) down to 60%, then the longer is
  cut with `..`; `FitSub`: the gold text shrinks, then the leader's name in it is cut, so it
  never meets the title. `NameScale` changed meaning slightly: it now takes the ends'
  lettering only (the gems and their gaps keep their size, `NameRoom`), since only the
  lettering shrinks; its test moved with it.

**The dialog**: [src/Hooks/head_to_head_gauge_dialog.h](../../../src/Hooks/head_to_head_gauge_dialog.h)
/ `.cpp` (`GaugeDialog`), constructed in `band3_app.h` beside the QR code's dialog, on the
background draw list (under band3's menus, no input). It draws nothing unless the snapshot is
shown and anchored, while the launcher is up (`set_hidden`, as the other dialogs), or while
band3's pause menu, its settings, the Rooms menu or the SDK's menu are up (a `covered`
callback: `InGameSettingsDialog::Showing()`, new, or `all_settings_`). Placement exactly as
step 1's notes. The shapes are its own triangle meshes (`PrimReserve`/`PrimWriteVtx`, as
online_overlay.cpp's `Quad`): a rounded rectangle filled by a vertical gradient with a row of
vertices at each change, an ellipse coloured by any function of its position (the radial
needle glass, the flash), and CSS-like box shadows/glows; every edge fades out over a pixel
for anti-aliasing. The needle's 160deg chrome is drawn along that angle. The fill and its
glow are clipped to the glass.

**Decisions** (*my calls*):

- **Tug of War with the rope drawn** (`crt_output` or `vr` on): the window shows the rope
  alone, not the gauge over it. With both, the game's centred `TUG OF WAR` landed between the
  gauge's title and gold text and the rope's bars showed under the tube (seen in a
  screenshot). Score Duel has no rope, so its gauge draws whatever the CRT or VR does.
- **The readout gems** sit beside the accuracy, the top of the readout's two lines, as the
  mockup has them (step 1's box covers both lines; the gem is centred on its top half).
- **A harness command `motion on|off|system`** (test_commands, `launcher::ui`'s
  `SetMotionForTests`/new `FollowSystemMotion`): this machine's RDP session has Windows'
  animations off, so without it the glide, flash and pulse can't be seen in a test run. Also
  covers the test plan's "animations off: the needle jumps".

**Verified** (Rock Band 3 Deluxe r1774, renderer native, minimized-then-offscreen and
muted, port 21094; screenshots by `window shot`, which does capture ImGui overlays from an
offscreen window):

- Unit tests: the whole suite, 2113 test cases, 409,155 assertions, pass.
- `head_to_head_menu`, `_lobby`, `_duel` and `_tow` pass on the final build.
- Screenshots, in `out/build/win-amd64-release/screenshots/` (1280x720 unless said):
  - `h2h-gauge-tow-start`: Tug of War at turn 1, centred, plain blue needle, User PLAYING,
    gems by both readouts (Windows' animations off: gem lit steadily).
  - `h2h-gauge-tow-start-motion`: the same with `motion on` (the playing gem glowing).
  - `h2h-gauge-tow-left`: leaning to User (-0.25) after player 2's 0% turn: blue fill, blue
    needle.
  - `h2h-gauge-tow-right`: leaning to Player 2 (0.25): orange fill and needle.
  - `h2h-gauge-tow-flash`: about 0.2 s after a turn's end moved it 0.5 to 0.75: the
    white-gold flash at the needle, PLAYING mid-blink.
  - `h2h-gauge-tow-pause`: RB3's pause menu (player 2's Start): no gauge.
  - `h2h-gauge-tow-band3-pause`: band3's pause menu (Escape): no gauge.
  - `h2h-gauge-tow-4x3`: a 1040x780 window (relaid for 4:3): the gauge between the moved
    highways, scaled with them, the readout gems by the moved readouts.
  - `h2h-gauge-tow-crt`: `crt_output` on mid-song: the text rope alone; `h2h-gauge-tow-crt-off`:
    off again, the gauge back.
  - `h2h-gauge-tow-results`: the results: no gauge.
  - `h2h-gauge-duel-even-start`, `h2h-gauge-duel-even`: Score Duel EVEN before any notes and
    at 100.0% each.
  - `h2h-gauge-duel-lean`: player 2 stopped: pinned to User, gold `USER +48.9%`.
  - `h2h-gauge-quickplay`: a Quickplay song with `head_to_head` on: no gauge (and `state`
    has no `gauge`).
- Compared with the mockup (rendered by headless Edge over a game frame at 3x): sizes,
  places and colours match; the tube, glass, steps, gloss, fill, notch, needle (gold rim,
  chrome, radial glass, highlight), gems and the head line read the same. The lettering is
  thinner than the mockup's Nunito 900 stand-in, being RB3's own outlined Pentatonic, and
  at 720p the 0.62% `PLAYING` is small (as in the mockup).

**Found on the way (not the gauge's):**

- **Resuming from RB3's pause menu wipes Tug of War's turns played so far.** `FollowTurns`
  (head_to_head.cpp) takes the song clock going back more than a second for "the song started
  over" (`now + 1000.0f < g_turn_clock`), and RB3 rewinds the song on resume, so every turn
  over is judged again with 0 hits (log: turns 1-4 "over" again at the resume, player 2's 9/9
  and 16/16 now 0/9 and 0/16; the meter went from 0.75 to 0.25). `Game::Restart`'s hook
  already forgets the turns on a real restart, so the clock check is probably not needed.
  `head_to_head_tow.b3t` doesn't catch it: it pauses before the first turn ends. Not fixed
  here (step 5's rules, outside this step).
- **Window shots over Remote Desktop**: each time this session's RDP connection reconnected
  (every few minutes here), the offscreen window's picture froze for `window shot` until the
  game was started again (paints may still count in `present_stats`). Shots were retaken in
  fresh runs and each was checked to be current.

**Unverified:** VR (only the switch's code path: `vr` is read the same way as `crt_output`);
a real CRT/MiSTer; the gauge at other window shapes than 16:9, 1542x790 (filled) and 4:3;
very long profile names in a real run (the fitting is unit-tested); the motion-off jump seen
directly at a turn's end (unit-tested; the off-state shots show the steady gem).

### Review fixes (2026-11-19)

A code review's findings, each checked against the code first; all held.

- **Resuming from RB3's pause menu wiped Tug of War's turns** (found in step 2, above). The
  clock check in `FollowTurns` is gone (`g_turn_clock` with it): turns over stay over whatever the
  song's clock does, and the turn the song is in only goes forward within a play-through
  (`g_turn = max(g_turn, current)`), so a resume's rewind across a turn's start, or the clock's 0
  while the stream seeks, doesn't flip the gauge's TURN n / PLAYING back. Only a new set of turns
  (a new song) or `ForgetTurnsPlayed` (the `Game::Restart` hook: the pause menu's Restart, the
  results', and each song's start) starts them afresh. In case the clock still read the old
  place just after a restart, the hook sets a one-shot flag and `FollowTurns` waits until the
  clock is back before the second turn's start, logging the first reading. Seen: the first
  reading after the pause menu's Restart, as after each song's start, is already 0 ms
  ("following the turns from 0 ms, reading 1 after the (re)start"), so the wait is a guard that
  never waits here.
- **The gauge flickered with old figures when the band wasn't two players** (a player
  quarantined, or none in a Score Duel): the figures' frame hid it (`no_players`) and the frames
  between showed it from the last figures. The failure now holds (`g_gauge_no_players`) until
  figures succeed again; `RunFrame`'s no-players case goes through `GaugeFrame` too.
- **The watched labels' addresses were never cleared**: they're zeroed at a song's end and at
  each `NewGaugeSong` (with each `seen`), and a looked-up address that changes clears that
  label's `seen`, so a freed label's last place isn't taken for the new one's.
- **Cleanups:** the lettering's font read starts when a Head to Head mode is picked
  (`gauge::WantLettering` from the `GameMode::SetMode` hook; the dialog starts the load on the
  next UI frame, its own thread asking the game thread for the file), in the menus rather than as
  the highways come up; the first draw still starts it if nothing asked. The lettering's textures
  are each marked with the frame they were last drawn in, and past 48 those not drawn this frame
  go, instead of the whole cache. The UI frame works out the ends' and the head line's fitting
  and widths only when the names, who's playing, the title or the gold text change (they ran
  `SetLine` a dozen times a frame); `ReadoutGem` keeps one `GaugeLayout`; the label draw hook
  takes the box round the four corners without a vector. `gauge::SongScreen` is gone: the gauge
  asks `song_pause::OnGameplayScreen`, whose rule is `input::GameplayScreen` (src/Input/
  song_pause.h, unit-tested there), shared with the pause hook.
- **The harness:** `tug_hits=<turn>:<hits>|all` (turn n's hits once over, -1 before; `all` for
  every note) and `tug_slot_hits=<slot>:all|none` (a band slot's turns over, one at least, each
  hit every note or none). `head_to_head_tow.b3t` now pauses and resumes once two turns are over
  and expects them unchanged (`tug_slot_hits=1:all`, `tug_slot_hits=4:none`, the meter toward
  player 1), then takes the pause menu's Restart and expects the turns over again from none
  (`tug_hits=1:-1`, `tug_hits=2:-1`, the meter centred) before the song plays out as before.
  Which player has the first turn isn't the same from run to run (one run gave it to slot 1,
  the next to slot 4), so the checks go by slot, not by turn.
- **Merged with main:** main dropped the SDK's settings window (`all_settings_`; its settings
  are a page in band3's own settings now), so the gauge's `covered` callback is
  `InGameSettingsDialog::Showing()` alone, which covers that page too.
