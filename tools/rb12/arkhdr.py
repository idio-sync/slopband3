"""Decrypt a Harmonix ARK .hdr (old DTB cipher) and dump the start of it.

usage: arkhdr.py <in.hdr> <out.dec>
"""
import struct
import sys


def crypt_round(key):
    ret = (key - (key // 0x1F31D) * 0x1F31D) * 0x41A7 - (key // 0x1F31D) * 0xB14
    if ret <= 0:
        ret += 0x7FFFFFFF
    return ret


def decrypt(buf):
    key = struct.unpack_from("<i", buf, 0)[0]
    out = bytearray(buf[4:])
    for i in range(len(out)):
        key = crypt_round(key)
        out[i] ^= key & 0xFF
    return bytes(out)


if __name__ == "__main__":
    data = open(sys.argv[1], "rb").read()
    dec = decrypt(data)
    open(sys.argv[2], "wb").write(dec)
    print("first words:", [hex(w) for w in struct.unpack_from("<12I", dec, 0)])
