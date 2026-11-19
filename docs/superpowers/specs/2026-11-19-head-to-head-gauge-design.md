# Head to Head gauge: design

Date: 2026-11-19. Status: design agreed with the user the same day, from the mockup; not built.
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
