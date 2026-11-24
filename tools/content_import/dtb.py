"""Harmonix DTB cipher, parser, and printer (pure stdlib).

Handles the Park-Miller stream cipher used by Harmonix ARK headers (.hdr) and
compiled DataArray files (.dtb) across Rock Band 1, 2, and 3.
"""
import struct

# DTB node types
INT = 0
FLOAT = 1
VAR = 2
SYMBOL = 5
UNHANDLED = 6
IFDEF = 7
ELSE = 8
ENDIF = 9
ARRAY = 0x10
COMMAND = 0x11
STRING = 0x12
PROPERTY = 0x13

DIRECTIVES = {
    IFDEF: "#ifdef",
    0x20: "#define",
    0x21: "#include",
    0x22: "#merge",
    0x23: "#ifndef",
    0x24: "#autorun",
    0x25: "#undef",
}
BRACKETS = {
    ARRAY: "()",
    COMMAND: "{}",
    PROPERTY: "[]",
}


def next_key(key: int) -> int:
    key = (key - (key // 0x1F31D) * 0x1F31D) * 0x41A7 - (key // 0x1F31D) * 0xB14
    return key + 0x7FFFFFFF if key <= 0 else key


def decrypt(data: bytes) -> bytes:
    """Decrypt a Harmonix .hdr or .dtb buffer (4-byte little-endian seed + XOR stream)."""
    if len(data) < 4:
        raise ValueError("buffer too short to hold a DTB encryption seed")
    key = struct.unpack_from("<i", data, 0)[0]
    out = bytearray(len(data) - 4)
    for i, b in enumerate(data[4:]):
        key = next_key(key)
        out[i] = b ^ (key & 0xFF)
    return bytes(out)


def encrypt(plaintext: bytes, seed: int = 0x12345678) -> bytes:
    """Encrypt plaintext with the Harmonix DTB cipher (useful for tests)."""
    key = seed
    out = bytearray(len(plaintext) + 4)
    struct.pack_into("<i", out, 0, seed)
    for i, b in enumerate(plaintext):
        key = next_key(key)
        out[i + 4] = b ^ (key & 0xFF)
    return bytes(out)


def parse_dtb(data: bytes) -> list:
    """Parse a decrypted .dtb's DataArrays as nested Python lists."""
    if len(data) < 7:
        raise ValueError("DTB data too short")
    pos = 1  # version byte

    def take(fmt: str):
        nonlocal pos
        size = struct.calcsize(fmt)
        if pos + size > len(data):
            raise ValueError("unexpected end of DTB")
        value = struct.unpack_from(fmt, data, pos)[0]
        pos += size
        return value

    def read_array():
        nonlocal pos
        count = take("<h")
        if count < 0:
            raise ValueError(f"negative DTB array count: {count}")
        take("<i")  # line number
        items = []
        for _ in range(count):
            kind = take("<i")
            if kind in BRACKETS:
                items.append(read_array())
            elif kind == FLOAT:
                items.append(take("<f"))
            elif kind in (INT, UNHANDLED, ELSE, ENDIF):
                items.append(take("<i"))
            else:
                length = take("<i")
                if length < 0 or pos + length > len(data):
                    raise ValueError(f"invalid DTB string length: {length}")
                items.append(data[pos:pos + length].decode("latin-1"))
                pos += length
        return items

    return read_array()


class DtbPrinter:
    """Re-emit a decrypted .dtb back into .dta-style text preserving node types."""

    def __init__(self, data: bytes):
        self.d = data
        self.pos = 1  # version byte

    def take(self, fmt: str):
        size = struct.calcsize(fmt)
        if self.pos + size > len(self.d):
            raise ValueError("unexpected end of DTB")
        value = struct.unpack_from(fmt, self.d, self.pos)[0]
        self.pos += size
        return value

    def text(self) -> str:
        length = self.take("<i")
        if length < 0 or self.pos + length > len(self.d):
            raise ValueError(f"invalid DTB string length: {length}")
        value = self.d[self.pos:self.pos + length].decode("latin-1")
        self.pos += length
        return value

    def node(self, depth: int) -> str:
        kind = self.take("<i")
        if kind == INT:
            return str(self.take("<i"))
        if kind == FLOAT:
            return repr(round(self.take("<f"), 6))
        if kind in BRACKETS:
            open_, close = BRACKETS[kind]
            return open_ + self.array(depth + 1) + close
        if kind in (UNHANDLED, ELSE, ENDIF):
            self.take("<i")
            return {UNHANDLED: "kDataUnhandled", ELSE: "#else", ENDIF: "#endif"}[kind]
        text = self.text()
        if kind == STRING:
            return '"' + text.replace('"', '\\"') + '"'
        if kind == VAR:
            return "$" + text
        if kind == SYMBOL:
            return text
        if kind in DIRECTIVES:
            return f"{DIRECTIVES[kind]} {text}"
        return f"<type 0x{kind:X}: {text}>"

    def array(self, depth: int) -> str:
        count = self.take("<h")
        self.take("<i")  # line number
        items = [self.node(depth) for _ in range(count)]
        flat = " ".join(items)
        return flat if len(flat) <= 100 else ("\n" + "  " * depth).join(items)

    def print(self) -> str:
        return self.array(0)
