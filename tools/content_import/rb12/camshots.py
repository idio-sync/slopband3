"""Read and convert RB1/RB2 BandCamShots (BandCamShot rev 14/18, CamShot rev up to 38).

parse(blob) -> Shot with the fields RB3's camera choice needs and where they sit:
  props (bass_focus, drums_focus, guitar_focus, vocal_focus...), category (RB2: NORMAL, INTRO,
  WIN...), its bstr offset, flags and their offset.
The layout follows RB3's own loaders for these old revisions (CamShot::Load, CamShotFrame::Load,
LoadSubPart, LoadDrawables in world/CameraShot.cpp; BandCamShot::Load): RB3 reads them fine,
it just files them under RB2's categories with RB2's flags, so RB3's director never picks them.
"""
import struct

FOCUS = (("bass_focus", "b"), ("drums_focus", "d"), ("guitar_focus", "g"), ("vocal_focus", "v"))


class R:
    def __init__(self, b, p=0):
        self.b, self.p = b, p

    def u32(self):
        v = struct.unpack_from(">I", self.b, self.p)[0]
        self.p += 4
        return v

    def u16(self):
        v = struct.unpack_from(">H", self.b, self.p)[0]
        self.p += 2
        return v

    def f(self):
        self.p += 4

    def byte(self):
        v = self.b[self.p]
        self.p += 1
        return v

    def s(self):
        n = self.u32()
        if n > 4096:
            raise ValueError(f"string length {n} at {self.p - 4}")
        v = self.b[self.p:self.p + n].decode("latin-1")
        self.p += n
        return v


def data_array(r):
    """A binary DataArray -> list of python values (nested lists for arrays)."""
    size = r.u16()
    r.u16()          # line
    r.u16()          # deprecated id
    out = []
    for _ in range(size):
        t = r.u32()
        if t in (0, 1, 6, 7, 8, 9):          # int, float, unhandled, ifdef/else/endif
            out.append(struct.unpack_from(">i", r.b, r.p)[0] if t == 0 else r.b[r.p:r.p + 4])
            r.p += 4
        elif t in (2, 4, 5, 0x12, 0x20, 0x21, 0x22, 0x23, 0x24):   # var, object, symbol, string...
            out.append(r.s())
        elif t in (0x10, 0x11, 0x13):        # array, command, property
            out.append(data_array(r))
        else:
            raise ValueError(f"DataArray node type {t:#x}")
    return out


class Shot:
    pass


def sub_part(r, rev, out=None):
    if rev < 0x2B:
        r.u32()
    name, part = r.s(), r.s()
    if out is not None and name:
        out.append((name, part))


def drawables(r):
    for _ in range(r.u32()):
        r.s()


def parse(blob):
    r = R(blob)
    sh = Shot()
    sh.bcs_rev = r.u32()
    if sh.bcs_rev <= 4:
        raise ValueError("BandCamShot rev <= 4 (CamShot after the targets) not handled")
    rev = sh.rev = r.u32()
    if not 0x0C < rev <= 0x26:
        raise ValueError(f"CamShot rev {rev} not handled")
    # Object (rev 2): type, props, note
    if r.u32() != 2:
        raise ValueError("object rev")
    sh.type = r.s()
    sh.props = {}
    if r.byte():
        arr = data_array(r)
        for k in range(0, len(arr) - 1, 2):
            sh.props[arr[k]] = arr[k + 1]
    note = r.u32()
    r.p += note
    # RndAnimatable
    arev = r.u32()
    if arev > 1:
        r.f()
    if arev > 3:
        r.u32()
    elif arev > 2:
        r.byte()
    # keyframes
    sh.subparts = []
    sh.frames_at = []
    for _ in range(r.u32()):
        sh.frames_at.append(r.p)
        r.f(); r.f(); r.f()                 # duration, blend, blend ease
        if rev > 0x2D:
            r.u32()
        r.f()                               # fov
        r.p += 48                           # world offset
        r.p += 8                            # screen offset
        r.f()                               # blur depth
        if rev < 0x17:
            r.u32()
        if rev > 0x17:
            r.f()
        if rev > 0x1C:
            r.f()
        if rev > 0x14:
            r.f()
        if rev < 0x17:
            r.u32()
        for _ in range(r.u32()):            # targets
            sub_part(r, rev, sh.subparts)
        if rev > 0x1A:
            sub_part(r, rev, sh.subparts)   # focus target
        sub_part(r, rev, sh.subparts)       # parent
        r.byte()                            # use parent notation
        if rev > 0x11:
            r.f(); r.f(); r.p += 8
        if rev > 0x15:
            r.f()
    r.byte()                                # looping
    if rev > 0x1E:
        r.u32()
    if rev < 0x28:
        r.f()
    r.f(); r.f()                            # near, far
    r.byte()                                # depth of field
    r.f(); r.f()                            # filter, clamp height
    r.s()                                   # path
    if 2 <= rev <= 44:
        r.f()
    sh.category_at = r.p
    sh.category = r.s()
    if rev < 0x26:
        r.f()
    if rev > 0x22:
        r.u32()                             # platform only
    elif rev > 0x21:
        r.u32()
    if 5 <= rev <= 41:
        pairs = r.u32()                     # crowd cache pairs
        r.p += 8 * pairs
    if 8 <= rev <= 41:
        r.u32()
    if rev > 5:
        drawables(r)                        # hide list (and show list from 0x30)
    if rev > 0x1B:
        drawables(r)
    if 0xB < rev < 0x2A:
        r.s()                               # crowd
    if 33 <= rev <= 41:
        r.u32()
    if rev == 0xE:
        r.p += 12
    if rev in (16, 17):
        r.p += 8
    if 0x10 < rev < 0x12:
        r.p += 8
    if rev > 0x13:
        r.s()                               # glow spot
    if rev > 0x1D:
        drawables(r)                        # draw overrides
    if rev > 0x1F:
        drawables(r)                        # post-proc overrides
    if rev > 0x23:
        r.byte()
    if rev <= 0x24:
        raise ValueError("no flags before CamShot rev 37")
    sh.flags_at = r.p
    sh.flags = r.u32()
    # BandCamShot's own part (rev 18): the characters it places, each with a teleport byte
    sh.teleport_at = []
    if sh.bcs_rev == 18:
        for _ in range(r.u32()):
            r.s()                               # target (player_bass0...)
            sh.teleport_at.append(r.p)
            r.p += 1 + 48                       # teleport, transform
            r.s()                               # anim group
            r.p += 1 + 5 + 4                    # return; old bool + int; fast forward
            r.s()                               # forward event
            r.p += 1 + 2                        # self shadow, two flags
            for _ in range(4):
                r.s()                           # old symbols (rev 8..28)
            r.s()                               # env override
            r.p += 1                            # old bool (rev 17..28)
    return sh


# RB2's flags: kBCSBDistNull 4, Near 8, Far 16, Closeup 32, Behind 64, OneTimePlayed 128,
# BreakNextShot 0x8000. RB3 keeps gender (1, 2), attitudes (0x100-0x800) and facing
# (0x1000-0x4000) where RB2 had them; it reads 0x8000-0x80000 as focus bits and
# 0x100000/0x200000/0x400000 as the band layouts a shot suits (coop_bg, coop_bk, coop_gk):
# BandDirector disables a shot without its layout's bit.
DIST = {8: "near", 16: "far", 32: "closeup", 64: "behind"}
RB3_FOCUS = {"b": 0x8000, "d": 0x10000, "g": 0x20000, "v": 0x40000}
ALL_LAYOUTS = 0x700000
KEEP = 0x1 | 0x2 | 0xF00 | 0x7000
# the pairs RB3 has categories for, in its spelling
PAIRS = {"bd": "bd", "bg": "bg", "bv": "bv", "dg": "dg", "dv": "dv", "gv": "gv"}


def who(sh):
    f = "".join(c for p, c in FOCUS if sh.props.get(p))
    if f in ("", "bdgv"):
        return "all"
    if f == "bgv":
        return "front"
    if len(f) == 1:
        return f
    if f in PAIRS:
        return PAIRS[f]
    return "all" if "d" in f else "front"


def rb3_category(sh, blob):
    """RB2's NORMAL shot as RB3's coop_<who>_<distance> (RB2's director filed them by focus and
    distance flag: far = everyone, near/behind/closeup by who's in focus)."""
    if sh.category != "NORMAL":
        return None
    dist = next((v for k, v in DIST.items() if sh.flags & k), "near")
    w = who(sh)
    if dist == "far":
        return "coop_all_far"
    if dist == "closeup":
        if w == "v":
            return "coop_v_closeup"
        if w in ("b", "d", "g"):
            return f"coop_{w}_closeup_" + ("head" if b"bone_head" in blob else "hand")
        dist = "near"
    return f"coop_{w}_{dist}"


# RB2 bones RB3's characters (and world_chars.milo's TransProxies) don't have -> the nearest
# one they do. A shot aimed at a bone that resolves to nothing left RB3's camera stuck for the
# rest of the song (every later shot drew from the same spot).
BONES = {"bone_guitar_lh_mod.mesh": "bone_hand_left.mesh", "bone_guitar_rh_mod.mesh": "bone_hand_right.mesh",
         "bone_head-scale.mesh": "bone_head.mesh", "exo_neck.mesh": "bone_neck.mesh",
         "bone_guitar.mesh": "bone_target_strum.mesh"}
# world_chars.milo's proxies: <player>_<bone>.tp (<player>_base.tp for the character itself)
PROXIES = {
    "player_bass0": {"base", "bone_chin", "bone_hand_left", "bone_hand_right", "bone_head", "bone_neck",
                     "bone_nose", "bone_pelvis", "bone_target_strum", "spot_navel", "spot_neck"},
    "player_drum0": {"base", "bone_L-hand", "bone_L-knee", "bone_L-ringfinger01", "bone_R-hand", "bone_R-stick",
                     "bone_R-toe", "bone_head", "bone_neck", "bone_pelvis", "spot_navel", "spot_neck"},
    "player_guitar0": {"base", "bone_hand_left", "bone_hand_right", "bone_head", "bone_neck", "bone_pelvis",
                       "bone_target_strum", "spot_navel", "spot_neck"},
    "player_vocals0": {"base", "bone_L-hand", "bone_L-ringfinger01", "bone_R-hand", "bone_forehead", "bone_head",
                       "bone_neck", "bone_pelvis", "spot_navel", "spot_neck"},
}


def targets_ok(sh, set_objects=()):
    """Every keyframe target, focus target and parent resolves in RB3: a band member's bone RB3's
    proxies have (after BONES), or an object of the shot's own set."""
    for name, part in sh.subparts:
        part = BONES.get(part, part)
        if name in PROXIES:
            if (part.split(".")[0] or "base") not in PROXIES[name]:
                return False
        elif name not in set_objects or part:
            return False
    return True


def rb3_flags(sh):
    f = sh.flags & KEEP
    for p, c in FOCUS:
        if sh.props.get(p):
            f |= RB3_FOCUS[c]
    return f | ALL_LAYOUTS
