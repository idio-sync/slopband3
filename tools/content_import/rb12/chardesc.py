"""Read and write Rock Band 3 BandCharDesc saves (rev 0x11), as prefab characters are stored.

Layout (BandCharDesc::Save, system/bandobj/BandCharDesc.cpp):
  u32 rev 0x11; Hmx::Object (u32 rev 2, type symbol, props byte 0, note string);
  prefab symbol; gender symbol; skin color int;
  head: hide bool(byte), eye color int, shape int, chin int, chin width f, chin height f,
        jaw width f, jaw height f, nose int, nose width f, nose height f, eye int,
        eye separation f, eye height f, eye rotation f, mouth int, mouth width f,
        mouth height f, brow separation f, brow height f;
  outfit: 12 pieces (eyebrows earrings facehair glasses hair piercings feet hands legs rings
          torso wrist), each name symbol + 3 color bytes;
  height f, weight f, muscle f;
  instruments: 5 pieces (guitar bass drum mic keyboard), same piece layout;
  patches: u32 count + each (texture int, category int, mesh symbol, uv 2f, rotation f, scale 2f).
Big-endian.
"""
import struct

OUTFIT = ("eyebrows", "earrings", "facehair", "glasses", "hair", "piercings", "feet", "hands",
          "legs", "rings", "torso", "wrist")
INSTRUMENTS = ("guitar", "bass", "drum", "mic", "keyboard")
HEAD = (("hide", "?"), ("eye_color", "i"), ("shape", "i"), ("chin", "i"), ("chin_width", "f"),
        ("chin_height", "f"), ("jaw_width", "f"), ("jaw_height", "f"), ("nose", "i"),
        ("nose_width", "f"), ("nose_height", "f"), ("eye", "i"), ("eye_separation", "f"),
        ("eye_height", "f"), ("eye_rotation", "f"), ("mouth", "i"), ("mouth_width", "f"),
        ("mouth_height", "f"), ("brow_separation", "f"), ("brow_height", "f"))


class Reader:
    def __init__(self, b, p=0):
        self.b, self.p = b, p

    def u32(self):
        v = struct.unpack_from(">I", self.b, self.p)[0]
        self.p += 4
        return v

    def i32(self):
        v = struct.unpack_from(">i", self.b, self.p)[0]
        self.p += 4
        return v

    def f(self):
        v = struct.unpack_from(">f", self.b, self.p)[0]
        self.p += 4
        return v

    def byte(self):
        v = self.b[self.p]
        self.p += 1
        return v

    def s(self):
        n = self.u32()
        v = self.b[self.p:self.p + n].decode("latin-1")
        self.p += n
        return v


def read(b, p=0):
    r = Reader(b, p)
    d = {"rev": r.u32()}
    d["object_rev"] = r.u32()
    d["type"] = r.s()
    d["props"] = r.byte()
    d["note"] = r.s()
    d["prefab"] = r.s()
    d["gender"] = r.s()
    d["skin_color"] = r.i32()
    head = {}
    for name, kind in HEAD:
        head[name] = bool(r.byte()) if kind == "?" else (r.i32() if kind == "i" else r.f())
    d["head"] = head
    d["outfit"] = {k: (r.s(), [r.byte(), r.byte(), r.byte()]) for k in OUTFIT}
    d["height"], d["weight"], d["muscle"] = r.f(), r.f(), r.f()
    d["instruments"] = {k: (r.s(), [r.byte(), r.byte(), r.byte()]) for k in INSTRUMENTS}
    patches = []
    for _ in range(r.u32()):
        patches.append((r.i32(), r.i32(), r.s(), (r.f(), r.f()), r.f(), (r.f(), r.f())))
    d["patches"] = patches
    d["end"] = r.p
    return d


def bstr(s):
    s = s.encode("latin-1")
    return struct.pack(">I", len(s)) + s


def write(d):
    out = struct.pack(">II", 0x11, 2) + bstr(d.get("type", "")) + bytes([0]) + bstr(d.get("note", ""))
    out += bstr(d["prefab"]) + bstr(d["gender"]) + struct.pack(">i", d["skin_color"])
    for name, kind in HEAD:
        v = d["head"][name]
        out += bytes([1 if v else 0]) if kind == "?" else struct.pack(">i" if kind == "i" else ">f", v)
    for k in OUTFIT:
        name, colors = d["outfit"][k]
        out += bstr(name) + bytes(colors[:3])
    out += struct.pack(">fff", d["height"], d["weight"], d["muscle"])
    for k in INSTRUMENTS:
        name, colors = d["instruments"][k]
        out += bstr(name) + bytes(colors[:3])
    out += struct.pack(">I", len(d.get("patches", [])))
    for tex, cat, mesh, uv, rot, scale in d.get("patches", []):
        out += struct.pack(">ii", tex, cat) + bstr(mesh) + struct.pack(">fffff", *uv, rot, *scale)
    return out
