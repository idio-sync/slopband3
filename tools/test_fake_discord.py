"""Tests for the stand-in Discord: python tools/test_fake_discord.py

Clients that talk to it the way band3 does (src/Net/discord.cpp): the handshake,
SUBSCRIBE, SET_ACTIVITY, then the Ask to Join exchange between two accounts, driven
through the control channel. Each test serves its own IPC names, so it can't meet
another run's (or Discord's).
"""

import json
import os
import socket
import struct
import threading
import time
import unittest
import uuid

import fake_discord as fd


class Client:
    """band3's end of one account's IPC."""

    def __init__(self, name):
        path = fd.ipc_path(name)
        deadline = time.monotonic() + 5
        while True:
            try:
                if os.name == "nt":
                    self.f = open(path, "r+b", buffering=0)
                else:
                    self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    self.sock.connect(path)
                return
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)
        self.nonce = 0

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
                raise EOFError
            out += chunk
        return out

    def send(self, op, payload):
        self.write(fd.frame(op, payload))

    def recv(self):
        op, length = struct.unpack("<II", self.read(8))
        return op, json.loads(self.read(length))

    def command(self, cmd, args=None, evt=None):
        payload = {"cmd": cmd, "args": args or {}, "nonce": str(uuid.uuid4())}
        if evt:
            payload["evt"] = evt
        self.send(fd.OP_FRAME, payload)
        op, reply = self.recv()
        assert op == fd.OP_FRAME
        assert reply["nonce"] == payload["nonce"], reply
        return reply

    def close(self):
        if os.name == "nt":
            self.f.close()
        else:
            self.sock.close()

    def handshake(self):
        self.send(fd.OP_HANDSHAKE, {"v": 1, "client_id": fd.APPLICATION_ID})
        return self.recv()

    def subscribe_all(self):
        for evt in ("ACTIVITY_JOIN", "ACTIVITY_JOIN_REQUEST"):
            self.command("SUBSCRIBE", evt=evt)


def activity(secret=None):
    act = {"details": "Browsing Songs", "state": "In Menus",
           "assets": {"large_image": "guitar", "large_text": "Rock Band 3"}}
    if secret:
        act.update({"party": {"id": "band3-0000000000000001", "size": [1, 4], "privacy": 1},
                    "secrets": {"join": secret}, "instance": True})
    return act


class FakeDiscordTest(unittest.TestCase):
    def setUp(self):
        self.prefix = f"band3-fake-discord-test-{uuid.uuid4().hex[:8]}-"
        self.fake = fd.FakeDiscord([("host", "Host"), ("joiner", "Stagehand")], self.prefix)
        self.fake.start()
        self.clients = []

    def tearDown(self):
        for c in self.clients:
            c.close()
        self.fake.stop()

    def connect(self, name):
        client = Client(self.prefix + name)
        self.clients.append(client)
        return client

    def wait_for(self, check, timeout=5):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if check():
                return
            time.sleep(0.02)
        self.fail("timed out")

    def test_handshake_is_answered_with_the_account(self):
        host = self.connect("host")
        op, ready = host.handshake()
        self.assertEqual(op, fd.OP_FRAME)
        self.assertEqual(ready["evt"], "READY")
        self.assertEqual(ready["data"]["user"]["global_name"], "Host")
        self.assertEqual(ready["data"]["user"]["id"], "100000000000000001")
        self.wait_for(lambda: self.fake.accounts["host"].conn is not None)

    def test_subscribe_and_activity_are_echoed_like_discord(self):
        host = self.connect("host")
        host.handshake()
        reply = host.command("SUBSCRIBE", evt="ACTIVITY_JOIN_REQUEST")
        self.assertIsNone(reply["evt"])
        self.assertEqual(reply["data"], {"evt": "ACTIVITY_JOIN_REQUEST"})
        reply = host.command("SET_ACTIVITY", {"pid": 42, "activity": activity("b3j1:127.0.0.1:9103:10.0.0.2")})
        self.assertEqual(reply["data"]["flags"], fd.JOINABLE_FLAGS)
        self.assertEqual(reply["data"]["secrets"]["join"], "b3j1:127.0.0.1:9103:10.0.0.2")
        self.assertEqual(self.fake.accounts["host"].pid, 42)
        reply = host.command("SET_ACTIVITY", {"pid": 42, "activity": activity()})
        self.assertEqual(reply["data"]["flags"], 0)
        self.assertIsNone(self.fake.accounts["host"].secret())

    def test_ping_is_answered_with_pong(self):
        host = self.connect("host")
        host.handshake()
        host.send(fd.OP_PING, {"n": 1})
        self.assertEqual(host.recv(), (fd.OP_PONG, {"n": 1}))

    def test_refused_subscription_is_an_error(self):
        self.fake.refuse_subscribe = True
        host = self.connect("host")
        host.handshake()
        reply = host.command("SUBSCRIBE", evt="ACTIVITY_JOIN")
        self.assertEqual(reply["evt"], "ERROR")
        self.assertEqual(reply["data"]["code"], 4006)

    def test_a_request_accepted_hands_the_joiner_the_secret(self):
        host, joiner = self.connect("host"), self.connect("joiner")
        for c in (host, joiner):
            c.handshake()
            c.subscribe_all()
        # no join offered yet: Discord shows no button
        self.assertFalse(self.fake.command("request joiner host")["ok"])
        host.command("SET_ACTIVITY", {"pid": 1, "activity": activity("b3j1:127.0.0.1:9103:10.0.0.2")})
        self.assertTrue(self.fake.command("request joiner host")["ok"])
        op, event = host.recv()
        self.assertEqual(event["evt"], "ACTIVITY_JOIN_REQUEST")
        self.assertEqual(event["data"]["user"]["global_name"], "Stagehand")
        reply = host.command("SEND_ACTIVITY_JOIN_INVITE", {"user_id": event["data"]["user"]["id"]})
        self.assertIsNone(reply["evt"])
        op, join = joiner.recv()
        self.assertEqual(join["evt"], "ACTIVITY_JOIN")
        self.assertEqual(join["data"]["secret"], "b3j1:127.0.0.1:9103:10.0.0.2")
        status = self.fake.command("status")["accounts"]
        self.assertEqual(status["host"]["invited"], ["100000000000000002"])
        self.assertEqual(status["joiner"]["joins"], ["b3j1:127.0.0.1:9103:10.0.0.2"])
        # the request is answered: a second invite has nothing to answer
        reply = host.command("SEND_ACTIVITY_JOIN_INVITE", {"user_id": "100000000000000002"})
        self.assertEqual(reply["evt"], "ERROR")

    def test_a_request_declined_is_recorded(self):
        host = self.connect("host")
        host.handshake()
        host.subscribe_all()
        host.command("SET_ACTIVITY", {"pid": 1, "activity": activity("b3j1:127.0.0.1:9103:10.0.0.2")})
        self.assertTrue(self.fake.command("request joiner host")["ok"])
        host.recv()
        reply = host.command("CLOSE_ACTIVITY_REQUEST", {"user_id": "100000000000000002"})
        self.assertIsNone(reply["evt"])
        status = self.fake.command("status")["accounts"]["host"]
        self.assertEqual(status["declined"], ["100000000000000002"])
        self.assertEqual(status["requests_from"], [])

    def test_unknown_commands_are_errors(self):
        host = self.connect("host")
        host.handshake()
        self.assertEqual(host.command("GET_GUILDS")["evt"], "ERROR")
        self.assertFalse(self.fake.command("request nobody host")["ok"])
        self.assertFalse(self.fake.command("dance")["ok"])

    def test_drop_closes_the_connection_and_a_new_one_comes(self):
        host = self.connect("host")
        host.handshake()
        self.assertTrue(self.fake.command("drop host")["ok"])
        with self.assertRaises((EOFError, OSError)):
            host.recv()
        again = self.connect("host")
        op, ready = again.handshake()
        self.assertEqual(ready["evt"], "READY")
        self.wait_for(lambda: self.fake.accounts["host"].connections == 2)

    def test_control_channel_answers_one_line_per_command(self):
        ports = []
        ready = threading.Event()
        thread = threading.Thread(target=fd.serve_control,
                                  args=(self.fake, 0, lambda p: (ports.append(p), ready.set())), daemon=True)
        thread.start()
        self.assertTrue(ready.wait(5))
        self.assertTrue(fd.control(ports[0], "status")["ok"])
        self.assertFalse(fd.control(ports[0], "request joiner host")["ok"])
        self.assertTrue(fd.control(ports[0], "quit")["ok"])
        thread.join(5)
        self.assertFalse(thread.is_alive())


if __name__ == "__main__":
    unittest.main()
