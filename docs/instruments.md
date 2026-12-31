# Instruments and microphones

Controllers are read through SDL by default, or through XInput on Windows with
`input_backend = xinput`. Each controller is its own player, up to four. Gamepads and the
keyboard play as `controller_type` (a guitar by default); real Xbox 360 instruments keep
their own type.

On Linux, the system's driver reads everything on an Xbox 360 wireless receiver as a gamepad.
band3 reads the receiver itself while it runs (`xbox360_wireless_adapter`, on), so a guitar
plays as a guitar and drums as drums, and hands it back to the system when it closes.

A Rock Band guitar's pickup switch picks the overdrive effect. A Guitar Hero guitar has no
such switch: its tilt sensor sends on the same input, so if the game takes it for a Rock
Band guitar, turning it face up changes the effect mid-song. As on the Xbox 360, band3
plays each guitar as the kind it reports itself (`guitar_type`, **Guitars play as** in
Settings > Controllers). It can't tell on Linux, or for a guitar that isn't an Xbox 360 one;
choose Guitar Hero guitars there, or Rock Band guitars to keep a guitar's effect switch.

## Playing guitar on a gamepad or the keyboard

A gamepad plays guitar and bass with A, B, Y, X and LB as green, red, yellow, blue and orange,
the d-pad up and down as the strum bar, the right stick as the whammy bar, and Back for
overdrive. Settings > Controllers changes
that, from the launcher or during a song's pause, at once:

- **Green fret** to **Orange fret** (`gamepad_green`, ..., on the **Gamepad buttons** page) put each fret on another button. For
  the shoulder buttons and Cross, choose LB / L1, LT / L2, RB / R1, RT / R2 and A / Cross. They
  count only while a song is played: the menus and the pause menu keep the usual buttons. Every
  gamepad uses the same ones, and instruments aren't changed.
- **Strum up** and **Strum down** (`gamepad_strum_up`, `gamepad_strum_down`) move the strum bar
  to other buttons or a stick's up and down, in songs too. The d-pad then stops strumming, and a
  button with a fret on it only frets. With Strum up on the right stick's up, that no longer
  tilts for overdrive; Back still deploys it.
- **Whammy bar** (`gamepad_whammy`) is the right stick, left or right, unless you choose its up
  and down, the left stick or a trigger. The further you push, the further the bar goes; move it
  during a held note. A trigger or direction with a fret or a strum on it doesn't whammy, and on
  the right stick's up and down, it no longer tilts for overdrive. On the keyboard, it's the
  keys for the right stick's left and right.
- **Auto-strum** (`gamepad_auto_strum`, off by default) strums each fret as you press
  it, so the frets alone play. The strum buttons still strum too. Leave **Auto-strum delay**
  (`gamepad_strum_delay_ms`) at 0: the game gives a chord's frets time to come down by itself,
  and a delay makes fast notes and solos drop.
- **Play with keyboard** (`mnk_mode`, off by default) makes the keyboard player 1's
  controller, and shows which keys press each of its buttons. Until it's on, those keys do
  nothing. The frets are the keys for A, B, Y, X and the left bumper, whatever the gamepad's
  frets are; but with a gamepad on player 1 too, the two are one controller, and the keys
  fret what the gamepad's buttons do.

Test Controllers shows the buttons themselves, not what they fret.

### Two lanes (experimental)

With `gamepad_two_lanes` (**Two lanes (experimental)**, Settings > Controllers, off by default,
shown while gamepads play as a guitar), guitar and bass play on two lanes, like Rock Band Blitz.
It applies from the next song.

- **Left lane** (red): any direction on the d-pad, or the left stick.
- **Right lane** (blue): A, B, X or Y. The right stick plays it too if **Whammy bar** is on
  something else, such as a trigger.
- **Chords** are both lanes together. You never strum: each press plays a note, so press again for
  a repeated note. Two buttons on one side can take turns on fast ones.
- Hold a long note's lane for as long as it lasts. Whammy and overdrive (Back, or the right stick
  up unless that stick plays the right lane) work as usual.
- The **Gamepad buttons** page's frets and strum, and Auto-strum, don't count while it's on. The
  shoulder buttons do nothing in the lanes, except in [Blitz](#blitz-experimental).

The song keeps every note of the difficulty you pick, at its own time and length. A tune that
rises goes right and one that falls goes left, and fast runs alternate between your thumbs.
Hammer-ons, trills, open notes and taps become ordinary notes; the highway still draws all five
lanes, with notes only on red and blue.

It's for whoever plays on a gamepad or the keyboard: with **Allow shared parts** on, a friend on a
real guitar keeps the normal five lanes, even on the same part. In [Head to
Head](#head-to-head-experimental), both players need a gamepad. A player who joins in the middle of
a song gets five lanes until the next one.

**Saves no scores.** The chart is easier than the real one, so a song that anyone in the band
plays this way saves nothing to profiles, career or leaderboards, and band3's score history leaves
that player's run out. **Not supported:** online play, keys, drums, vocals and the pro
instruments, which all play as they always have.

### Blitz (experimental)

With `gamepad_blitz` (**Blitz (experimental)**, Settings > Controllers, off by default, shown
while gamepads play as a guitar), one player plays the whole band, like Rock Band Blitz. Turn it
on, then play a song in Quickplay by yourself, on guitar or bass, with a gamepad or the keyboard.
It applies from the next song.

- **LB** and **RB** change parts, in the order drums, bass, guitar, keys. The song starts on the
  part you picked. The highway changes to the new part's notes, and what you miss mutes that
  instrument. The first notes after a change can go by without counting as misses, and a wrong
  press then doesn't end your streak. In a Big Rock Ending the part stays as it is.
- Every part is on two lanes and played as in [Two lanes](#two-lanes-experimental), which needn't
  be on. On drums the kick is on the left and the snare on the right, and drums hit together are
  one note.
- **Each part has its own multiplier.** Hitting its notes raises it, and a miss doesn't lower it.
- **The checkpoints decide how high multipliers can go.** They start at up to 4x. At each
  checkpoint (the song's sections, short ones joined together) the limit becomes the lowest part's
  multiplier plus 3, so keep all of them moving rather than one. A part with almost nothing to
  play before a checkpoint doesn't count against you.
- **Streaks pay.** 30 notes in a row, on any parts, earn bonus points, and so does every 10 after
  that, more each time until you miss.

All the parts are side by side, each on a road of its own color: drums green, bass red, guitar
yellow, keys orange. The one you're playing has the pads, and the view leans toward it when you
change. The others have their part's icon at the near end, and their notes go by at your sides. The
roads go three times as far as a normal highway, at the same scroll speed, so you can see what's
coming before you change. A road is dark until its part reaches the limit, then lights up: time to
go to another.

The ladder to the left of the roads, where the crowd meter is in other songs, has a row for each
multiplier, with every part's icon on its own. The ring around an icon fills up on the way to the
next multiplier. The yellow line is the limit, numbers in green are what the next checkpoint would
open, and a number in orange is where a part is holding the limit back. Under it is your streak.

To see one highway with only the part you're playing, turn off `blitz_road` (**Blitz side-by-side
highways**). A panel beside it shows the same as the ladder. It applies from the next song. In VR
it's always the one highway.

Overdrive works as usual, with the phrases of the part you picked. Star scores are raised to suit
the higher multipliers. You can't fail, there are no solos, and nobody can join until the song is
over. Changing difficulty from the pause menu starts the score over, as always, on the part you
picked. A restart keeps the part you were on.

**Saves no scores**, the same as two lanes. **Not in it:** vocals, the pro instruments, Rock Band
Blitz's coins and power-ups, and online play. With more than one player, or on another instrument,
songs play as if the setting were off.

## Playing on a touch screen

With `touch_controls` on (**Touch controls** in Settings > Controllers), tap notes where they reach
the bottom of the highway to play guitar, bass, drums or five-lane keys as player 1. It's made for
the Android version and works on a PC's touch screen too: [Touch controls](android.md#touch-controls).

## Instrument Lab

Press **F6** to open the Instrument Lab. It connects a virtual Xbox 360 instrument
(guitar, drums, keys, or a Mustang or Squier pro guitar) as its own player (player 2
by default) and plays it with the mouse, showing the exact data it sends. It is a tool
for checking how the game reads each instrument without the hardware. Its other tabs,
down its left side (Connected instruments, MIDI drums, MIDI keyboard, MIDI guitar, Pro
instruments, Microphones, Lag), are described below.

<img src="images/instrument-lab.png" alt="The Instrument Lab's virtual guitar: green, yellow and orange held, whammy at 0.6, and the XInput bytes it sends" width="600">

## PlayStation and Wii instruments

band3 plays Rock Band guitars and drum kits through their USB dongles (`hid_instruments`, on
by default; **Other console instruments** in Settings > Advanced turns it off, after a
restart):

- PS3 and Wii guitars and drum kits, and a PS3 or Wii MIDI Pro Adapter in drum mode
- PS3 Guitar Hero guitars (Les Paul, World Tour, Guitar Hero 5, Warriors of Rock), and the
  World Tour PC guitar
- PS4 guitars (MadCatz Stratocaster, PDP Jaguar) and drum kits (MadCatz, PDP)
- PDP Riffmaster and CRKD Gibson SG, in PS4 or PS5 mode
- CRKD guitars in PS3 mode (P3 or LM on the switch)

They show up as Xbox 360 instruments, each as its own player. The Instrument Lab's **Connected
instruments** tab shows each one's raw reports next to what the game receives; if one misbehaves,
press **Save 5-second capture** while playing the part that goes wrong, and include the file it
writes to `logs/` (next to the executable) with your report.

On Linux the dongles need to be readable by your user; install
`tools/linux/70-band3-rock-band-instruments.rules` as described at the top of that file.

## CRKD guitars in PC mode

Set the platform switch to PC and the dial to 8, to play it as an Xbox 360 Guitar Hero
guitar. Update its firmware first.

On dial 1 it is a gamepad: leave `controller_type` on guitar to play it, and set **Whammy bar**
(`gamepad_whammy`) to the left trigger. Tilt is the Back button there, so tilting in a menu can
also go back. Don't use dial 9, which is a keyboard.

## Xbox One instruments

On Windows, the same `hid_instruments` setting also plays Rock Band 4's Xbox One instruments:

- Guitars: MadCatz Stratocaster, PDP Jaguar, PDP Riffmaster, and the CRKD and Red Octane
  guitars in Xbox mode
- Drum kits: MadCatz, PDP and Red Octane

- **GameInput 3 or newer** is needed: band3 reads these through it, since XInput doesn't list
  them. Many games install it; if the log says it's missing, install Microsoft's GameInput
  redistributable.
- **Wireless** instruments pair through an Xbox Wireless Adapter for Windows (not the Xbox 360
  receiver), as with a console. A Jaguar needs its firmware updated first.
- **No driver change** is needed. Close RB4InstrumentMapper while band3 runs, or both read the
  same instrument.
- **Not read yet:** the Rock Band 4 wireless legacy adapter (its connection is logged). Play a
  360 instrument through an Xbox 360 wireless receiver for Windows instead.

They show up as Xbox 360 instruments, each as its own player, in the Instrument Lab's
**Connected instruments** tab like the dongles. These haven't been tried on hardware yet: if
you have one, send a **Save 5-second capture** of each fret, strum, the whammy, tilt, and
pickup switch (or each pad, cymbal, and pedal), along with what went wrong. Drum velocity is the
least certain part.

## MIDI drum kits

Turn on `midi_drums` (**MIDI drum kit** in Settings > Controllers, then restart) to play an electronic drum kit
over MIDI as a Rock Band pro drum kit, without a MIDI Pro Adapter. It uses the first MIDI
input unless `midi_drums_device` names one (or part of one's name), and picks up a kit
plugged in after the game starts.

Notes follow [RPCS3](https://github.com/RPCS3/rpcs3)'s emulated MIDI Pro Adapter: snare 38, toms 48/45/41, hi-hat 42/46, ride 51, crash
49, kick 36, hi-hat pedal 44 (the second pedal). Change any of them with
`midi_drums_notes`, e.g. `44=Kick,40=Snare`, the same format as RPCS3's overrides. The
Instrument Lab's **MIDI drums** tab shows what each note you hit played.

The kit has no menu buttons, so as in RPCS3: hi-hat pedal three times then snare is Start,
then the rim is Select, and then kick holds the kick for the song category menu (snare or
floor tom lets go). Turn these off with `midi_drums_combos`.

## MIDI keyboards

Turn on `midi_keys` (**MIDI keyboard** in Settings > Controllers, then restart) to play a USB MIDI
keyboard as Rock Band 3's keytar, for Keys and Pro Keys, with no other controller: the
menus, pausing and overdrive come from the keyboard too. It joins as its own player.

- **Port:** the first MIDI input no other band3 MIDI device has, so a kit and a keyboard take
  one each, unless `midi_keys_device` names one. Settings > Controllers' **Keyboard port** says which
  it will open. A keyboard plugged in later is picked up.
- **Range:** the keytar's 25 keys start at `midi_keys_base_note` (**Keyboard lowest C**), 48 (C3) by
  default, the lowest C of most 25-key keyboards. On a bigger or transposed keyboard, press
  the C you want lowest, read its note off the Instrument Lab's **MIDI keyboard** tab and set
  Keyboard lowest C to it. Notes outside the 25 keys play nothing.

In a song (practice included) every key plays, as hard as it's struck, on Keys and Pro Keys
alike. Outside a song, and while one is paused, the lowest octave is the menu buttons; the
13 keys above it still play keys, which the menus ignore:

| Key | C | C# | D | D# | E | F | F# | G | G# | A | A# | B |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Button | Left | Y | Down | X | Up | Right | Back | A | - | B | - | Start |

The white keys are the d-pad, A, B and Start, and the black keys the rarer Y, X and Back;
G# and A# do nothing. To join a song, press Start: the octave's B, or the sustain pedal.

- **Pause:** in a song, hold the lowest and highest C together for a second. That presses
  Start once; let go of one of them before it can pause again. Both still play while held;
  no chart asks for the two at once, so at worst they cost an overhit.
- **Overdrive:** the mod wheel at least half way up, or the pitch bend more than half way
  from center either way, whichever the keyboard has.
- **Sustain pedal:** Start, held while the pedal is, in a song or not.

The Instrument Lab's **MIDI keyboard** tab shows the port it plays, the base note, whether
keys are playing or menu buttons right now, and what each of the last messages did. For a
first keyboard, check:

1. The tab says it's playing your keyboard's port, and each key you press shows its note.
2. Keyboard lowest C is right: the lowest C shows `Left` in the menus (`key 0` in a song), and the
   highest `key 24`.
3. The lowest octave gets you through the menus to a song.
4. A song scores on Keys and on Pro Keys.
5. Both Cs held for a second pause it, and the menu keys move in the pause menu.
6. The mod wheel or the pitch bend deploys overdrive.

## MIDI guitars (experimental)

Turn on `midi_guitar` (**MIDI guitar** in Settings > Controllers, then restart) to play a real guitar
with a hexaphonic MIDI pickup, such as a Fishman TriplePlay or a Roland GK pickup into a
GK-to-MIDI converter, as Rock Band 3's Pro Guitar (a 22-fret Squier). It joins as its own
player, and the menus come from the guitar too.

**This hasn't been tried with a real guitar.** It was built and tested by sending the MIDI a
pickup would send. If you have one, see [Trying it out](#trying-a-midi-guitar) below and tell us
how it went.

A plain guitar through a Rocksmith Real Tone Cable or another audio interface won't work: band3
needs to know which string each note is on, which only a pickup with one channel per string
sends.

### Setting it up

- **Pickup:** set it to **mono mode**, one MIDI channel per string. In poly mode every string
  arrives on one channel and can't be told apart.
- **Port:** the first MIDI input no other band3 MIDI device has, unless `midi_guitar_device`
  names one. Settings > Controllers' **Guitar port** says which it will open.
- **String channels** (`midi_guitar_channels`): each string's channel, low E first. The default
  `6 5 4 3 2 1` is the usual layout, with string 1 (high E) on channel 1. `-` leaves a string
  out.
- **Open notes** (`midi_guitar_tuning`): each string's open note, low E first, as names or MIDI
  note numbers. Standard tuning is `E2 A2 D3 G3 B3 E4`; drop D is `D2 A2 D3 G3 B3 E4`. A fret
  is the note played minus its string's open note, so a capo or another tuning needs these
  changed.
- **Bass:** for Pro Bass on a 4-string bass pickup that numbers its strings from G, set the
  channels to `4 3 2 1 - -` and the open notes to `E1 A1 D2 G2 C3 F3`. The last two don't
  matter.

The channels, open notes and pedal settings take effect as you change them. The ports take a
restart.

### Controls

In a song (practice included), every string plays at the fret it's played on, as hard as it's
picked. Pitch bends and slides change nothing; a fret only changes with a new note.

Outside a song, and while one is paused, the guitar works the menus. Fretted notes do nothing
there.

| Open string, picked alone | Button |
|---|---|
| Low E | Down |
| A | Up |
| D | Left |
| G | Right |
| B | B (back) |
| High E | A (select) |
| Four or more open strings strummed together | Start |

- A picked open string waits 40 ms before it presses its button, to tell it from a strum.
- **Overdrive:** a MIDI pedal or footswitch, MIDI controller 64 (sustain) by default
  (**Overdrive pedal**, `midi_guitar_overdrive_cc`). Pressed in a song, it deploys overdrive; in menus it does
  nothing. If your pickup has no pedal input, plug the pedal into another MIDI device, such as a
  MIDI foot controller or a keyboard's sustain jack, and set **Pedal port**
  (`midi_guitar_overdrive_device`) to it; only its pedal is read. If pressing the pedal reads
  as letting it go, turn on **Invert pedal** (`midi_guitar_invert_pedal`).
- **Pause:** press Start on another controller, or Escape for band3's own pause menu. The
  guitar has no pause of its own.

### Not supported yet

- Muted strums (the X notes) and 5-lane Guitar or Bass parts.
- Tracking glitches pass straight through: a ghost note or an octave jump reaches the game as
  a wrong note. Tune them out in the pickup's own sensitivity settings.

### Trying a MIDI guitar

The Instrument Lab's **MIDI guitar** tab (F6) shows the port, each string's channel, open note,
fret and how hard it's sounding, the pedal, and what each of the last messages did. The launcher's
Controllers screen shows the strings too. For a first try, check:

1. The tab says it's playing your pickup's port.
2. Each string shows up on its own row, open at fret 0, and the 12th fret reads 12. If notes
   land on the wrong strings, fix **String channels**; if frets are off, **Open notes**.
3. The open strings get you through the menus to a Pro Guitar song, and a strum is Start.
4. A song scores, chords included.
5. The pedal deploys overdrive.

If something is wrong, a screenshot of the tab and the log (in `logs/`, next to the executable)
help most.

## Microphones

You can sing through microphones on this PC as Xbox 360 USB microphones (`usb_mics`, on by
default; **PC microphones** in Settings > Advanced turns it off, after a restart). Pick them
in Settings > Audio > Microphones. The first mic slot uses the system's default
recording device unless `usb_mic_devices` names microphones (or parts of their names),
comma separated, one per slot, for harmonies. Microphones plugged in after the game starts
are picked up.

The game connects the mic, offers the vocal parts (Solo, Harmony) and scores what it hears.
That's been tested with the test tone; singing into a real microphone hasn't been scored in a
test yet.

- **Checking a slot without a mic:** set `usb_mic_test_tone` to a pitch in Hz (e.g. 220) and
  the first slot sings that steady tone.
- **Instrument Lab:** the **Microphones** tab shows what records each slot, whether the game
  has connected it and how much audio it has taken (also logged as `USB mics: ...`).

The game plays your voice back about 80 ms late. **Faster mic playback**
(`usb_mic_monitor`, under Microphones) has band3 play the mics to the speakers itself, in
about 30 ms, through its own copy of the game's mic EQ and compressor. The game still adds its
reverb and overdrive echo; the song, calibration and scoring don't change.

- If the speakers won't open, the game plays the mics back as usual. Nothing plays under
  `audio_mute`.

On Linux, PipeWire buffers the mic and the speakers by the size of buffer band3 asks for, so
with monitoring on band3 asks for 512 frames (10.7 ms) instead of 1024, for its mics and for the
game's sound alike. On a Steam Deck with a USB mic and HDMI output that takes what PipeWire
holds from about 117 ms to 67-75 ms; smaller buffers clicked in songs. band3 picks the size at
startup: switching monitoring on mid-game keeps the long buffers until the next start. The
song's sound also comes out about 20 ms sooner with monitoring on, so check the audio
calibration after switching it. Set `SDL_AUDIO_DEVICE_SAMPLE_FRAMES` in the environment to try
another size.

Of those 67-75 ms, 21 are headroom SteamOS keeps on every Deck output (`api.alsa.headroom`
1024), headphones and speakers included. A TV over HDMI then adds its own delay, often 30-100 ms
outside its game mode: headphones on the Deck, or the TV's game mode, are the quickest way to
hear yourself.

## Pro Keys and Pro Guitar

band3 hands the game a keytar's keys and a pro guitar's frets and strings itself, since RB3
reads them through an Xbox 360 system call ReXGlue doesn't implement. It works for the
Instrument Lab's instruments, a MIDI keyboard or guitar, or a real one on Windows with `input_backend =
xinput`, and both score in game.

- The Instrument Lab's **Pro instruments** tab shows, per player, the type the game sees and
  the bytes band3 gave it.
- Keep the SDK's stick deadzones (`left_stick_deadzone_percentage`,
  `right_stick_deadzone_percentage`) at 0: these instruments send their keys and frets in the
  stick values.

## Sharing a part (experimental)

With `duplicate_parts` (**Allow shared parts**, Settings > Gameplay, on by default), more than one
player can pick the same part, such as two guitarists or two drummers, up to the game's four
players. Each gets a track of their own, at their own difficulty, and plays their own notes,
overdrive and streak. On Rock Band 3 Deluxe, each also gets their own end-of-song count of
missed notes and their own full-combo ring.

- Any instrument joins any player slot, and more than two guitars can join.
- Only in Quickplay songs and setlists. Career, tour, battles, training and practice keep
  one player to a part, and so does a band that's joining or in an online game, since
  every console or PC in it has to agree on the parts. Being signed in online doesn't
  stop it: while two players share a part, anyone trying to join the band online is
  turned away as if the band were full.
- Vocals stay one singer to a part.
- With the setting off, a part someone has can be highlighted but not picked, as in Rock
  Band 3.

- The part's audio keeps playing while any of its players is hitting notes. Whammy and the
  overdrive reverb follow its first player.
- A song where players shared a part saves nothing: no scores or stars in the profile, no
  career goals, nothing online. The results screen still shows it, and the
  [score history](integrations.md#score-history) keeps its runs, marked, out of the bests.

## Head to Head (experimental)

Rock Band 1's Head to Head: two players on the same part play against each other instead of
as a band. With `head_to_head` (**Head to Head (experimental)**, Settings > Gameplay, on by default),
pick **Play Now** on the main menu: **Head to Head** is under Tour (under Brutal Mode with Rock Band 3 Deluxe r1799 or later). It asks for a mode, **Score
Duel** or **Tug of War**, then goes to the song select as Quickplay does. Backing out of the
song select to the main menu leaves Head to Head; quitting a song, or carrying on from the
results, goes back to its song select.

**The lobby.** Exactly two players, whatever **Allow shared parts** is set to:

- A third controller can't join.
- Both play the same part. The first to pick one fixes it, and the second can pick only that
  one (on Rock Band 3 Deluxe the other parts are grayed out). It's the exact part: guitar
  against guitar, not bass, and Pro Guitar or Pro Drums only against the same.
- Each player picks their own difficulty.
- Vocals can't be picked.
- The song starts once both players are ready on the same part, never with one.

**In both modes:**

- Nobody fails. A player who would fail out keeps playing to the end of the song.
- There's no band: no band meter, band score or band stars, and one player's overdrive
  doesn't multiply the other's score. Beside each highway are that player's accuracy so far
  (the share of their notes hit) and score, with a gem of the player's color by it: blue
  for the left highway, orange for the right.
- **The gauge** between the highways shows who's ahead: a chrome tube that fills from the
  center toward the leader in their color, a needle that glides there, the mode on the left
  above it, and each player's gem and name at their end below. In Score Duel it leans toward
  the better accuracy (a 10-point lead pins it to that end) and the gold text above it names
  the leader and their lead, or says EVEN; in Tug of War it's the meter (below). It shows only
  while a head-to-head song is being played: not over the pause menu, band3's own menus or
  the results. With Windows' "Show animations in Windows" off, the needle moves without
  gliding and nothing flashes or pulses. The gauge is drawn by band3 over the window, so the
  [CRT output](integrations.md#crt-tv-groovy_mister) and VR don't show it: there, Tug of War shows its meter as a
  text rope (TUG OF WAR over a line of bars with an O), as does the window while either is
  on, and Score Duel shows none.
- The results screen says who won ("Player 1 wins", or the profile's name), or "Draw", with
  each player's accuracy to a tenth of a percent.
- Nothing is saved to the profile: no scores or stars, no leaderboards, career goals or
  online. The [score history](integrations.md#score-history) keeps both players' runs, marked
  with the mode and whether each won, lost or drew (the History tab shows "score duel won",
  "tug of war lost" and so on), out of the bests.

### Score Duel

Both players play the whole song, each on their own highway. The higher **accuracy** wins: the
share of your own chart's notes you hit. That makes it fair between difficulties: an Easy
player who hits every note beats an Expert player on 90%, though the Expert player scores more.
Equal accuracy goes to the higher score, and equal both is a draw. Unison phrases stay: when
both players hit all of theirs, both get the Unison Bonus.

### Tug of War

The song is split into **turns** that alternate between the two players. During the other
player's turn your highway is empty, and **YOUR TURN** shows over the readout of whoever's
turn it is. The part's audio follows the player whose turn it is.

- Turns follow the song's head-to-head sections when its chart marks both players' (Rock Band
  1 and 2 era charts did, with notes 105 and 106 on the part's track). Otherwise they follow
  the song's practice sections, player 1 first; a song without sections changes turns every
  30 seconds. A section with fewer than 8 notes joins the next.
- Your accuracy, score and stars count only your own notes.
- No unisons: in Tug of War only one player has notes at a time, so the song's unison phrases
  are ordinary overdrive phrases, each player earning overdrive from their own part of one.

The **meter** (the gauge between the highways) starts in the center. The gold text above it
says which turn this is, the gem of the player whose turn it is pulses, and PLAYING blinks by
their name. After each turn it swings toward
whoever did better, comparing the share of their turn's notes the player hit with the other
player's share in the turn before: the bigger the gap, the further it moves, a quarter of the
way to the end for a 100% turn after a 0% one. When the song ends, the player it leans toward
wins; dead center is a draw. There's no knockout: however far it goes, the song plays to the
end. The results screen also says where the meter ended ("The meter ended toward Player 1:
75%").

**Songs with very many tracks.** A song with 16 or more tracks has no room for the second player's own copy of the part, so both play the part's one
track, as with shared parts. Tug of War still takes turns there, and the meter still judges
each turn by its player's hits in it, but both highways show the whole chart (play along in
the other's turn if you like: it counts for your score and accuracy, not the meter), and
overdrive, stars, difficulty and the part's audio follow the whole chart and the first player.

**Not supported:** vocals, online play (Head to Head shows a message instead while the band is
online), more than two players, and players on different parts (guitar against drums, or a
part against its pro version).

## Controller lag

On top of calibration, RB3 builds in extra lag for each controller type, from the Xbox
hardware's own delay (45 ms for an Xbox guitar, 36 ms for Xbox drums). band3's PlayStation,
Wii and MIDI instruments reach the game as Xbox ones, so they get those numbers too. The
Instrument Lab's **Lag** tab shows, per player, the type the game sees and the lag it uses.

`joypad_lag` (**Controller delay** in Settings > Controllers, then restart) changes it per type, comma
separated. It's per type, so a real Xbox instrument of the same type changes too:

| Value | Means |
|---|---|
| `5=20,8=30` | Xbox guitars 20 ms, Xbox drums 30 ms |
| `type=ms/video/audio` | also sets the lag the calibration tests assume |
| `8=/30/` | a blank part keeps the game's number |

Rock Band 3 Deluxe's **Controller Input Offsets** changed the same lag. band3 takes them out of
Deluxe's settings so there's one place for it: the first time band3 starts with Deluxe, the
offsets you had saved there are carried into `joypad_lag`.

**SDL or XInput:** through SDL (the default `input_backend`) a controller can be up to a display
refresh behind (16.7 ms at 60 Hz; about 30 ms over Remote Desktop), since the SDK reads SDL
only on the window's thread. On Windows, `input_backend = xinput` reads Xbox 360 instruments
and other XInput controllers every 4 ms or so instead. The `hid_instruments` ones, MIDI and the
Instrument Lab don't go through SDL and aren't affected. The [test harness](dev/test-harness.md)'s
`present_stats` `ui_round_trip` measures that thread's delay.
