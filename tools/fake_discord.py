"""fake_discord: a stand-in for the Discord client's IPC, for testing band3's Ask to Join.

band3 talks to the Discord desktop app over its local IPC (src/Net/discord.cpp): a named
pipe on Windows, a Unix socket elsewhere. Under the test harness band3 connects to no
Discord at all unless discord_test_ipc names a stand-in, and this is that stand-in, so a
test never reaches the real client (or Discord's servers).

It plays one fake Discord account per IPC name: --users host:Host,joiner:Stagehand serves
band3-fake-discord-host (signed in as "Host") and band3-fake-discord-joiner ("Stagehand"),
each \\\\?\\pipe\\<name> on Windows (a socket at /tmp/<name> elsewhere). Start each band3
with --discord_enabled=true --discord_join=true --discord_test_ipc=<that name>.

Like the real client it answers the handshake with READY (the account), SUBSCRIBE with
the event, SET_ACTIVITY with the activity echoed (flags 195 when it has a party, a join
secret and instance, as Discord answered tools/discord_join_probe.py) and PING with
PONG, and keeps each account's latest activity. The account's friends are the other
accounts, and a control channel (TCP, 127.0.0.1 only) makes them act:

  request <from> <to>   <from> asks to join <to>'s game (Ask to Join on <to>'s profile):
                        <to>'s band3 gets ACTIVITY_JOIN_REQUEST. Refused unless <to>'s
                        activity offers a join secret and it subscribed to the requests.
                        When <to> then sends SEND_ACTIVITY_JOIN_INVITE for <from>, <from>'s
                        band3 gets ACTIVITY_JOIN with <to>'s current secret; a
                        CLOSE_ACTIVITY_REQUEST (no) is recorded.
  status                every account: connected, subscriptions, activity, the requests
                        sent, invites and declines answered, joins delivered
  ping <name>           a PING to that account's band3
  drop <name>           closes that account's connection, as Discord quitting would
  quit                  stops the stand-in

Each command is one line, answered with one line of JSON ({"ok": true, ...} or
{"ok": false, "error": ...}).

  python tools/fake_discord.py --users host:Host,joiner:Stagehand --control 21190

Options: --prefix (the IPC names' start, default band3-fake-discord-), --refuse-subscribe
(answer SUBSCRIBE with Discord's 4006 error, as an app without approval might get).
Logs one line per frame in and out. Standard library only; tools/test_fake_discord.py
tests it.
"""

import argparse
import json
import os
import socket
import struct
import sys
import threading
import time

OP_HANDSHAKE, OP_FRAME, OP_CLOSE, OP_PING, OP_PONG = 0, 1, 2, 3, 4
APPLICATION_ID = "1458963857585209450"  # band3's, src/Net/discord.cpp's kClientId
# what Discord answered the probe's joinable activity with: instance, join,
# joinable by friends and by voice channel members
JOINABLE_FLAGS = 195
POLL = 0.02


def log(text):
    print(f"[{time.strftime('%H:%M:%S')}] {text}", flush=True)


def frame(op, payload):
    body = json.dumps(payload).encode()
    return struct.pack("<II", op, len(body)) + body


def parse_frames(buffer):
    """Whole frames off the front of `buffer`: ([(op, payload)], what's left)."""
    frames = []
    while len(buffer) >= 8:
        op, length = struct.unpack("<II", buffer[:8])
        if len(buffer) < 8 + length:
            break
        body = buffer[8:8 + length]
        buffer = buffer[8 + length:]
        try:
            payload = json.loads(body or b"{}")
        except ValueError:
            payload = {"unparsed": body.decode("utf-8", "replace")}
        frames.append((op, payload))
    return frames, buffer


if os.name == "nt":
    import ctypes
    from ctypes import wintypes

    _k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _HANDLE = ctypes.c_void_p
    _INVALID = ctypes.c_void_p(-1).value
    _k32.CreateNamedPipeW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD,
                                      wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p]
    _k32.CreateNamedPipeW.restype = _HANDLE
    _k32.ConnectNamedPipe.argtypes = [_HANDLE, ctypes.c_void_p]
    _k32.ConnectNamedPipe.restype = wintypes.BOOL
    _k32.PeekNamedPipe.argtypes = [_HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p,
                                   ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
    _k32.PeekNamedPipe.restype = wintypes.BOOL
    _k32.ReadFile.argtypes = [_HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD),
                              ctypes.c_void_p]
    _k32.ReadFile.restype = wintypes.BOOL
    _k32.WriteFile.argtypes = [_HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD),
                               ctypes.c_void_p]
    _k32.WriteFile.restype = wintypes.BOOL
    _k32.DisconnectNamedPipe.argtypes = [_HANDLE]
    _k32.CloseHandle.argtypes = [_HANDLE]
    _ERROR_PIPE_CONNECTED = 535

    def ipc_path(name):
        return "\\\\?\\pipe\\" + name

    class Listener:
        """One account's pipe: one band3 at a time, as each band3 keeps one connection."""

        def __init__(self, name):
            self.path = ipc_path(name)

        def accept(self):
            # PIPE_ACCESS_DUPLEX; byte mode, blocking; any number of instances
            handle = _k32.CreateNamedPipeW(self.path, 3, 0, 255, 65536, 65536, 0, None)
            if handle in (None, _INVALID):
                raise OSError(ctypes.get_last_error(), f"CreateNamedPipe {self.path}")
            if not _k32.ConnectNamedPipe(handle, None) and ctypes.get_last_error() != _ERROR_PIPE_CONNECTED:
                _k32.CloseHandle(handle)
                return None
            return PipeConnection(handle)

        def close(self):
            pass

    class PipeConnection:
        """band3 reads and writes its end from one thread; so does this, polling."""

        def __init__(self, handle):
            self.handle = handle
            self.lock = threading.Lock()

        def read_available(self):
            """Bytes waiting, b"" for none; None once the pipe is broken."""
            with self.lock:
                if self.handle is None:
                    return None
                avail = wintypes.DWORD()
                if not _k32.PeekNamedPipe(self.handle, None, 0, None, ctypes.byref(avail), None):
                    return None
                if avail.value == 0:
                    return b""
                buf = ctypes.create_string_buffer(avail.value)
                got = wintypes.DWORD()
                if not _k32.ReadFile(self.handle, buf, avail.value, ctypes.byref(got), None):
                    return None
                return buf.raw[:got.value]

        def write(self, data):
            with self.lock:
                if self.handle is None:
                    return False
                done = 0
                while done < len(data):
                    chunk = data[done:]
                    wrote = wintypes.DWORD()
                    if not _k32.WriteFile(self.handle, chunk, len(chunk), ctypes.byref(wrote), None):
                        return False
                    done += wrote.value
                return True

        def close(self):
            with self.lock:
                if self.handle is not None:
                    _k32.DisconnectNamedPipe(self.handle)
                    _k32.CloseHandle(self.handle)
                    self.handle = None
else:
    import select

    def ipc_path(name):
        return name if name.startswith("/") else os.path.join("/tmp", name)

    class Listener:
        def __init__(self, name):
            self.path = ipc_path(name)
            try:
                os.unlink(self.path)
            except FileNotFoundError:
                pass
            self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            self.sock.bind(self.path)
            self.sock.listen(1)

        def accept(self):
            try:
                conn, _ = self.sock.accept()
            except OSError:
                return None
            return SocketConnection(conn)

        def close(self):
            self.sock.close()
            try:
                os.unlink(self.path)
            except FileNotFoundError:
                pass

    class SocketConnection:
        def __init__(self, sock):
            self.sock = sock
            self.lock = threading.Lock()

        def read_available(self):
            with self.lock:
                if self.sock is None:
                    return None
                ready, _, _ = select.select([self.sock], [], [], 0)
                if not ready:
                    return b""
                data = self.sock.recv(65536)
                return data or None

        def write(self, data):
            with self.lock:
                if self.sock is None:
                    return False
                try:
                    self.sock.sendall(data)
                    return True
                except OSError:
                    return False

        def close(self):
            with self.lock:
                if self.sock is not None:
                    self.sock.close()
                    self.sock = None


class Account:
    """One fake Discord account, and the band3 signed in to it (if any)."""

    def __init__(self, name, display, number):
        self.name = name
        self.display = display
        self.id = str(100000000000000000 + number)
        self.conn = None
        self.subscriptions = set()
        self.activity = None
        self.pid = None
        self.connections = 0
        self.requests_from = []   # ids of accounts that asked to join this one, unanswered
        self.invited = []         # ids this one said yes to
        self.declined = []        # ids this one said no to
        self.joins = []           # secrets handed to this one
        self.requests_sent = []   # names of the accounts this one asked

    def user(self):
        return {"id": self.id, "username": self.name, "discriminator": "0",
                "global_name": self.display, "avatar": None, "bot": False}

    def secret(self):
        return ((self.activity or {}).get("secrets") or {}).get("join")

    def summary(self):
        return {"id": self.id, "display": self.display, "connected": self.conn is not None,
                "connections": self.connections, "subscriptions": sorted(self.subscriptions),
                "activity": self.activity, "secret": self.secret(), "pid": self.pid,
                "requests_from": list(self.requests_from), "requests_sent": list(self.requests_sent),
                "invited": list(self.invited), "declined": list(self.declined), "joins": list(self.joins)}


class FakeDiscord:
    def __init__(self, users, prefix="band3-fake-discord-", refuse_subscribe=False):
        self.lock = threading.RLock()
        self.prefix = prefix
        self.refuse_subscribe = refuse_subscribe
        self.accounts = {}
        for number, (name, display) in enumerate(users, start=1):
            self.accounts[name] = Account(name, display, number)
        self.by_id = {a.id: a for a in self.accounts.values()}
        self.listeners = []
        self.stopping = False

    # serving

    def start(self):
        for account in self.accounts.values():
            listener = Listener(self.prefix + account.name)
            self.listeners.append(listener)
            threading.Thread(target=self.serve, args=(account, listener), daemon=True).start()
            log(f"{account.name} ({account.display}, {account.id}) listening on {listener.path}")

    def stop(self):
        self.stopping = True
        with self.lock:
            for account in self.accounts.values():
                if account.conn:
                    account.conn.close()
        for listener in self.listeners:
            listener.close()

    def serve(self, account, listener):
        while not self.stopping:
            conn = listener.accept()
            if conn is None:
                if self.stopping:
                    return
                time.sleep(0.1)
                continue
            with self.lock:
                account.conn = conn
                account.connections += 1
                account.subscriptions.clear()
            log(f"{account.name}: connected")
            self.handle(account, conn)
            with self.lock:
                if account.conn is conn:
                    account.conn = None
                    account.activity = None
            conn.close()
            log(f"{account.name}: disconnected")

    def handle(self, account, conn):
        buffer = b""
        while not self.stopping:
            data = conn.read_available()
            if data is None:
                return
            if not data:
                time.sleep(POLL)
                continue
            buffer += data
            frames, buffer = parse_frames(buffer)
            for op, payload in frames:
                if not self.on_frame(account, conn, op, payload):
                    return

    def send(self, account, op, payload, conn=None):
        conn = conn or account.conn
        if conn is None:
            return False
        log(f"-> {account.name} op {op}: {json.dumps(payload)}")
        return conn.write(frame(op, payload))

    # the client's side of the protocol

    def on_frame(self, account, conn, op, payload):
        log(f"<- {account.name} op {op}: {json.dumps(payload)}")
        if op == OP_HANDSHAKE:
            ready = {"cmd": "DISPATCH", "evt": "READY", "nonce": None,
                     "data": {"v": 1, "config": {"cdn_host": "cdn.discordapp.com",
                                                  "api_endpoint": "//discord.com/api",
                                                  "environment": "production"},
                              "user": account.user()}}
            return self.send(account, OP_FRAME, ready, conn)
        if op == OP_PING:
            return self.send(account, OP_PONG, payload, conn)
        if op == OP_CLOSE:
            return False
        if op != OP_FRAME:
            return True
        cmd, nonce, args = payload.get("cmd"), payload.get("nonce"), payload.get("args") or {}
        with self.lock:
            if cmd == "SUBSCRIBE":
                evt = payload.get("evt")
                if self.refuse_subscribe:
                    return self.error(account, conn, cmd, nonce, 4006, "Not authenticated or invalid scope")
                account.subscriptions.add(evt)
                return self.reply(account, conn, cmd, nonce, {"evt": evt})
            if cmd == "SET_ACTIVITY":
                activity = args.get("activity")
                account.activity = activity
                account.pid = args.get("pid")
                if activity is None:
                    return self.reply(account, conn, cmd, nonce, None)
                echo = dict(activity)
                joinable = bool(activity.get("party") and (activity.get("secrets") or {}).get("join")
                                and activity.get("instance"))
                echo.update({"application_id": APPLICATION_ID, "type": 0, "name": "Rock Band 3",
                             "flags": JOINABLE_FLAGS if joinable else 0})
                return self.reply(account, conn, cmd, nonce, echo)
            if cmd == "SEND_ACTIVITY_JOIN_INVITE":
                user_id = args.get("user_id")
                friend = self.by_id.get(user_id)
                if friend is None or user_id not in account.requests_from:
                    return self.error(account, conn, cmd, nonce, 4000, "No pending join request from this user")
                account.requests_from.remove(user_id)
                account.invited.append(user_id)
                self.reply(account, conn, cmd, nonce, None)
                secret = account.secret()
                if secret and "ACTIVITY_JOIN" in friend.subscriptions:
                    friend.joins.append(secret)
                    self.send(friend, OP_FRAME, {"cmd": "DISPATCH", "evt": "ACTIVITY_JOIN", "nonce": None,
                                                 "data": {"secret": secret}})
                else:
                    log(f"{friend.name} isn't there to join {account.name} (secret {secret})")
                return True
            if cmd == "CLOSE_ACTIVITY_REQUEST":
                user_id = args.get("user_id")
                if user_id in account.requests_from:
                    account.requests_from.remove(user_id)
                account.declined.append(user_id)
                return self.reply(account, conn, cmd, nonce, None)
            return self.error(account, conn, cmd, nonce, 4000, f"Unknown command {cmd}")

    def reply(self, account, conn, cmd, nonce, data):
        self.send(account, OP_FRAME, {"cmd": cmd, "data": data, "evt": None, "nonce": nonce}, conn)
        return True

    def error(self, account, conn, cmd, nonce, code, message):
        self.send(account, OP_FRAME, {"cmd": cmd, "data": {"code": code, "message": message},
                                      "evt": "ERROR", "nonce": nonce}, conn)
        return True

    # the control channel

    def command(self, line):
        words = line.split()
        if not words:
            return {"ok": False, "error": "empty command"}
        verb, args = words[0], words[1:]
        with self.lock:
            if verb == "status" and not args:
                return {"ok": True, "accounts": {n: a.summary() for n, a in self.accounts.items()}}
            if verb == "request" and len(args) == 2:
                return self.request(*args)
            if verb in ("ping", "drop") and len(args) == 1:
                account = self.accounts.get(args[0])
                if account is None or account.conn is None:
                    return {"ok": False, "error": f"{args[0]} isn't connected"}
                if verb == "ping":
                    self.send(account, OP_PING, {"nonce": "ping"})
                else:
                    account.conn.close()
                return {"ok": True}
            if verb == "quit" and not args:
                return {"ok": True, "quit": True}
        return {"ok": False, "error": f"no command {line.strip()}"}

    def request(self, from_name, to_name):
        asker, host = self.accounts.get(from_name), self.accounts.get(to_name)
        if asker is None or host is None:
            return {"ok": False, "error": f"no account {from_name if asker is None else to_name}"}
        if host.conn is None:
            return {"ok": False, "error": f"{to_name} isn't connected"}
        if not host.secret():
            return {"ok": False, "error": f"{to_name}'s activity offers no join (Discord shows no Ask to Join)"}
        if "ACTIVITY_JOIN_REQUEST" not in host.subscriptions:
            return {"ok": False, "error": f"{to_name} didn't subscribe to join requests"}
        if asker.id not in host.requests_from:
            host.requests_from.append(asker.id)
        asker.requests_sent.append(to_name)
        self.send(host, OP_FRAME, {"cmd": "DISPATCH", "evt": "ACTIVITY_JOIN_REQUEST", "nonce": None,
                                   "data": {"user": asker.user()}})
        return {"ok": True, "secret": host.secret()}


def serve_control(fake, port, ready=None):
    """Line commands on 127.0.0.1:port until quit."""
    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(("127.0.0.1", port))
    server.listen(4)
    log(f"control on 127.0.0.1:{server.getsockname()[1]}")
    if ready:
        ready(server.getsockname()[1])
    quitting = threading.Event()

    def client(conn):
        with conn, conn.makefile("rw", encoding="utf-8", newline="\n") as f:
            for line in f:
                reply = fake.command(line)
                f.write(json.dumps(reply) + "\n")
                f.flush()
                if reply.get("quit"):
                    quitting.set()
                    return

    server.settimeout(0.2)
    while not quitting.is_set():
        try:
            conn, _ = server.accept()
        except socket.timeout:
            continue
        threading.Thread(target=client, args=(conn,), daemon=True).start()
    server.close()


def control(port, line, timeout=10):
    """One command to a running fake_discord's control port, its reply parsed."""
    with socket.create_connection(("127.0.0.1", port), timeout=timeout) as s, \
            s.makefile("rw", encoding="utf-8", newline="\n") as f:
        f.write(line + "\n")
        f.flush()
        return json.loads(f.readline())


def parse_users(text):
    users = []
    for item in text.split(","):
        name, _, display = item.partition(":")
        if not name or any(c in name for c in "\\/: "):
            raise argparse.ArgumentTypeError(f"bad account name {name!r}")
        users.append((name, display or name))
    return users


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--users", type=parse_users, default=parse_users("host:Host,joiner:Stagehand"),
                        help="accounts as name[:display name], comma-separated")
    parser.add_argument("--prefix", default="band3-fake-discord-", help="the IPC names' start")
    parser.add_argument("--control", type=int, default=21190, help="the control channel's port on 127.0.0.1")
    parser.add_argument("--refuse-subscribe", action="store_true",
                        help="answer SUBSCRIBE with Discord's 4006 error")
    args = parser.parse_args()
    fake = FakeDiscord(args.users, args.prefix, args.refuse_subscribe)
    fake.start()
    try:
        serve_control(fake, args.control)
    except KeyboardInterrupt:
        pass
    finally:
        fake.stop()
    # threads blocked waiting for a pipe client don't hold the process
    sys.stdout.flush()
    os._exit(0)


if __name__ == "__main__":
    main()
