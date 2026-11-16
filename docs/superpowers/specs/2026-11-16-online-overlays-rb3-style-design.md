# Online play's overlays in Rock Band 3's style: design

Date: 2026-11-16. Status: agreed.

## Goal

The Discord join pop-ups and the Liveless Rooms panel are plain ImGui windows,
out of place beside the Esc menu, which draws Rock Band 3's pause container
(the framed box, caps Montserrat, the yellow selection bar, the help bar).
Make online play's overlays look and behave like the Esc menu: one interface.

## Decisions

| Question | Decision |
|---|---|
| Scope | The Discord pop-ups (request, going online, joining) and the Rooms panel. Instrument Lab and the SDK's All Settings page stay as they are. |
| Notices that need no answer | A banner: a slim pause-container frame at the top centre, over the game without darkening it, never taking input. |
| Rooms panel layout | A pause-container menu like the Esc menu: the code big, then a short menu. |
| Esc menu | Gains a ROOMS item while Rooms is on. |

## Approach

Build on the kit the Esc menu uses (`src/Launcher/ui`: `Box`, the pause
container's frame, the help bar, `OnScreenKeyboard`, `theme.h`), hosted by the
in-game dialog that already draws the Esc menu and Settings
(`src/Launcher/ingame_settings_dialog.*`, which holds the game's textures in
its `Skin`). One host means one thing has the controller at a time.
Restyling the ImGui windows with the theme's colours was rejected: close, never
the same.

## Pieces

### The in-game UI host

The in-game dialog also draws the Rooms menu (a screen like `PauseScreen`), the
queue of request boxes, and the banners. `src/Net/discord_join_dialog.*` and
`src/Net/liveless_rooms_panel.*` are removed; their logic stays in
`discord_join` and the Rooms code, reached through a callback struct like
`PauseHost`, so the UI holds no networking code. While a box or the Rooms menu
is up, the game gets no pad input (the SDK's input blocker, as now).

### Join request

A `Box` over the darkened game, as Quit Game's:

- title **JOIN REQUEST**
- lines: "*name* wants to join your band." and "Accepting takes your game
  online. *n* s to answer." (counting down)
- choices **ACCEPT**, **DECLINE**; B declines; help bar "A Select, B Decline"

Requests show one at a time; an expired request closes its box. It shows over
whatever band3 screen is up (Esc menu, Settings) and takes the input first.

### Banners

A slim pause-container frame at the top centre: a caps title and one line. No
darkening, no input, at most two at once. It goes when its step finishes or
after about 4 s; errors use the theme's warning colour and stay about 8 s.

- Discord host: "Going online...", then "*name* is joining"
- Discord joiner: "Joining a Discord friend's game..."
- Rooms: "Asking for *CODE*...", "Going online to join...", "Joining *name*..."
- Errors: "Finish the song first", "Turn on Play online (Settings > Online)",
  the Rooms client's errors, a refused join

### Rooms menu

Opened by F10, the overshell's Invite Friends, and the Esc menu's ROOMS. The
pause-container frame:

- top: **YOUR CODE** and the code, large; while not logged in, **CONNECTING...**,
  **RECONNECTING IN *n* S**, or the error instead
- menu: **JOIN A FRIEND**, **RECONNECT** (only when disconnected or failed),
  **CLOSE**
- under it, one small line: the server and its state, and the port warning
  when `liveless_port` isn't 9103

JOIN A FRIEND opens the on-screen keyboard in a new code mode (letters and
digits, upper case, at most 8); Done joins and a banner takes over. Opened from
the Esc menu, B goes back to it; from F10 or Invite Friends, B closes it.
Everything the old panel said that this drops (public address, attempt count)
stays in `rooms_status` and the log.

### Esc menu

A **ROOMS** item between INSTRUMENT LAB and REPORT A BUG while `liveless_rooms`
is on.

### Looks

The kit draws Rock Band 3's textured look and the Simple look
(`launcher_style`); these overlays follow the player's choice.

## Testing

- Unit tests: the banner queue (timing, at most two, errors lasting longer),
  the Rooms menu's items for each connection state, the keyboard's code mode.
- Harness, local only (fake Discord, mock Rooms server on 127.0.0.1): the
  two-game Discord join run and `liveless_rooms_play.py --offline-join` still
  pass. Their commands act on the models, not the pixels.
- Screenshots (`window shot`, Rock Band 3's look): the request, going online,
  joining, the Rooms menu, entering a code, and the Esc menu with ROOMS. They
  replace the three Discord images in `docs/images/`, and the Rooms section of
  `docs/integrations.md` gets its own.
