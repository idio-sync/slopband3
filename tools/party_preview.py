#!/usr/bin/env python3
"""The party queue's pages without the game, to work on them or try them out.

    cmake -S tests -B out/tests && cmake --build out/tests --target band3_party_sim
    python tools/party_preview.py --sim out/tests/band3_party_sim

Serves web/party.html, host.html, board.html and what they share, read again on each load, over
tools/party_sim: band3's own queue with a pretend game whose songs last a
minute. The host PIN is 1234. Phones on the network can join in.
"""

import argparse
import json
import pathlib
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

WEB = pathlib.Path(__file__).resolve().parent.parent / "web"
PAGES = {"/": "party.html", "/party": "party.html", "/host": "host.html", "/board": "board.html",
         "/party/shared.js": "party.js", "/party/style.css": "party.css"}
KINDS = {".html": "text/html", ".js": "text/javascript", ".css": "text/css"}


class Sim:
    """tools/party_sim, a line in and a line out, kept ticking."""

    def __init__(self, program, song, results, online):
        self.lock = threading.Lock()
        self.process = subprocess.Popen(
            [program, str(song), str(results), *online], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            encoding="utf-8")
        threading.Thread(target=self._tick, daemon=True).start()

    def ask(self, what):
        with self.lock:
            self.process.stdin.write(json.dumps(what) + "\n")
            self.process.stdin.flush()
            return self.process.stdout.readline()

    def _tick(self):
        while self.process.poll() is None:
            self.ask({"tick": True})
            time.sleep(0.1)


def art(shortname):
    """A plain square in a colour of the song's own, for the album art."""
    hue = sum(ord(c) * 37 for c in shortname) % 360
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><rect width="10" height="10" '
            f'fill="hsl({hue} 45% 40%)"/><circle cx="7" cy="3" r="4" fill="hsl({hue + 40} 60% 60%)"/></svg>')


def icons():
    """A stand-in for the game's instrument icons, in the places its sheet has them."""
    cells = {"B": (0, 0), "G": (1, 0), "D": (2, 0), "K": (3, 0), "V": (0, 2), "H": (2, 2)}
    drawn = "".join(f'<circle cx="{x * 64 + 32}" cy="{y * 64 + 32}" r="28" stroke="#fff" stroke-width="4"/>'
                    f'<text x="{x * 64 + 32}" y="{y * 64 + 43}" fill="#fff">{letter}</text>'
                    for letter, (x, y) in cells.items())
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" font-family="sans-serif" '
            f'font-size="32" text-anchor="middle">{drawn}</svg>')


def handler(sim, url):
    class Handler(BaseHTTPRequestHandler):
        def reply(self, status, kind, body):
            body = body.encode()
            self.send_response(status)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            path, _, query = self.path.partition("?")
            if path in PAGES:
                file = WEB / PAGES[path]
                self.reply(200, KINDS[file.suffix] + "; charset=utf-8", file.read_text(encoding="utf-8"))
            elif path == "/party/songs":
                self.reply(200, "application/json", sim.ask({"songs": True}))
            elif path == "/party/qr.svg":
                self.reply(200, "image/svg+xml", json.loads(sim.ask({"qr": url}))["svg"])
            elif path == "/album_art":
                self.reply(200, "image/svg+xml", art(query.removeprefix("shortname=")))
            elif path == "/game_asset/milo_texture":
                self.reply(200, "image/svg+xml", icons())
            else:
                self.reply(404, "text/plain", "Not Found")

        def do_POST(self):
            body = self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode("utf-8", "replace")
            if self.path != "/party/api":
                self.reply(404, "text/plain", "Not Found")
            else:
                self.reply(200, "application/json", sim.ask({"client": self.client_address[0], "body": body}))

        def log_message(self, *args):
            pass

    return Handler


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--sim", default="out/tests/band3_party_sim", help="the built band3_party_sim")
    parser.add_argument("--port", type=int, default=21071)
    parser.add_argument("--url", help="the address the QR code opens (http://localhost:<port>/)")
    parser.add_argument("--song", type=float, default=60, help="how long a song lasts, in seconds")
    parser.add_argument("--results", type=float, default=10, help="how long its results do")
    parser.add_argument("--online", help="a band3-party's address, to have the guests' page there as well: http://127.0.0.1:19536/p")
    parser.add_argument("--key", default="", help="its access key")
    args = parser.parse_args()
    url = args.url or f"http://localhost:{args.port}/"
    sim = Sim(args.sim, args.song, args.results, [args.online, args.key] if args.online else [])
    sim.ask({"qr": url})
    if args.online:
        time.sleep(3)
        print("Online:", json.loads(sim.ask({"qr": url}))["online"] or "not reached", flush=True)
    print(f"Guests: {url}   Host (PIN 1234): {url}host   TV: {url}board", flush=True)
    ThreadingHTTPServer(("0.0.0.0", args.port), handler(sim, url)).serve_forever()


if __name__ == "__main__":
    main()
