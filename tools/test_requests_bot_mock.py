"""Tests for the mock song request bot: python tools/test_requests_bot_mock.py

The protocol's calls on a Bot (pairing, cursors, statuses, the library, art), then the
servers on ephemeral 127.0.0.1 ports, spoken to as band3 does: a discovery packet over
UDP, then HTTP with the token.
"""

import gzip
import http.client
import json
import os
import socket
import sys
import tempfile
import threading
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import requests_bot_mock as mock  # noqa: E402


class Clock:
    def __init__(self):
        self.now = 1000.0

    def __call__(self):
        return self.now


def paired(bot, game_id="game-1", name="Desk"):
    """A game paired with bot, and its token."""
    status, start = bot.pair_start({"game_id": game_id, "name": name})
    assert status == 200, start
    assert bot.pair(start["code"])
    status, finish = bot.pair_finish({"pair_id": start["pair_id"]})
    assert status == 200, finish
    return bot.game_for("Bearer " + finish["token"]), finish["token"]


class DiscoveryTest(unittest.TestCase):
    def test_answers_band3(self):
        reply = mock.discovery_reply(b'{"band3":1,"want":"requests","game_id":"g"}', "b-1", "Bot",
                                     "http://10.0.0.2:8080")
        self.assertEqual(json.loads(reply), {"band3_bot": 1, "protocol": 1, "bot_id": "b-1", "name": "Bot",
                                             "url": "http://10.0.0.2:8080"})

    def test_ignores_the_rest(self):
        for packet in (b"", b"\xff", b"[]", b'{"band3":1,"want":"lights"}', b'{"band3_bot":1}'):
            self.assertIsNone(mock.discovery_reply(packet, "b", "n", "u"), packet)


class PairingTest(unittest.TestCase):
    def setUp(self):
        self.clock = Clock()
        self.bot = mock.Bot("b-1", "Bot", clock=self.clock)

    def test_code_then_token(self):
        status, start = self.bot.pair_start({"game_id": "g", "name": "Desk"})
        self.assertEqual(status, 200)
        self.assertRegex(start["code"], r"^\d{4}$")
        self.assertEqual(start["expires_in"], 300)
        self.assertEqual(self.bot.pair_finish({"pair_id": start["pair_id"]}), (202, {"state": "waiting"}))
        self.assertFalse(self.bot.pair("0000" if start["code"] != "0000" else "1111"))
        self.assertTrue(self.bot.pair(start["code"]))
        status, finish = self.bot.pair_finish({"pair_id": start["pair_id"]})
        self.assertEqual(status, 200)
        self.assertEqual(finish["state"], "paired")
        self.assertEqual(finish["bot_id"], "b-1")
        self.assertEqual(len(finish["token"]), 64)
        self.assertIsNotNone(self.bot.game_for("Bearer " + finish["token"]))
        self.assertIsNone(self.bot.game_for("Bearer nope"))
        # used up
        self.assertEqual(self.bot.pair_finish({"pair_id": start["pair_id"]})[0], 410)

    def test_expiry_and_tries(self):
        _, start = self.bot.pair_start({"game_id": "g", "name": "Desk"})
        self.clock.now += 301
        self.assertEqual(self.bot.pair_finish({"pair_id": start["pair_id"]}), (410, {"state": "expired"}))
        _, start = self.bot.pair_start({"game_id": "g", "name": "Desk"})
        wrong = "0000" if start["code"] != "0000" else "1111"
        for _ in range(5):
            self.bot.pair(wrong)
        self.assertEqual(self.bot.pair_finish({"pair_id": start["pair_id"]})[0], 410)

    def test_three_codes_at_most(self):
        for _ in range(3):
            self.assertEqual(self.bot.pair_start({"game_id": "g", "name": "Desk"})[0], 200)
        self.assertEqual(self.bot.pair_start({"game_id": "g", "name": "Desk"})[0], 429)
        self.assertEqual(self.bot.pair_start({"game_id": "other", "name": "Deck"})[0], 200)

    def test_auto_pair(self):
        bot = mock.Bot("b", auto_pair=2, clock=self.clock)
        _, start = bot.pair_start({"game_id": "g", "name": "Desk"})
        self.assertEqual(bot.pair_finish({"pair_id": start["pair_id"]})[0], 202)
        self.clock.now += 2
        self.assertEqual(bot.pair_finish({"pair_id": start["pair_id"]})[0], 200)

    def test_pairing_again_keeps_the_cursor(self):
        game, old = paired(self.bot)
        self.bot.add_request("a.1")
        self.bot.poll(game, 1, "")
        again, new = paired(self.bot)
        self.assertIs(again, game)
        self.assertEqual(again.cursor, 1)
        self.assertIsNone(self.bot.game_for("Bearer " + old))
        self.assertIs(self.bot.game_for("Bearer " + new), game)


class RequestsTest(unittest.TestCase):
    def setUp(self):
        self.bot = mock.Bot("b-1", want_art=2)
        self.game, _ = paired(self.bot)

    def test_since_and_pages(self):
        for i in range(60):
            self.bot.add_request(f"f.{i}", f"Song {i}", "Band")
        status, first = self.bot.poll(self.game, 0, "")
        self.assertEqual(status, 200)
        self.assertEqual(len(first["requests"]), 50)
        self.assertEqual(first["requests"][0]["id"], 1)
        self.assertEqual(first["cursor"], 50)
        _, rest = self.bot.poll(self.game, 50, "")
        self.assertEqual([r["id"] for r in rest["requests"]], list(range(51, 61)))
        _, none = self.bot.poll(self.game, 60, "")
        self.assertEqual(none["requests"], [])
        self.assertEqual(none["cursor"], 60)

    def test_statuses(self):
        request = self.bot.add_request("f.1", "Song", "Band")
        self.assertEqual(self.bot.status(self.game, request["id"], {"state": "downloading", "received": 5,
                                                                    "total": 10, "error": ""}), (204, None))
        self.assertEqual(self.bot.status(self.game, request["id"], {"state": "bogus"})[0], 400)
        self.assertEqual(self.bot.status(self.game, 99, {"state": "done"})[0], 404)
        record = self.bot.record()["games"]["game-1"]
        self.assertEqual(record["statuses"], [{"id": 1, "state": "downloading", "received": 5, "total": 10,
                                               "error": ""}])

    def test_library_and_art(self):
        _, poll = self.bot.poll(self.game, 0, "")
        self.assertTrue(poll["want_library"])
        self.assertEqual(poll["want_art"], [])
        songs = [{"shortname": "s1"}, {"shortname": "s2"}, {"shortname": "s3"}]
        self.assertEqual(self.bot.put_library(self.game, {"hash": "h1", "songs": songs}), (204, None))
        _, poll = self.bot.poll(self.game, 0, "h1")
        self.assertFalse(poll["want_library"])
        self.assertEqual(poll["want_art"], ["s1", "s2"])
        _, poll = self.bot.poll(self.game, 0, "h2")
        self.assertTrue(poll["want_library"])
        # asked once each
        self.assertEqual(poll["want_art"], [])
        self.assertEqual(self.bot.put_art(self.game, "s1", b"\xff\xd8jpeg"), (204, None))
        self.assertEqual(self.bot.put_art(self.game, "s2", b"PNG")[0], 400)
        self.assertEqual(self.bot.put_art(self.game, "../x", b"\xff\xd8")[0], 400)
        self.assertEqual(self.bot.record()["games"]["game-1"]["art"], {"s1": 6})

    def test_unpaired_games_get_401(self):
        _, token = paired(self.bot, "game-2", "Deck")
        self.bot.unpair_all()
        self.assertIsNone(self.bot.game_for("Bearer " + token))


class ServersTest(unittest.TestCase):
    """The HTTP and UDP servers, as band3 talks to them."""

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.record = os.path.join(self.dir.name, "record.json")
        self.bot = mock.Bot("b-1", "Mock", auto_pair=0)
        self.bot.add_request("595481a7cbc158.68319817", "Never Gonna Stop", "Rob Zombie")
        self.http = mock.HttpServer(("127.0.0.1", 0), self.bot, self.record, os.path.join(self.dir.name, "art"))
        self.port = self.http.server_address[1]
        threading.Thread(target=self.http.serve_forever, daemon=True).start()
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind(("127.0.0.1", 0))
        self.stop = threading.Event()
        threading.Thread(target=mock.serve_discovery, args=(self.udp, self.bot, self.port, None, self.stop),
                         daemon=True).start()

    def tearDown(self):
        self.stop.set()
        self.http.shutdown()
        self.http.server_close()
        self.udp.close()
        self.dir.cleanup()

    def call(self, method, path, body=None, headers=None):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        try:
            conn.request(method, path, body=body, headers=headers or {})
            reply = conn.getresponse()
            data = reply.read()
            return reply.status, json.loads(data) if data else None
        finally:
            conn.close()

    def test_band3s_way_through(self):
        game = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        game.settimeout(5)
        try:
            game.sendto(b'{"band3":1,"want":"requests","game_id":"g-1"}', self.udp.getsockname())
            found = json.loads(game.recvfrom(2048)[0])
        finally:
            game.close()
        self.assertEqual(found["bot_id"], "b-1")
        self.assertEqual(found["url"], f"http://127.0.0.1:{self.port}")

        json_type = {"Content-Type": "application/json"}
        status, start = self.call("POST", "/api/v1/pair/start", json.dumps({"game_id": "g-1", "name": "Desk"}),
                                  json_type)
        self.assertEqual(status, 200)
        status, finish = self.call("POST", "/api/v1/pair/finish", json.dumps({"pair_id": start["pair_id"]}),
                                   json_type)
        self.assertEqual((status, finish["state"]), (200, "paired"))
        auth = {"Authorization": "Bearer " + finish["token"]}

        self.assertEqual(self.call("GET", "/api/v1/requests?since=0")[0], 401)
        status, poll = self.call("GET", "/api/v1/requests?since=0", headers={**auth, "X-Library-Hash": ""})
        self.assertEqual(status, 200)
        self.assertEqual(poll["requests"][0]["file_id"], "595481a7cbc158.68319817")
        self.assertTrue(poll["want_library"])

        body = json.dumps({"state": "done", "received": 3, "total": 3, "error": ""})
        self.assertEqual(self.call("POST", "/api/v1/requests/1/status", body, {**auth, **json_type}), (204, None))
        library = gzip.compress(json.dumps({"hash": "h", "songs": [{"shortname": "s"}]}).encode())
        self.assertEqual(self.call("PUT", "/api/v1/library", library,
                                   {**auth, **json_type, "Content-Encoding": "gzip"}), (204, None))
        self.assertEqual(self.call("PUT", "/api/v1/art/s", b"\xff\xd8\xff", {**auth, "Content-Type": "image/jpeg"}),
                         (204, None))
        _, poll = self.call("GET", "/api/v1/requests?since=1", headers={**auth, "X-Library-Hash": "h"})
        self.assertEqual(poll["requests"], [])
        self.assertFalse(poll["want_library"])

        with open(self.record, encoding="utf-8") as f:
            record = json.load(f)["games"]["g-1"]
        self.assertEqual(record["statuses"][0]["state"], "done")
        self.assertEqual(record["library_hash"], "h")
        self.assertEqual(record["art"], {"s": 3})
        self.assertTrue(os.path.exists(os.path.join(self.dir.name, "art", "s.jpg")))


if __name__ == "__main__":
    unittest.main()
