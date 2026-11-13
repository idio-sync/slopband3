# Instruments and microphones

Controllers are read through SDL by default, or through XInput on Windows with
`input_backend = xinput`. Each controller is its own player, up to four. Gamepads and the
keyboard play as `controller_type` (a guitar by default); real Xbox 360 instruments keep
their own type.

A Rock Band guitar's pickup switch picks the overdrive effect. A Guitar Hero guitar has no
such switch: its tilt sensor sends on the same input, so if the game takes it for a Rock
Band guitar, turning it face up changes the effect mid-song. As on the Xbox 360, band3
plays each guitar as the kind it reports itself (`guitar_type`, **Guitars play as** in
Settings > Controllers). It can't tell on Linux, or for a guitar that isn't an Xbox 360 one;
choose Guitar Hero guitars there, or Rock Band guitars to keep a guitar's effect switch.

## Instrument Lab

Press **F6** to open the Instrument Lab. It connects a virtual Xbox 360 instrument
(guitar, drums, keys, or a Mustang or Squier pro guitar) as its own player (player 2
by default) and plays it with the mouse, showing the exact data it sends. It is a tool
for checking how the game reads each instrument without the hardware. Its other tabs
(Connected instruments, MIDI drums, MIDI keyboard, MIDI guitar, Microphones, Pro instruments, Lag) are
described below.

<img src="images/instrument-lab.png" alt="The Instrument Lab's virtual guitar: green, yellow and orange held, whammy at 0.6, and the XInput bytes it sends" width="600">

## PlayStation and Wii instruments (experimental)

Turn on `hid_instruments` (**Other consoles' instruments** in Settings > Controllers, on the launcher or in game, then restart) to play Rock Band guitars and
drum kits through their USB dongles:

- PS3 and Wii guitars and drum kits, and a PS3 or Wii MIDI Pro Adapter in drum mode
- PS4 guitars (MadCatz Stratocaster, PDP Jaguar) and drum kits (MadCatz, PDP)
- PDP Riffmaster and CRKD Gibson SG, in PS4 or PS5 mode

They show up as Xbox 360 instruments, each as its own player. This is new and hasn't been
tried on every model yet. The Instrument Lab's **Connected instruments** tab shows each
one's raw reports next to what the game receives; if one misbehaves, press **Save a 5
second capture** while playing the part that goes wrong, and include the file it writes
to `logs/` (next to the executable) with the report.

On Linux the dongles need to be readable by your user; install
`tools/linux/70-band3-rock-band-instruments.rules` as described at the top of that file.

The report layouts come from [PlasticBand](https://github.com/TheNathannator/PlasticBand)'s
documentation, cross-checked against
[PlasticBand-Unity](https://github.com/TheNathannator/PlasticBand-Unity).

## Xbox One instruments (experimental)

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
you have one, send a **Save a 5 second capture** of each fret, strum, the whammy, tilt and
pickup switch (or each pad, cymbal and pedal), with what went wrong. Drum velocity is the least
certain part.

The report layouts come from PlasticBand's documentation, cross-checked against
[RB4InstrumentMapper](https://github.com/TheNathannator/RB4InstrumentMapper) and SDL's
GameInput driver.

## MIDI drum kits

Turn on `midi_drums` (**MIDI drum kit** in Settings > MIDI, then restart) to play an electronic drum kit
over MIDI as a Rock Band pro drum kit, without a MIDI Pro Adapter. It uses the first MIDI
input unless `midi_drums_device` names one (or part of one's name), and picks up a kit
plugged in after the game starts.

This is adapted from [RPCS3](https://github.com/RPCS3/rpcs3)'s emulated MIDI Pro Adapter.
Notes follow the adapter's layout: snare 38, toms 48/45/41, hi-hat 42/46, ride 51, crash
49, kick 36, hi-hat pedal 44 (the second pedal). Change any of them with
`midi_drums_notes`, e.g. `44=Kick,40=Snare`, the same format as RPCS3's overrides. The
Instrument Lab's **MIDI drums** tab shows what each note you hit played.

The kit has no menu buttons, so as in RPCS3: hi-hat pedal three times then snare is Start,
then the rim is Select, and then kick holds the kick for the song category menu (snare or
floor tom lets go). Turn these off with `midi_drums_combos`.

## MIDI keyboards

Turn on `midi_keys` (**MIDI keyboard** in Settings > MIDI, then restart) to play a USB MIDI
keyboard as Rock Band 3's keytar, for Keys and Pro Keys, with no other controller: the
menus, pausing and overdrive come from the keyboard too. It joins as its own player.

- **Port:** the first MIDI input no other band3 MIDI device has, so a kit and a keyboard take
  one each, unless `midi_keys_device` names one. Settings > MIDI's **Keyboard port** says which
  it will open. A keyboard plugged in later is picked up.
- **Range:** the keytar's 25 keys start at `midi_keys_base_note` (**Lowest C**), 48 (C3) by
  default, the lowest C of most 25-key keyboards. On a bigger or transposed keyboard, press
  the C you want lowest, read its note off the Instrument Lab's **MIDI keyboard** tab and set
  Lowest C to it. Notes outside the 25 keys play nothing.

In a song (practice included) every key plays, as hard as it's struck, on Keys and Pro Keys
alike. Outside a song, and while one is paused, the lowest octave is the menu buttons; the
13 keys above it still play keys, which the menus ignore:

| Key | C | C# | D | D# | E | F | F# | G | G# | A | A# | B |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Button | Left | Y | Down | X | Up | Right | Back | A | - | B | - | Start |

The white keys are the d-pad, A, B and Start, and the black keys the rarer Y, X and Back;
G# and A# do nothing. To join a song, press Start: the octave's B, or the sustain pedal.

A key keeps the meaning it had when it went down until it's let go: a key held as the song
pauses stays a key, and one held as the song starts stays a button, so holding the pause
chord doesn't leave Left held in the pause menu.

- **Pause:** in a song, hold the lowest and highest C together for a second. That presses
  Start once; let go of one of them before it can pause again. Both still play while held;
  no chart asks for the two at once, so at worst they cost an overhit.
- **Overdrive:** the mod wheel at least half way up, or the pitch bend more than half way
  from centre either way, whichever the keyboard has.
- **Sustain pedal:** Start, held while the pedal is, in a song or not.

The Instrument Lab's **MIDI keyboard** tab shows the port it plays, the base note, whether
keys are playing or menu buttons right now, and what each of the last messages did. For a
first keyboard, check:

1. The tab says it's playing your keyboard's port, and each key you press shows its note.
2. Lowest C is right: the lowest C shows `Left` in the menus (`key 0` in a song), and the
   highest `key 24`.
3. The lowest octave gets you through the menus to a song.
4. A song scores on Keys and on Pro Keys.
5. Both Cs held for a second pause it, and the menu keys move in the pause menu.
6. The mod wheel or the pitch bend deploys overdrive.

## MIDI guitars (experimental)

Turn on `midi_guitar` (**MIDI guitar** in Settings > MIDI, then restart) to play a real guitar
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
  names one. Settings > MIDI's **Guitar port** says which it will open.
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

- A picked open string waits 40 ms before it presses its button, to tell it from a strum. A
  button is a short tap, however long the string rings.
- A note keeps the meaning it had when it was picked: a string still ringing as a song starts
  doesn't play into it.
- **Overdrive:** a MIDI pedal or footswitch, MIDI controller 64 (sustain) by default
  (`midi_guitar_overdrive_cc`). Pressed in a song, it deploys overdrive; in menus it does
  nothing. If your pickup has no pedal input, plug the pedal into another MIDI device, such as a
  MIDI foot controller or a keyboard's sustain jack, and set **Pedal port**
  (`midi_guitar_overdrive_device`) to it; only its pedal is read. If pressing the pedal reads
  as letting it go, turn on **Invert pedal** (`midi_guitar_invert_pedal`).
- **Pause:** press Start on another controller, or Escape for band3's own pause menu. The
  guitar has no pause of its own.

### Not supported yet

- Muted strums (the X notes): a muted string sends no clear note, so these can't be hit.
- Playing 5-lane Guitar or Bass parts on the Pro Guitar: the guitar doesn't report the five
  colours.
- Tracking glitches pass straight through: a ghost note or an octave jump reaches the game as
  a wrong note. The pickup's own sensitivity settings are the place to tune them out.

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

## Microphones (experimental)

Turn on `usb_mics` (**PC microphones** in Settings > Audio, on the launcher or in game, then restart) to sing through microphones on
this PC as Xbox 360 USB microphones. The first mic slot uses the system's default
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

The game plays your voice back about 80 ms late. **Hear yourself sooner**
(`usb_mic_monitor`, under Microphones) has band3 play the mics to the speakers itself, in
about 30 ms, through its own copy of the game's mic EQ and compressor. The game still adds its
reverb and overdrive echo; the song, calibration and scoring don't change.

- Not copied: the gentle pitch correction the game gives a single singer in Solo vocals.
- If the speakers won't open, the game plays the mics back as usual. Nothing plays under
  `audio_mute`.
- Windows' "Listen to this device" does much the same, without the effects; turn the game's
  mic volume down if you use that instead.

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

With `duplicate_parts` (**Players can share a part**, Settings > Gameplay), more than one
player can pick the same part, such as two guitarists or two drummers, up to the game's four
players. Each gets a track of their own, at their own difficulty, and plays their own notes,
overdrive and streak.

- Any instrument joins any player slot, and more than two guitars can join.
- Only in Quickplay songs and setlists. Career, tour, battles, training and practice keep
  one player to a part, and so does a band that's online (or can be joined online), since
  every console or PC in it has to agree on the parts.
- Vocals stay one singer to a part; harmonies give singers parts of their own.
- With the setting off, a part someone has can be highlighted but not picked, as in Rock
  Band 3.

- The part's audio keeps playing while any of its players is hitting notes, and cuts out
  only when they're all missing. Whammy and the overdrive reverb follow its first player.
- A song where players shared a part saves nothing: no scores or stars in the profile, no
  career goals, nothing online. The results screen still shows it, and the
  [score history](integrations.md#score-history) keeps its runs, marked, out of the bests.

Still to come (see the
[design](superpowers/specs/2026-11-13-duplicate-parts-design.md)): the players'
strikelines light up together.

## Controller lag

On top of calibration, RB3 builds in extra lag for each controller type, from the Xbox
hardware's own delay (45 ms for an Xbox guitar, 36 ms for Xbox drums). band3's PlayStation,
Wii and MIDI instruments reach the game as Xbox ones, so they get those numbers too. The
Instrument Lab's **Lag** tab shows, per player, the type the game sees and the lag it uses.

`joypad_lag` (**Delay per controller type** in Settings > Controllers, then restart) changes it per type, comma
separated. It's per type, so a real Xbox instrument of the same type changes too:

| Value | Means |
|---|---|
| `5=20,8=30` | Xbox guitars 20 ms, Xbox drums 30 ms |
| `type=ms/video/audio` | also sets the lag the calibration tests assume |
| `8=/30/` | a blank part keeps the game's number |

**SDL or XInput:** through SDL (the default `input_backend`) a controller can be up to a display
refresh behind (16.7 ms at 60 Hz; about 30 ms over Remote Desktop), since the SDK reads SDL
only on the window's thread. On Windows, `input_backend = xinput` reads Xbox 360 instruments
and other XInput controllers every 4 ms or so instead. The `hid_instruments` ones, MIDI and the
Instrument Lab don't go through SDL and aren't affected. The [test harness](test-harness.md)'s
`present_stats` `ui_round_trip` measures that thread's delay.

## Mouse in menus

In the game's menus, pointing at a button or a list's row highlights it, a left click presses
A (select), a right click B (back), and the wheel presses the d-pad up or down. The presses
join player 1's controller, so the mouse works with nothing plugged in. `mouse_menus` (**Mouse in
menus**, Settings > Controllers > Menus) turns it off.

Limits:

- It stops while a song is played, where A and B would be frets. Its loading screen, pause
  menu and results take it.
- Pointing highlights only what a controller could move to: the focused menu's buttons and
  lists. Music library headers can't be pointed at.
- A list's rows highlight only where the list doesn't scroll; the wheel scrolls to the others.
  A carousel only scrolls with the wheel.
- Buttons are found by their text, so pointing beside it, or at the music library's columns
  right of a song's title, misses.
- While a player's overshell menu is open, pointing changes nothing and clicks go to that menu.
- Clicks on band3's or the SDK's windows (the pause menu, F6, F10) stay with them.

## Typing to search songs

On the song list, start typing and Rock Band 3 Deluxe's search opens with what you typed, as
RB3Enhanced does on the Xbox 360 and RPCS3. It needs a Deluxe with keyboard search (one with
`dx_keyboard.dta`). `keyboard_search` (**Type to search**, Settings > Controllers > Menus) turns it
off.

- On the song list, letters, digits, space and punctuation type instead of pressing their
  bound buttons. The arrows, Enter, Backspace and the function keys keep their binds;
  `` ` `` opens Deluxe's console.
- The first key of a search is read as on a US keyboard; the rest follow your layout.
- While typing in the search: left and right move the caret, up and down go through earlier
  searches, Enter searches, Tab stops typing, and ctrl+a, c, x and v work.
- Escape always opens band3's pause menu. Nothing changes during a song or while the pause
  menu or the Rooms panel has the controller.
