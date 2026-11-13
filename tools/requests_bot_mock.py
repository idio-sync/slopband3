"""requests_bot_mock: a stand-in Discord song request bot (band3-bot), for testing band3.

band3-bot takes song requests on a Discord server and hands them to every paired band3,
which downloads each from RhythmVerse and reports how it went (docs/integrations.md,
"Song requests (Discord)"). This speaks band3's side of the same protocol (version 1)
without Discord: the discovery answer on UDP 21072, pairing, the request list, and taking
the statuses, the song list and album art band3 sends. Requests come from the command
line or a JSON file:

  python tools/requests_bot_mock.py --request 595481a7cbc158.68319817:"Never Gonna Stop":"Rob Zombie"
  python tools/requests_bot_mock.py --requests requests.json --record out/requests_record.json
  python tools/requests_bot_mock.py --auto-pair 2 --want-art 3

requests.json is a list of {"file_id", "title", "artist", "requested_by"}.

Pairing: band3 asks for a code, and the mock prints it. Type `pair <code>` here (as
someone types /pair in Discord), or start with --auto-pair SECONDS to accept every code
that long after it's handed out. Other commands typed here: `request <file_id> <title> -
<artist>` adds a request, `unpair` forgets every game (its next call gets a 401),
`status` prints what was recorded, `quit`.

It listens on 127.0.0.1 by default (HTTP --port 8080, UDP --discovery-port 21072 on
0.0.0.0, so a band3 on this PC finds it); --address 0.0.0.0 lets other PCs in. Its
discovery answer advertises --advertise-url, or http://<address the answer leaves
from>:<port>. With --record it keeps a JSON file of what each game sent: statuses in
order, the library, the art's shortnames and sizes (--art-dir keeps the JPEGs).

The protocol's parts (Bot, discovery_reply) are kept apart from the servers for
tools/test_requests_bot_mock.py.

Standard library only.
"""

import argparse
import datetime
import gzip
import hashlib
import http.server
import json
import os
import re
import secrets
import socket
import sys
import threading
import time
import urllib.parse

HTTP_PORT = 8080
DISCOVERY_PORT = 21072
PROTOCOL = 1
CODE_LIFETIME = 300
MAX_TRIES = 5
MAX_WAITING_CODES = 3
PAGE = 50
MAX_ART = 20
STATES = ("queued", "downloading", "done", "in_library", "have", "failed", "not_hosted", "no_folder")
SHORTNAME = re.compile(r"[A-Za-z0-9_-]{1,64}")
FILE_ID = re.compile(r"[A-Za-z0-9.]{1,64}")


def log(text):
    print(f"{datetime.datetime.now():%H:%M:%S} {text}", flush=True)


def discovery_reply(packet, bot_id, name, url):
    """The answer to a band3 discovery packet (bytes), or None for anything else."""
    try:
        message = json.loads(packet.decode("utf-8"))
    except (UnicodeDecodeError, ValueError):
        return None
    if not isinstance(message, dict) or message.get("band3") != 1 or message.get("want") != "requests":
        return None
    return json.dumps({"band3_bot": 1, "protocol": PROTOCOL, "bot_id": bot_id, "name": name,
                       "url": url}).encode("utf-8")


class Game:
    def __init__(self, game_id, name):
        self.game_id = game_id
        self.name = name
        self.token_hash = None
        self.cursor = 0
        self.library_hash = None
        self.library = None
        self.polls = 0
        self.last_poll = 0.0
        self.statuses = []  # (request id, body) in the order they came
        self.art = {}       # shortname: bytes
        self.art_asked = set()


class Bot:
    """The bot's state and its API, without HTTP: each call answers (status, body dict or
    None). Thread-safe."""

    def __init__(self, bot_id=None, name="Mock bot", auto_pair=None, want_art=0, clock=time.monotonic,
                 on_code=None):
        self.bot_id = bot_id or "mock-" + secrets.token_hex(4)
        self.name = name
        self.auto_pair = auto_pair  # seconds after a code is handed out, or None
        self.want_art = want_art    # shortnames to ask each game for, at most
        self.clock = clock
        self.on_code = on_code
        self.lock = threading.Lock()
        self.games = {}     # game_id: Game
        self.codes = {}     # pair_id: {"game_id", "name", "code", "made", "tries", "accepted"}
        self.requests = []  # {"id", "file_id", "title", "artist", "requested_by", "requested_at"}

    # ---- the Discord side

    def add_request(self, file_id, title="", artist="", requested_by="someone"):
        with self.lock:
            request = {"id": len(self.requests) + 1, "file_id": file_id, "title": title, "artist": artist,
                       "requested_by": requested_by, "requested_at": int(time.time())}
            self.requests.append(request)
            return request

    def pair(self, code):
        """/pair <code>: True when a waiting code matched. A wrong code counts as a try
        against every code waiting."""
        with self.lock:
            self._expire()
            for entry in self.codes.values():
                if entry["code"] == code and not entry["accepted"]:
                    entry["accepted"] = True
                    return True
            for entry in self.codes.values():
                entry["tries"] += 1
            return False

    def unpair_all(self):
        with self.lock:
            for game in self.games.values():
                game.token_hash = None

    def record(self):
        """What each game sent, as --record writes it."""
        with self.lock:
            return {"bot_id": self.bot_id, "requests": list(self.requests), "games": {
                g.game_id: {"name": g.name, "paired": g.token_hash is not None, "cursor": g.cursor,
                            "polls": g.polls,
                            "statuses": [{"id": i, **body} for i, body in g.statuses],
                            "library_hash": g.library_hash,
                            "library": g.library,
                            "art": {name: len(data) for name, data in g.art.items()}}
                for g in self.games.values()}}

    # ---- band3's calls

    def _expire(self):
        now = self.clock()
        for pair_id in [p for p, e in self.codes.items()
                        if now - e["made"] > CODE_LIFETIME or e["tries"] >= MAX_TRIES]:
            del self.codes[pair_id]

    def pair_start(self, body):
        game_id, name = str(body.get("game_id") or ""), str(body.get("name") or "")
        if not game_id:
            return 400, {"error": "game_id is missing"}
        with self.lock:
            self._expire()
            if sum(1 for e in self.codes.values() if e["game_id"] == game_id and not e["accepted"]) >= MAX_WAITING_CODES:
                return 429, {"error": "too many codes waiting"}
            taken = {e["code"] for e in self.codes.values()}
            code = next(c for c in (f"{secrets.randbelow(10000):04d}" for _ in range(100)) if c not in taken)
            pair_id = secrets.token_hex(8)
            self.codes[pair_id] = {"game_id": game_id, "name": name or "band3", "code": code,
                                   "made": self.clock(), "tries": 0, "accepted": False}
        if self.on_code:
            self.on_code(code, name)
        return 200, {"pair_id": pair_id, "code": code, "expires_in": CODE_LIFETIME}

    def pair_finish(self, body):
        pair_id = str(body.get("pair_id") or "")
        with self.lock:
            self._expire()
            entry = self.codes.get(pair_id)
            if entry is None:
                return 410, {"state": "expired"}
            if not entry["accepted"] and self.auto_pair is not None and self.clock() - entry["made"] >= self.auto_pair:
                entry["accepted"] = True
            if not entry["accepted"]:
                return 202, {"state": "waiting"}
            del self.codes[pair_id]
            game = self.games.get(entry["game_id"])
            if game is None:
                # a game paired again keeps its cursor
                game = self.games[entry["game_id"]] = Game(entry["game_id"], entry["name"])
            game.name = entry["name"]
            token = secrets.token_hex(32)
            game.token_hash = hashlib.sha256(token.encode()).hexdigest()
        log(f"paired {game.name} ({game.game_id})")
        return 200, {"state": "paired", "token": token, "bot_id": self.bot_id, "name": self.name}

    def game_for(self, authorization):
        """The game a request's Authorization header is from, or None (a 401)."""
        if not authorization or not authorization.startswith("Bearer "):
            return None
        digest = hashlib.sha256(authorization[len("Bearer "):].strip().encode()).hexdigest()
        with self.lock:
            for game in self.games.values():
                if game.token_hash == digest:
                    return game
        return None

    def poll(self, game, since, library_hash):
        with self.lock:
            game.polls += 1
            game.last_poll = self.clock()
            listed = [r for r in self.requests if r["id"] > since][:PAGE]
            game.cursor = max(game.cursor, since)
            cursor = listed[-1]["id"] if listed else max(since, 0)
            want_art = []
            if game.library and self.want_art:
                for song in game.library:
                    name = song.get("shortname", "")
                    if len(want_art) + len(game.art_asked) >= self.want_art:
                        break
                    if name not in game.art and name not in game.art_asked:
                        want_art.append(name)
                game.art_asked.update(want_art)
            return 200, {"cursor": cursor, "requests": listed,
                         "want_library": not library_hash or library_hash != game.library_hash,
                         "want_art": want_art[:MAX_ART]}

    def status(self, game, request_id, body):
        state = body.get("state")
        if state not in STATES:
            return 400, {"error": f"not a state: {state!r}"}
        with self.lock:
            if not any(r["id"] == request_id for r in self.requests):
                return 404, {"error": "no such request"}
            game.statuses.append((request_id, {"state": state, "received": body.get("received", 0),
                                               "total": body.get("total", 0), "error": body.get("error", "")}))
        detail = f" {body.get('received', 0)}/{body.get('total', 0)}" if state == "downloading" else ""
        error = f": {body.get('error')}" if body.get("error") else ""
        log(f"{game.name}: request {request_id} {state}{detail}{error}")
        return 204, None

    def put_library(self, game, body):
        songs = body.get("songs")
        if not isinstance(songs, list) or not isinstance(body.get("hash"), str):
            return 400, {"error": "hash and songs needed"}
        with self.lock:
            game.library = songs
            game.library_hash = body["hash"]
        log(f"{game.name}: library of {len(songs)} songs ({body['hash'][:8]})")
        return 204, None

    def put_art(self, game, shortname, data):
        if not SHORTNAME.fullmatch(shortname):
            return 400, {"error": "not a shortname"}
        if not data.startswith(b"\xff\xd8"):
            return 400, {"error": "not a JPEG"}
        with self.lock:
            game.art.setdefault(shortname, data)
        log(f"{game.name}: album art for {shortname} ({len(data)} bytes)")
        return 204, None


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "requests_bot_mock"
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        if self.server.verbose:
            log(f"{self.address_string()} {format % args}")

    def _answer(self, status, body=None):
        data = b"" if body is None else json.dumps(body).encode("utf-8")
        self.send_response(status)
        if body is not None:
            self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)
        self.server.changed()

    def _body(self):
        data = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        if self.headers.get("Content-Encoding", "").lower() == "gzip":
            data = gzip.decompress(data)
        return data

    def _json(self):
        try:
            value = json.loads(self._body().decode("utf-8") or "{}")
        except (UnicodeDecodeError, ValueError, OSError):
            return None
        return value if isinstance(value, dict) else None

    def _game(self):
        game = self.server.bot.game_for(self.headers.get("Authorization", ""))
        if game is None:
            self._body()
            self._answer(401, {"error": "unknown token"})
        return game

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        if url.path == "/healthz":
            return self._answer(200, {"ok": True})
        if url.path != "/api/v1/requests":
            return self._answer(404, {"error": "not found"})
        game = self._game()
        if game is None:
            return
        query = urllib.parse.parse_qs(url.query)
        try:
            since = int((query.get("since") or ["0"])[0])
        except ValueError:
            return self._answer(400, {"error": "since isn't a number"})
        self._answer(*self.server.bot.poll(game, since, self.headers.get("X-Library-Hash", "")))

    def do_POST(self):
        bot = self.server.bot
        if self.path in ("/api/v1/pair/start", "/api/v1/pair/finish"):
            body = self._json()
            if body is None:
                return self._answer(400, {"error": "not JSON"})
            return self._answer(*(bot.pair_start(body) if self.path.endswith("start") else bot.pair_finish(body)))
        match = re.fullmatch(r"/api/v1/requests/(\d+)/status", self.path)
        if not match:
            self._body()
            return self._answer(404, {"error": "not found"})
        game = self._game()
        if game is None:
            return
        body = self._json()
        if body is None:
            return self._answer(400, {"error": "not JSON"})
        self._answer(*bot.status(game, int(match.group(1)), body))

    def do_PUT(self):
        bot = self.server.bot
        art = re.fullmatch(r"/api/v1/art/([^/]+)", self.path)
        if self.path != "/api/v1/library" and not art:
            self._body()
            return self._answer(404, {"error": "not found"})
        game = self._game()
        if game is None:
            return
        if art:
            shortname = urllib.parse.unquote(art.group(1))
            data = self._body()
            status, body = bot.put_art(game, shortname, data)
            if status == 204 and self.server.art_dir:
                os.makedirs(self.server.art_dir, exist_ok=True)
                with open(os.path.join(self.server.art_dir, shortname + ".jpg"), "wb") as f:
                    f.write(data)
            return self._answer(status, body)
        body = self._json()
        if body is None:
            return self._answer(400, {"error": "not JSON"})
        self._answer(*bot.put_library(game, body))


class HttpServer(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, address, bot, record=None, art_dir=None, verbose=False):
        super().__init__(address, Handler)
        self.bot = bot
        self.record_path = record
        self.art_dir = art_dir
        self.verbose = verbose
        self.record_lock = threading.Lock()

    def changed(self):
        """--record's file written again, one request at a time; on Windows a reader
        holding it open makes the replace fail, and the next change writes it."""
        if not self.record_path:
            return
        with self.record_lock:
            os.makedirs(os.path.dirname(os.path.abspath(self.record_path)), exist_ok=True)
            temp = self.record_path + ".tmp"
            with open(temp, "w", encoding="utf-8") as f:
                json.dump(self.bot.record(), f, indent=1)
            try:
                os.replace(temp, self.record_path)
            except PermissionError:
                pass


def answer_url(advertise, peer, port):
    """The URL the discovery answer gives: --advertise-url, or this PC's address toward
    the game that asked."""
    if advertise:
        return advertise
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        probe.connect(peer)
        address = probe.getsockname()[0]
    except OSError:
        address = "127.0.0.1"
    finally:
        probe.close()
    return f"http://{address}:{port}"


def serve_discovery(sock, bot, port, advertise, stop):
    sock.settimeout(0.5)
    while not stop.is_set():
        try:
            packet, peer = sock.recvfrom(2048)
        except socket.timeout:
            continue
        except OSError:
            if stop.is_set():
                return
            continue
        reply = discovery_reply(packet, bot.bot_id, bot.name, answer_url(advertise, peer, port))
        if reply:
            sock.sendto(reply, peer)


def parse_request_arg(text):
    """file_id[:title[:artist]]"""
    parts = text.split(":", 2)
    file_id = parts[0]
    if not FILE_ID.fullmatch(file_id):
        raise argparse.ArgumentTypeError(f"not a RhythmVerse file ID: {file_id!r}")
    return {"file_id": file_id, "title": parts[1] if len(parts) > 1 else "",
            "artist": parts[2] if len(parts) > 2 else ""}


def console(bot, server, stop):
    for line in sys.stdin:
        words = line.split()
        if not words:
            continue
        command = words[0].lower()
        if command == "pair" and len(words) == 2:
            print("paired" if bot.pair(words[1]) else "no code like that waiting", flush=True)
        elif command == "request" and len(words) >= 2:
            title, _, artist = " ".join(words[2:]).partition(" - ")
            print(json.dumps(bot.add_request(words[1], title.strip(), artist.strip())), flush=True)
        elif command == "unpair":
            bot.unpair_all()
            print("every game unpaired", flush=True)
        elif command == "status":
            print(json.dumps(bot.record(), indent=1), flush=True)
        elif command in ("quit", "exit"):
            stop.set()
            return
        else:
            print("pair <code> | request <file_id> <title> - <artist> | unpair | status | quit", flush=True)
        server.changed()
    # no console (stdin closed): it runs until Ctrl+C


def main(argv=None):
    parser = argparse.ArgumentParser(description="A stand-in band3-bot for testing band3's song requests.")
    parser.add_argument("--address", default="127.0.0.1", help="HTTP address (0.0.0.0 for other PCs)")
    parser.add_argument("--port", type=int, default=HTTP_PORT)
    parser.add_argument("--discovery-port", type=int, default=DISCOVERY_PORT)
    parser.add_argument("--advertise-url", help="the URL the discovery answer gives")
    parser.add_argument("--bot-id")
    parser.add_argument("--name", default="Mock bot")
    parser.add_argument("--auto-pair", type=float, metavar="SECONDS",
                        help="accept every pairing code this long after it's handed out")
    parser.add_argument("--request", action="append", default=[], type=parse_request_arg,
                        metavar="FILE_ID[:TITLE[:ARTIST]]")
    parser.add_argument("--requests", metavar="FILE", help="a JSON list of requests")
    parser.add_argument("--want-art", type=int, default=0, metavar="N",
                        help="ask each game for the album art of its first N songs")
    parser.add_argument("--record", metavar="FILE", help="keep what the games sent in this JSON file")
    parser.add_argument("--art-dir", help="keep the album art games send here")
    parser.add_argument("--verbose", action="store_true", help="log every HTTP request")
    args = parser.parse_args(argv)

    def on_code(code, name):
        how = f"accepted in {args.auto_pair:g} s" if args.auto_pair is not None else "type `pair " + code + "`"
        log(f"pairing code {code} for {name or 'a game'} ({how})")

    bot = Bot(args.bot_id, args.name, args.auto_pair, args.want_art, on_code=on_code)
    requests = list(args.request)
    if args.requests:
        with open(args.requests, encoding="utf-8") as f:
            requests += json.load(f)
    for r in requests:
        bot.add_request(r["file_id"], r.get("title", ""), r.get("artist", ""), r.get("requested_by", "someone"))

    server = HttpServer((args.address, args.port), bot, args.record, args.art_dir, args.verbose)
    port = server.server_address[1]
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    udp.bind(("0.0.0.0", args.discovery_port))
    stop = threading.Event()
    threading.Thread(target=serve_discovery, args=(udp, bot, port, args.advertise_url, stop),
                     daemon=True).start()
    threading.Thread(target=server.serve_forever, daemon=True).start()
    threading.Thread(target=console, args=(bot, server, stop), daemon=True).start()
    server.changed()
    log(f"{bot.name} ({bot.bot_id}) on http://{args.address}:{port}, discovery on UDP "
        f"{args.discovery_port}, {len(bot.requests)} requests")
    try:
        while not stop.is_set():
            stop.wait(0.5)
    except KeyboardInterrupt:
        pass
    stop.set()
    server.shutdown()
    udp.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
