# Discord song requests: design

Date: 2026-11-13. Status: draft, for review.

## Goal

Let people on a Discord server request custom songs from RhythmVerse, and browse the songs
the band already has, while the game is off. Every paired band3 downloads every request the
next time it's online.

| | What a user gets |
|---|---|
| A | `/request <text>` in Discord: pick a RhythmVerse song; it's downloaded by each paired game |
| B | A message that follows the request: queued, downloading, in the library, per game |
| C | `/browse`: a link to a web page listing every paired game's library, with search and filters, where songs can be requested too |
| D | band3 finds the bot on the LAN by itself; pairing once takes a code typed in Discord |

Out of scope: picking what to play next (`/jump`), requests for official DLC or songs band3
can't download, deleting songs, more than one Discord server per bot.

## Pieces and where they live

| Piece | Repo | Language |
|---|---|---|
| Bot: Discord commands, request queue, browse page, band3 API | new public repo, `idio-sync/band3-bot` | Python 3.12: discord.py, FastAPI, SQLite |
| Docker image and Unraid template | `band3-bot`; image built by GitHub Actions, pulled from `ghcr.io/idio-sync/band3-bot` | |
| Library page, shared by both | band3, moved out of `src/Net/http_page.h` into `web/library.html` | HTML/JS |
| band3 client: discovery, pairing, polling, library upload | band3, `src/Net/song_requests.*` | C++ |
| Protocol | band3's `docs/integrations.md` (user side) and the bot repo's `PROTOCOL.md` | |
| Mock bot for band3's tests | band3, `tools/requests_bot_mock.py` | Python |

Python because `tools/rv_import.py` already talks to RhythmVerse's API (search, paging,
the two-second spacing); its client moves into the bot.

## Containers and networks (Unraid)

```
Discord ◄──gateway──► bot container ─── /config (SQLite, settings, album art)
                         │  :8080 HTTP
   reverse proxy ──► /browse, page endpoints      (exposed: browse page, signed-link cookie)
   LAN / proxy  ───► /api/v1/*                    (band3 games, token auth)
   LAN UDP 21072 ◄── band3 discovery broadcast    (needs Host or br0 networking)
```

`/config` is the template's mapped volume (`/mnt/user/appdata/band3-bot` by default):
`band3-bot.db`, `art/` and nothing else, so a container update or rebuild keeps all of it.

- The Unraid template defaults to **br0** with its own IP: Docker's default bridge doesn't
  pass LAN broadcasts into a container. Host networking also works.
- Template variables: `DISCORD_TOKEN`, `DISCORD_GUILD_ID`, `PUBLIC_URL` (the proxied
  address, for `/browse` links), `BOT_NAME` (what band3 shows), `REQUESTER_ROLE` and
  `APPROVER_ROLE` (optional), `PER_USER_LIMIT` (per day, default 5).
- The reverse proxy should forward `/browse` and `/static` only. `/api/v1` needs a token
  either way, so forwarding it too is what lets a game away from home (a Deck at a friend's)
  reach the bot through `requests_server`.

## Discord side

| Command | Does |
|---|---|
| `/request <text>` | searches RhythmVerse (downloadable only), shows up to 5 matches with art, parts and tiers, and whether a paired game has it; a dropdown picks one |
| `/browse` | replies, to that user only, with a link to the browse page signed for them (valid 24 h) |
| `/queue` | requests not yet downloaded by every paired game |
| `/cancel <request>` | the requester or an approver removes a request no game has started |
| `/pair <code>` | pairs the game showing that code (approver role, or the server owner) |
| `/games` | paired games, when each was last online, and `/unpair` for one |

The request's message is edited as games report:

```
🎸 Never Gonna Give You Up — Rick Astley   (requested by @someone)
   Desktop  ✅ in library
   Deck     ⏳ waiting for the game
   Laptop   ⬇️ 42%
```

With `APPROVER_ROLE` set, a request waits for an approver's ✅ button before games see it.

## Browse page

band3's own library page, served by the bot at `PUBLIC_URL/browse`. The signed link from
`/browse` sets a cookie, so no Discord OAuth: who requests from the page is the user the
link was made for.

### One page, two hosts

The page already shows its tabs by what answers: RhythmVerse when `/rv/downloads` does,
History when `/history/summary` does. So the bot serves the same file and answers only the
endpoints it should:

| Endpoint | band3 | bot |
|---|---|---|
| `/list_songs`, `/song_details`, `/song_<id>`, `/album_art` | the game's library | every paired game's library, merged |
| `/rv/search` | RhythmVerse, with `downloaded`/`in_library` | the same, `downloaded` meaning any paired game has it |
| `POST /rv/download` | downloads | makes a request from the signed-in user |
| `/rv/downloads` | this session's downloads | the requests, with a state across games |
| `/status` | what the game is doing | `{"host": "band3-bot", "games": [...]}` |
| `/history/*`, `/jump`, `/library/*`, `/rv/updates`, `/karaoke`, `/live/events` | yes | not answered (404) |

`/status`'s `host` is the page's one switch. When it's `band3-bot` the page hides what the
bot doesn't do (the Karaoke link, **Select**, Duplicates, Updates), calls **Download**
**Request**, and shows two things only the bot has: a **Games** column (which paired games
have the song) and the requester on each request. History hides by itself, as it does with
`score_history` off.

To share it, the page moves from `src/Net/http_page.h` into `web/library.html` in band3.
CMake turns it back into the header at build time, so band3 still serves it from memory.
The bot's Docker build fetches that file from a band3 tag (`BAND3_REF`, a build argument),
so the page's fixes reach the bot when the tag is bumped, and the bot never edits its copy.

### Album art

Kept in the mapped volume, `/config/art/`, so it survives container updates and serves
both the page and Discord:

- `art/game/<shortname>.jpg`: uploaded by games when the bot asks (below). One copy per
  shortname, whichever game sent it first.
- `art/rv/<file_id>.jpg`: RhythmVerse's art for a song, fetched once when it's first shown
  in a search or requested.
- `/album_art` serves from these. A `/request` embed attaches the file itself, so Discord
  shows the art without the bot's URL being public.
- A bot setting (`SHARE_ALBUM_ART`, default on) stops asking games for art; their songs
  then show the page's placeholder.

## band3 side

### Discovery and pairing

1. At launch, and every 5 minutes while unpaired, band3 broadcasts on UDP 21072:
   `{"band3": 1, "want": "requests"}`. Bots answer by unicast:
   `{"bot_id", "name", "url", "protocol": 1}`.
2. Settings > Online lists each bot found. **Pair** asks the bot for a code
   (`POST /api/v1/pair/start` with the game's name, `username` by default); the bot keeps
   it 5 minutes and allows 5 tries. Settings shows the code; someone types `/pair 4821`.
3. band3 polls `POST /api/v1/pair/finish` until paired; it gets a token and saves
   `requests_bot_id`, `requests_server` and `requests_token` in band3.toml.
4. Once paired, band3 uses only that bot: a broadcast reply from another `bot_id` is shown
   in Settings but ignored. If the saved URL stops answering, a reply from the same
   `bot_id` with a new URL replaces it (the container got a new IP).

`requests_server` can also be typed in by hand, for a bot that broadcasts can't reach.

### Settings

| Setting | Default | |
|---|---|---|
| `requests_enabled` | `true` | look for request bots on the LAN, and talk to the paired one |
| `requests_server` | empty | the bot's URL; set by pairing, or by hand |
| `requests_token` | empty | set by pairing; never shown or logged |
| `requests_bot_id` | empty | set by pairing |
| `requests_share_library` | `true` | upload the song list (and album art when asked) for the browse page |

`requests_enabled` without a pairing only sends the broadcast; nothing is downloaded until
someone pairs, so it can be on by default.

### Polling

All from band3, outbound, on its own thread, as the RhythmVerse update check is.

| When | Call |
|---|---|
| launch, then every 60 s | `GET /api/v1/requests?since=<cursor>` returns requests (`id`, `file_id`, RhythmVerse song info) and a new cursor |
| each new request | queue it with `rhythmverse::QueueDownload`; already in the content folders → report `have` |
| each state change | `POST /api/v1/requests/<id>/status` `{state, received, total, error}` (`queued`, `downloading`, `done`, `in_library`, `have`, `failed`, `not_hosted`) |
| library changed (song count or package listing), at most every 5 min | `PUT /api/v1/library`: gzipped JSON of `/list_songs` + `/song_details` per song, with its hash; skipped when the hash is unchanged |
| a poll answer has `want_art: [shortname...]` (up to 20) | `PUT /api/v1/art/<shortname>`: the JPEG `/album_art` would serve |

The cursor is per game, so a game paired later gets every earlier request on its first
poll: every paired game downloads every request, including those from before it paired.

The game needs one change outside this module: `QueueDownload` must take a `file_id` no
search has found this session (`kUnknown` today). It asks RhythmVerse for that one song
and then goes on as now. The bot sends the song's info with the request, but band3 checks
it with RhythmVerse rather than trusting it.

## Build and release (band3-bot)

GitHub Actions in `band3-bot`:

| Workflow | On | Does |
|---|---|---|
| `test.yml` | every push and PR | ruff, pytest |
| `docker.yml` | push to `main`, tags `v*` | `docker buildx` for `linux/amd64` and `linux/arm64`, pushed to `ghcr.io/idio-sync/band3-bot` as `latest` and `sha-<short>` (main), `<version>` and `<major>.<minor>` (tags) |

- Uses the workflow's own `GITHUB_TOKEN` (`packages: write`), no stored secret. The package
  is set public once, so Unraid pulls it without logging in.
- The Dockerfile is multi-stage: fetch `web/library.html` from band3 at `BAND3_REF`, then a
  `python:3.12-slim` image with the app, running as an unprivileged user, `/config` a
  volume, a `HEALTHCHECK` on `/healthz`.
- `unraid/band3-bot.xml` in the repo is the template (Repository
  `ghcr.io/idio-sync/band3-bot:latest`, br0, `/config` mapping, the variables above), added
  to Unraid by its raw URL. Listing it in Community Applications can come later.

## Trust and limits

- A bot can only make band3 download songs RhythmVerse lists, from the hosts band3 already
  downloads from, into the RhythmVerse folder. It can't run scripts or touch other files.
- Tokens are random 32 bytes per game, stored hashed by the bot; `/unpair` revokes one.
- Pairing codes expire after 5 minutes or 5 wrong tries.
- Requests per user per day are capped (`PER_USER_LIMIT`); approvers aren't.
- Browse links are HMAC-signed with the user's Discord ID and an expiry.
- RhythmVerse's API is undocumented; the bot spaces its requests 2 s apart and caches
  searches for 10 minutes, so many users on Discord don't multiply the load.

## Testing

- band3: `tools/requests_bot_mock.py` answers discovery, pairing and polling, with a
  scripted request list; a harness run checks that a request downloads, reports each
  state, and that a second launch doesn't download it again.
- Bot: pytest on the API (pairing, cursors, per-game status, limits) with a fake band3
  client; the Discord layer tested by hand on a test server.
- End to end on Unraid with two games (desktop and the Deck) before calling it done.

## Open questions

1. Whether games paired later should get *every* earlier request, or only those from the
   last N days. Every one is the default here.

## Decisions

- 2026-11-13: every paired game downloads every request.
- 2026-11-13: repo `idio-sync/band3-bot`, public; image built by GitHub Actions on GHCR.
- 2026-11-13: the browse page is band3's library page, without karaoke, history and the
  rest that needs a game; album art kept in the mapped volume for the page and Discord.

## Protocol v1

The contract between band3 and band3-bot. JSON bodies, UTF-8. Every `/api/v1` call but
the two pairing ones carries `Authorization: Bearer <token>`; a 401 means the bot no longer
knows the game (unpaired), and band3 clears `requests_token` and says so in Settings.

### Discovery (UDP 21072)

band3 sends to each of its broadcast addresses (`broadcast_addresses.h`) and
255.255.255.255:

```json
{"band3": 1, "want": "requests", "game_id": "<requests_game_id>"}
```

The bot answers to the sender's address and port:

```json
{"band3_bot": 1, "protocol": 1, "bot_id": "<uuid>", "name": "<BOT_NAME>", "url": "http://192.168.1.20:8080"}
```

`url` is the bot's `ADVERTISE_URL` setting, or else `http://<the address the reply leaves
from>:<PORT>`. `requests_game_id` is a random UUID band3 makes once and keeps in band3.toml.

### Pairing

| Call | Body | Answers |
|---|---|---|
| `POST /api/v1/pair/start` | `{"game_id", "name"}` | 200 `{"pair_id", "code", "expires_in": 300}`; 429 when the game already has 3 codes waiting |
| `POST /api/v1/pair/finish` | `{"pair_id"}` | 202 `{"state": "waiting"}`; 200 `{"state": "paired", "token", "bot_id", "name"}`; 410 `{"state": "expired"}` (5 minutes, or 5 wrong `/pair` tries) |

`code` is 4 digits. band3 polls `finish` every 2 s while Settings shows the code. Pairing a
`game_id` the bot already has replaces its token (a reinstall) and keeps its cursor.

### Requests

`GET /api/v1/requests?since=<n>` with header `X-Library-Hash: <hash or empty>` answers:

```json
{
  "cursor": 42,
  "requests": [
    {"id": 41, "file_id": "abc123", "title": "...", "artist": "...",
     "requested_by": "someone", "requested_at": 1763049600}
  ],
  "want_library": true,
  "want_art": ["shortname1", "shortname2"]
}
```

- `since` is the highest request `id` band3 has handled (0 at first, so a new game gets
  every request). band3 keeps it in `band3_requests.json` in the user data root, saved after
  each request is queued (or found already there).
- Only approved, uncancelled requests are listed, in `id` order, at most 50 a call; band3
  asks again at once while it got 50.
- `want_library`: the bot has no library from this game with that hash.
- `want_art`: up to 20 shortnames from this game's library the bot has no art for; empty
  with `SHARE_ALBUM_ART` off.

`POST /api/v1/requests/<id>/status`, body `{"state", "received", "total", "error"}`, 204.
`state` is one of `queued`, `downloading`, `done`, `in_library`, `have`, `failed`,
`not_hosted`, `no_folder`. band3 sends `downloading` at most every 2 s per request.

### Library and art

`PUT /api/v1/library`, 204. Body (gzip with `Content-Encoding: gzip` when band3 has zlib
to hand natively, else plain):

```json
{"hash": "<sha1 of the song list>", "songs": [
  {"shortname", "song_id", "title", "artist", "album", "origin", "genre", "year",
   "length_ms", "vocal_parts", "tiers": {"guitar": 3, "...": 0}}
]}
```

The fields are `/list_songs`' and `/song_details`' for each song. The upload replaces that
game's library on the bot.

`PUT /api/v1/art/<shortname>`, `Content-Type: image/jpeg`, the bytes `/album_art` serves,
204. The bot keeps the first copy it gets of each shortname.

### What the bot adds to the page's endpoints

- `/status`: `{"host": "band3-bot", "name": "<BOT_NAME>", "games": [{"name", "online"}]}`
  (`online`: polled in the last 3 minutes). band3's own `/status` has no `host`.
- `/song_details`: each song also has `games`, the names of the paired games that have it.
- `/rv/search`: each song's `downloaded` is true when any paired game has it.
- `/rv/downloads`: `folder` is empty; each entry has its usual fields from a merged state
  (`done` once every paired game is `done`, `in_library` or `have`), plus `requested_by` and
  `games`: `[{"name", "state", "received", "total"}]`.
- `POST /rv/download` `{"file_id"}` makes a request for the signed-in user: 401 without the
  browse cookie, 429 past `PER_USER_LIMIT`, 409 for a song band3 can't download.
