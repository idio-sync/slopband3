"""discord_join_probe: does Discord deliver join events to a game over plain IPC?

band3 sets its Discord presence over the desktop client's local IPC (src/Net/discord.cpp),
with no SDK and no OAuth. This checks whether that same connection can also carry
Join / Ask to Join: an activity with a party and a join secret, and the
ACTIVITY_JOIN / ACTIVITY_JOIN_REQUEST events. Discord's docs describe these but also
say RPC is limited to approved apps and their testers, so this settles it.

Run it on two PCs, each with the Discord desktop app open and signed in to a
different account (the web client can't deliver join events):

  python tools/discord_join_probe.py host       sets a joinable activity, prints events
  python tools/discord_join_probe.py join       prints events, e.g. ACTIVITY_JOIN's secret

Then, from the joining account, open the host account's profile (or a DM or
server member list) and press Join / Ask to Join on the activity. With Ask to
Join the host answers in Discord, or --accept answers yes from here.

Options:
  --client-id ID   Discord application to use (default: the one band3 uses now)
  --secret TEXT    the host's join secret (default: band3-probe-<random>)
  --accept         host: accept each ACTIVITY_JOIN_REQUEST (SEND_ACTIVITY_JOIN_INVITE)
  --private        host: party privacy 0 (private) instead of 1 (public)

Everything Discord sends is printed as JSON, errors included (e.g. code 4006,
"not authenticated", would mean the join events need approval or OAuth).
Standard library only. Ctrl+C clears the activity and quits.
"""

import argparse
import json
import os
import secrets
import socket
import struct
import sys
import time
import uuid

DEFAULT_CLIENT_ID = "1125571051607298190"  # src/Net/discord.cpp's kClientId

OP_HANDSHAKE, OP_FRAME, OP_CLOSE, OP_PING, OP_PONG = 0, 1, 2, 3, 4
EVENTS = ("ACTIVITY_JOIN", "ACTIVITY_JOIN_REQUEST", "ACTIVITY_SPECTATE")


class Pipe:
    """Discord's discord-ipc-N: a named pipe on Windows, a Unix socket elsewhere."""

    def __init__(self):
        self.path = None
        if os.name == "nt":
            for i in range(10):
                path = rf"\\?\pipe\discord-ipc-{i}"
                try:
                    self.f = open(path, "r+b", buffering=0)
                    self.path = path
                    return
                except OSError:
                    pass
        else:
            dirs = [os.environ.get(v) for v in ("XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP")]
            # band3 looks in the same places, Flatpak's and Snap's included
            for d in [d for d in dirs if d] + ["/tmp"]:
                for sub in ("", "app/com.discordapp.Discord/", "snap.discord/"):
                    for i in range(10):
                        path = os.path.join(d, sub, f"discord-ipc-{i}")
                        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                        try:
                            s.connect(path)
                            self.sock = s
                            self.path = path
                            return
                        except OSError:
                            s.close()
        sys.exit("no Discord IPC found: is the Discord desktop app running?")

    def write(self, data):
        if os.name == "nt":
            self.f.write(data)
        else:
            self.sock.sendall(data)

    def read(self, n):
        out = b""
        while len(out) < n:
            chunk = self.f.read(n - len(out)) if os.name == "nt" else self.sock.recv(n - len(out))
            if not chunk:
                raise EOFError("Discord closed the connection")
            out += chunk
        return out


def send(pipe, op, payload):
    body = json.dumps(payload).encode()
    pipe.write(struct.pack("<II", op, len(body)) + body)


def recv(pipe):
    op, length = struct.unpack("<II", pipe.read(8))
    return op, json.loads(pipe.read(length) or b"{}")


def command(pipe, cmd, args=None, evt=None):
    payload = {"cmd": cmd, "args": args or {}, "nonce": str(uuid.uuid4())}
    if evt:
        payload["evt"] = evt
    send(pipe, OP_FRAME, payload)


def show(tag, payload):
    print(f"[{time.strftime('%H:%M:%S')}] {tag}: {json.dumps(payload, indent=2)}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("role", choices=("host", "join"))
    parser.add_argument("--client-id", default=DEFAULT_CLIENT_ID)
    parser.add_argument("--secret", default=f"band3-probe-{secrets.token_hex(4)}")
    parser.add_argument("--accept", action="store_true")
    parser.add_argument("--private", action="store_true")
    args = parser.parse_args()

    pipe = Pipe()
    print(f"connected to {pipe.path}", flush=True)
    send(pipe, OP_HANDSHAKE, {"v": 1, "client_id": args.client_id})
    op, ready = recv(pipe)
    show("handshake reply", ready)
    if op != OP_FRAME or ready.get("evt") != "READY":
        sys.exit("handshake failed")
    user = ready.get("data", {}).get("user", {})
    print(f"signed in as {user.get('username')} ({user.get('id')})", flush=True)

    for evt in EVENTS:
        command(pipe, "SUBSCRIBE", evt=evt)

    if args.role == "host":
        activity = {
            "state": "Discord join probe",
            "details": "Testing Join for band3",
            "timestamps": {"start": int(time.time())},
            "assets": {"large_image": "guitar", "large_text": "band3"},
            "party": {"id": f"band3-probe-party-{secrets.token_hex(4)}", "size": [1, 4],
                      "privacy": 0 if args.private else 1},
            "secrets": {"join": args.secret},
            "instance": True,
        }
        command(pipe, "SET_ACTIVITY", {"pid": os.getpid(), "activity": activity})
        print(f"join secret: {args.secret}", flush=True)
    print("waiting for Discord's events (Ctrl+C to quit)...", flush=True)

    try:
        while True:
            op, payload = recv(pipe)
            if op == OP_PING:
                send(pipe, OP_PONG, payload)
                continue
            if op == OP_CLOSE:
                show("Discord closed", payload)
                return
            evt = payload.get("evt")
            if evt == "ERROR":
                show(f"ERROR for {payload.get('cmd')}", payload.get("data"))
            elif evt in EVENTS:
                show(evt, payload.get("data"))
                if evt == "ACTIVITY_JOIN_REQUEST" and args.accept:
                    asker = payload.get("data", {}).get("user", {}).get("id")
                    command(pipe, "SEND_ACTIVITY_JOIN_INVITE", {"user_id": asker})
                    print(f"accepted {asker}", flush=True)
            else:
                show(f"reply to {payload.get('cmd')}", payload.get("data"))
    except KeyboardInterrupt:
        command(pipe, "SET_ACTIVITY", {"pid": os.getpid()})
        print("activity cleared", flush=True)
    except EOFError as e:
        print(e, flush=True)


if __name__ == "__main__":
    main()
