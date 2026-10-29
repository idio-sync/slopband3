# MIDI Pro Guitar (experimental) — design

2026-10-28

## Intent

Let a real guitar with a hexaphonic (per-string) MIDI pickup — Fishman
TriplePlay, a Roland GK pickup into a GK-to-MIDI converter, or anything else
that sends each string on its own MIDI channel — play RB3's Pro Guitar through
band3, with no Squier, Mustang or MIDI Pro Adapter.

Nobody on the project owns such a guitar. The feature ships **experimental and
off by default**, and is built so that someone who does own one can try it and
send back something useful (Instrument Lab view, logs). Everything we can check
without the hardware is checked by tests and the game test harness.

A plain guitar through a mono audio cable (Rocksmith Real Tone Cable) is out of
scope: it gives no string information. This design leaves room for a later
audio-to-pitch front end to feed the same translator, but builds none.

## Why it works at all

RB3's Pro Guitar isn't buttons. Per string it reads a fret (0 = open, up to 22)
and a velocity (1–127, 0 = silent): `ProGuitarInputs` in
`src/Input/instruments.h`, packed by `EncodeProGuitar` in
`src/Input/instruments.cpp`. A hex MIDI pickup in mono mode sends, per string:
channel = string, note number = open-string note + fret, note-on/off velocity =
the string sounding. That is a direct mapping.

## Goals

- A MIDI input port read as a Pro Guitar (Squier model, 22 frets) on its own
  player slot, behind a new setting, off by default, labelled experimental.
- Strings, frets and strums reach the game correctly from per-string MIDI.
- The menus, overdrive and pause are reachable without any other controller on
  the guitar's slot (see "Buttons" below).
- Tested end to end in the game harness without a guitar.
- A tester with real hardware can see exactly what band3 received and did.

## Non-goals

- Audio input, pitch detection, the Rocksmith cable.
- Muted ("x") strums. A muted string gives a hex pickup no clean pitch; how a
  real unit behaves can't be learned without one. Leave muted gems unhittable
  for now and say so in the docs.
- Guessing strings from pitch when notes arrive on a single channel (poly
  mode). The tester must put their unit in mono / per-string mode; band3 logs a
  hint when every note arrives on one channel.
- Pitch-bend as anything (bends, slides, overdrive): ignored.

## Anti-goals

- Fret values that flicker while a string bends or slides — worse than useless
  to a tester. Pitch bend must never change a reported fret.
- Anything that changes how existing instruments (MIDI keys, MIDI drums, real
  Pro Guitars, the MPA) behave.
- A setting that's on by default or presented as finished.

## Decisions (made in conversation)

### Shape: follow MIDI keys

Mirror the MIDI keyboard's split (`src/Input/midi_keys.h`,
`midi_keys_driver.h`, `midi_port.h`):

- `src/Input/midi_guitar.h/.cpp` — a pure translator, time passed in, no
  hardware: MIDI messages + timestamps + mode (playing / menus) in,
  `ProGuitarInputs` out, plus `Event`s describing what each message did.
- `src/Input/midi_guitar_driver.h/.cpp` — `MidiPort` + the translator,
  reported to RB3 as a Squier (`ProGuitarCaps(ProGuitarModel::kSquier)`) on its
  own slot. Status struct for the Instrument Lab and launcher, like
  `MidiKeysStatus`.
- Harness injection like `InjectMidiKeysMessage` and a `*_test_device`
  setting like `midi_keys_test_device`.

### Strings and frets

- MIDI channels → strings: **one channel setting per string** (or "none"),
  defaulting to channels 1–6 with 1 = high E (the TriplePlay default as far as
  we know — verify against its manual). Per-string channels, rather than a
  "first channel + direction" pair, also cover 4-string bass units, which
  usually number from G, and units whose extra string RB3 has no slot for
  (set it to none; its notes are dropped). *Builder-check call.*
- Fret = note − that string's open note. Open notes default to standard
  tuning, E2 A2 D3 G3 B3 E4 = 40 45 50 55 59 64, one setting per string so drop
  and alternate tunings work (a single "transpose" is not enough for drop D).
- Bass: in scope only as far as these settings reach. RB3's Pro Bass on a
  Squier reads the four low strings, so a bass hex pickup is low E/A/D/G set
  to its four channels with open notes E1 A1 D2 G2 = 28 33 38 43, B and high E
  none. Document those values in docs/instruments.md; no presets, no
  bass-specific code or tests beyond one unit test with that layout.
  *Builder-check call.*
- Hex-pickup glitches (ghost notes on the attack, octave jumps) are **passed
  through, not filtered**: filtering means holding note-ons back and adds
  latency in songs, and we can't tune a filter without real hardware. The
  unit tests pin the pass-through behaviour so a later filter is a deliberate
  change. Tracking quality is the pickup's own sensitivity settings' job.
  *Builder-check call.*
- Notes below the open note or past fret 22: dropped, reported as an Event and
  logged once per kind.
- Note-on sets the string's fret and velocity; note-off (or note-on velocity
  0) clears the velocity and keeps the fret. A new note-on on a sounding string
  replaces it (re-strum / hammer-on / pull-off).
- Each note-on stays visible at least 30 ms even if its note-off comes sooner,
  as midi_keys does, so RB3 (about one read a frame) doesn't miss it.
- Pitch bend: ignored entirely.

### Buttons — the user approved this mapping

Outside a song, or with it paused (the same "menus" mode midi_keys uses),
**open strings plucked alone** are buttons; fretted notes do nothing:

| Open string | Button |
|---|---|
| low E | Down |
| A | Up |
| D | Left |
| G | Right |
| B | B |
| high E | A |
| four or more open strings within ~40 ms | Start |

The strum-to-Start rule means a single pluck must wait ~40 ms before it fires
its button, to see whether a strum follows; that delay is menus-only. A strum
fires Start only, not the individual buttons. Buttons hold at least 100 ms,
as midi_keys' do. Each note's meaning is fixed at its note-on (midi_keys'
rule), so a string ringing across a menus→song change doesn't turn into a
button or vice versa.

In a song every string plays.

**Overdrive:** a MIDI CC, default 64 (sustain pedal), setting to change it;
at or above 64 (half way) = overdrive held. It is read from the guitar's port
and, if set, from a second **"overdrive device"** port (empty = guitar's port
only). A TriplePlay has, as far as we know, no pedal jack, so its owner needs
some other USB MIDI device for the footswitch — a MIDI foot controller or a
keyboard's sustain jack. The second port follows `midi_port_select.h`'s
picking rules; if `midi_keys` already holds that port, the guitar driver
doesn't fight it — it logs that and the Instrument Lab shows it. An "invert
pedal" setting covers footswitches with reversed polarity. The pedal does
nothing in menus. *Builder-check call.*

**Pause:** Start from any other controller or the PC keyboard. We believe RB3
lets any player pause; the harness checks that first. The pedal-hold pause
from the earlier conversation is **dropped**: RB3 deploys overdrive on the
press, so a hold to pause would always spend the player's overdrive. If the
harness shows another player can't pause, stop and ask before choosing a
replacement. *Builder-check call.*

### Settings

New group "Band3/Controllers/MIDI guitar (experimental)", following the
`midi_keys` cvars in `src/settings.h`: on/off (default off), device, the six
string channels, the six open notes, the overdrive CC, the overdrive device,
invert pedal; plus a
`midi_guitar_test_device` beside `midi_keys_test_device`. Add them to the
launcher's settings and to `docs/settings-reference.md` the way midi_keys'
are, and a section in `docs/instruments.md` that says plainly: experimental,
untested with a real guitar, mono mode required, mutes unsupported, what to
send us.

### Instrument Lab

A MIDI guitar panel like the MIDI keyboard's: the port, the mode, per string
the current fret and velocity, and the last dozen Events (raw bytes + meaning:
"A string fret 5", "Up", "below open string", "overdrive on", "all notes on
one channel — set your pickup to mono mode"…). This is what a tester
screenshots.

## Verification

1. **Unit tests** for the translator, including simulated hex-pickup
   behaviour: ghost notes on the attack, octave jumps, rapid re-strums on one
   string, late note-offs, a flood of pitch bend during a held note (fret must
   not move), notes on one channel only, the strum-vs-pluck window in menus,
   meaning fixed at note-on across a mode change.
2. **Harness command** to inject MIDI guitar messages, like `midi`.
3. **"MIDI guitarist" end-to-end test:** play a song's Pro Guitar part into
   band3 as per-string MIDI and check RB3 scores it. Successful means notes
   score in game, not a full combo. The note data can come from the song's
   MIDI file — RB3's PART REAL_GUITAR track encodes string by pitch within the
   difficulty's range and fret as velocity − 100 — or from a short hand-written
   phrase for a known song (Antibodies has a Pro Guitar part and was used for
   the existing Pro Guitar harness test). Optional jitter mode reusing the unit
   tests' glitch types.
4. **Menus by guitar:** a harness script that gets from the main menu to a
   Pro Guitar song using only injected open-string notes, and deploys overdrive
   with the CC (tools/overdrive_check.py exists for checking deployment).
   First, check that another player's Start pauses a song the MIDI guitar is
   playing in; the pause decision rests on it.
5. Existing unit tests and the MIDI keys game test still pass.

## As built (2026-10-29)

- Strums: RB3's `UsbMidiGuitar::Poll` (read from the recompiled code) sends a
  swing only when a string's velocity byte changes to a value above a
  minimum, so a re-strum at the velocity the game last read is reported one
  off it. Checked in game: note-ons with no note-off keep scoring.
- Overdrive presses Back in a song. Not seen deploying in game: energy takes
  autoplay, which ignores Back, or notes in time, which the harness can't send.
- The five colour bits stay off: `Poll` turns them into fret-button messages,
  and the real rule wasn't found.
- Settings: one `midi_guitar_channels` and one `midi_guitar_tuning` list of six
  each, rather than twelve settings.
- In game (tests/game/midi_guitar.b3t): join by strum, the menus by open
  strings, Easy Pro Guitar scoring on Antibodies, a wrong fret not scoring (by
  hand), re-strums, pause from player 1.

## Left to the builder

- **How overdrive gets to the game.** `ProGuitarInputs` has no overdrive or
  tilt field today. Find how a Squier/Mustang deploys it (we expect Back on
  360 instruments; PlasticBand's Pro Guitar docs and rb3-xenon's
  `UsbMidiGuitar::Poll` / `ProGuitarData` are the references) and make the CC
  do the same, adding a field if the report has one.
- **The five 5-fret colour bits** (`ProGuitarInputs::colors`, used when a Pro
  Guitar plays a 5-lane part). Find the real guitar's rule from the same
  references and compute them from the frets; if it can't be found, leave them
  off and note it — 5-lane play on this guitar is a nice-to-have.
- How the end-to-end test keeps its notes in time with the song.
- Names, file split within the shape above, log wording.
