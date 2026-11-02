"""Tests for fake_groovy.py: python tools/test_fake_groovy.py

Its LZ4 block decoder on hand-made blocks (literals, a match, an overlapping match,
long lengths), and a session over loopback: INIT is answered, SWITCHRES sets the
field rate, and a raw blit's ACK echoes its frame with the raster's field bit.
"""

import socket
import struct
import threading
import time
import unittest

import fake_groovy


class Lz4Test(unittest.TestCase):
    def test_literals_then_a_match(self):
        # "abc", then 6 bytes from 3 back, then "xyz" as the last literals
        block = bytes([0x32]) + b"abc" + bytes([3, 0]) + bytes([0x30]) + b"xyz"
        self.assertEqual(fake_groovy.lz4_block_decode(block, 12), b"abcabcabcxyz")

    def test_overlapping_match_repeats_a_byte(self):
        # "a", then 20 bytes from 1 back (15 + 1: 4 + 15 + 1 = 20), "!"
        block = bytes([0x1F]) + b"a" + bytes([1, 0, 1]) + bytes([0x10]) + b"!"
        self.assertEqual(fake_groovy.lz4_block_decode(block, 22), b"a" * 21 + b"!")

    def test_long_literals(self):
        data = bytes(range(256)) * 2
        # 512 literals: 15 + 255 + 242
        block = bytes([0xF0, 255, 242]) + data
        self.assertEqual(fake_groovy.lz4_block_decode(block, 512), data)

    def test_broken_blocks_raise(self):
        with self.assertRaises(ValueError):
            fake_groovy.lz4_block_decode(bytes([0x10]) + b"a" + bytes([5, 0]) + bytes([0]), 6)
        with self.assertRaises(ValueError):
            fake_groovy.lz4_block_decode(bytes([0x30]) + b"abc", 4)


class SessionTest(unittest.TestCase):
    def test_init_switchres_and_a_blit(self):
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
        probe.close()

        class Args:
            address = "127.0.0.1"
            dump = None
            dump_every = 600
            verify_every = 1
            no_audio_bit = False
            seconds = 1.5
        Args.port = port
        fake = fake_groovy.Fake(Args)
        runner = threading.Thread(target=fake.run)
        runner.start()
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.settimeout(1)
            to = ("127.0.0.1", port)
            s.sendto(bytes([2, 0, 3, 2, 0]), to)  # INIT, raw, 48 kHz stereo
            ack = s.recv(64)
            self.assertEqual(len(ack), 13)
            self.assertTrue(ack[12] & 0x40)  # sound wanted
            sw = bytes([3]) + struct.pack("<d", 13.846) + struct.pack(
                "<8H", 720, 744, 809, 880, 480, 488, 494, 525) + bytes([1])
            s.sendto(sw, to)
            # a raw field, frame 1, in bare datagrams
            s.sendto(bytes([7]) + struct.pack("<IBH", 1, 0, 0), to)
            payload = bytes(720 * 240 * 3)
            for at in range(0, len(payload), 1472):
                s.sendto(payload[at:at + 1472], to)
                if at // 1472 % 32 == 31:
                    time.sleep(0.001)
            ack = s.recv(64)
            echo, vecho, field, vcount, status = struct.unpack("<IHIHB", ack)
            self.assertEqual(echo, 1)
            self.assertEqual(bool(status & 0x20), bool(field & 1))
            self.assertLess(vcount, 525)
            # frame 1 went as field 0, the wrong one; frame 2 as field 0 is right
            s.sendto(bytes([7]) + struct.pack("<IBH", 2, 0, 0) + bytes([1]), to)
            self.assertEqual(struct.unpack("<IHIHB", s.recv(64))[0], 2)
            s.close()
        finally:
            runner.join()
        self.assertEqual(fake.stats["fields"], 2)
        self.assertEqual(fake.stats["verified"], 2)
        self.assertEqual(fake.stats["wrong_field"], 1)


if __name__ == "__main__":
    unittest.main()
