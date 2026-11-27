"""Host camera shots that put the camera inside or behind an imported old set: switched off.

The grafted venues keep the RB3 host's BandCamShots, which were framed for the host's own room.
In a few venues one of them lands inside or behind the old set's walls and shows a solid colour
or black for as long as it lasts. Those shots are listed per venue in DISABLE (found with
camfix/camsession.py + camscan.py: the shot active on each flat/black frame, then forced to confirm).

disable(host, stream, objs, names) renames each listed shot's category (first letter -> 'z', the
same same-length edit shotsfile.hide_host_categories makes), so RB3's director never files the
shot under a category it asks for and never picks it. The shot itself stays in the file
(nothing else changes size or order).

usage: shotfix.py <host .milo_xbox> [shot ...]   lists the base scene's shots and categories
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from miloedit import bstr  # noqa: E402

# venue -> host shots to switch off (names as in the host's base scene). Found 2026-11-23 by forcing
# every gameplay shot of the host in the venue and in the RB3 host itself (camfix/compare.py): these
# show a solid colour / black frame in the import but the band in the host.
# arena_01's low front-of-stage shots look into the theaters' stage front (black) in every theater
# tested; theater_04_rb2's behind-the-drummer shots sit inside its back curtain (solid maroon);
# theater_01_rb2's inside its set wall (flat yellow-green / red); big_club_12_rb1's inside RB1's walls.
# theater_04_rb2's coop_bs_d_n20 starts on the drummer, then moves into the curtain.
# A category left with no shot (keys shots in the theaters) is fine: the director skips that cut.
THEATER_FRONT = (
    "coop_fs_all_b02.shot", "coop_fs_all_b04.shot", "coop_fs_all_n04.shot", "coop_fs_all_n10.shot",
    "coop_fs_all_n15.shot", "coop_fs_front_b03.shot", "coop_fs_front_n10.shot",
    "coop_fs_front_n15.shot", "coop_fs_gv_n22.shot", "coop_fs_gv_n22_ps3.shot",
    "coop_fs_k_b00.shot", "coop_fs_k_b01.shot", "coop_fs_k_cg00.shot", "coop_fs_k_cg01.shot",
    "coop_fs_k_ch00.shot", "coop_fs_k_ch01.shot", "coop_fs_k_n00.shot", "coop_fs_k_n01.shot",
    "coop_fs_k_n02.shot", "coop_fs_k_n03.shot", "coop_fs_k_n04.shot",
    "coop_bs_d_n01.shot", "coop_bs_d_n20.shot",   # behind the drummer, into the theater's stage front
)
DISABLE = {
    "theater_01_rb2": THEATER_FRONT + (
    "coop_bs_d_ch.shot", "coop_bs_d_ch01.shot", "coop_bs_d_n05.shot", "coop_bs_d_n10.shot",
    "coop_fs_bv_b01.shot", "coop_fs_g_n10.shot", "coop_z06.shot", "coop_bs_d_n15_arena01.shot",
    ),
    "theater_03_rb1": THEATER_FRONT + ("coop_fs_front_b07.shot",),
    "theater_03_rb2": THEATER_FRONT + ("coop_fs_front_b07.shot",),
    "theater_04_rb2": THEATER_FRONT + (
    "coop_bs_d_ch.shot", "coop_bs_d_ch01.shot", "coop_bs_d_n05.shot", "coop_bs_d_n07.shot",
    "coop_bs_d_n10.shot", "coop_bs_d_n13.shot", "coop_bs_d_n21.shot",
    "coop_bs_d_n24.shot", "coop_fs_bv_b01.shot", "coop_fs_g_ch01.shot", "coop_fs_g_n09.shot",
    "coop_fs_g_n10.shot", "coop_MissingCamshot.shot", "coop_MissingCamshot01.shot",
    "coop_z03.shot", "coop_z05.shot", "coop_z06.shot",
    ),
    "big_club_12_rb1": (
    "coop_bg_n01.shot", "coop_bigclub_bg.shot", "coop_bigclub_bk_bv_b01.shot",
    "coop_bigclub_d01.shot", "coop_bigclub_d02.shot", "coop_bigclub_g.shot", "coop_bk_b.shot",
    "coop_bk_b01.shot", "coop_bk_b_b00.shot", "coop_bk_b_b01.shot", "coop_bk_b_cg00.shot",
    "coop_bk_b_cg01.shot", "coop_bk_b_ch00.shot", "coop_bk_b_ch01.shot", "coop_bk_b_n00.shot",
    "coop_bk_b_n01.shot", "coop_bk_bd_n01.shot", "coop_bk_bv_b00.shot", "coop_bk_bv_b01.shot",
    "coop_bk_bv_n.shot", "coop_v_n13.shot",
    ),
}

# The other 16 theaters (2026-11-23, same forced-shot pass, camfix/compare16.py + ex_<venue>.png):
# the shared front/behind-stage list plus each one's own shots that show no band member there
# (black / solid curtain or wall) where arena_01 shows the band.
THEATER_EXTRA = {
    "theater_01_rb1": (
        "coop_fs_b_c02.shot", "coop_fs_b_n03.shot", "coop_fs_g_n09.shot",
    ),
    "theater_02_rb1": (
        "coop_bs_d_c02.shot", "coop_bs_d_n11.shot", "coop_bs_d_n15.shot", "coop_bs_d_n22.shot",
        "coop_bs_d_n24.shot", "coop_fs_all_n14.shot", "coop_fs_b_n03.shot", "coop_fs_front_b07.shot",
        "coop_fs_front_n01.shot", "coop_fs_g_n10.shot", "coop_fs_g_n16.shot", "coop_fs_kg_n00.shot",
        "coop_MissingCamshot.shot", "coop_z06.shot",
        "coop_bs_d_n05.shot", "coop_bs_d_n21.shot",   # drift into the set mid-shot (v6 song check)
        "coop_bs_d_n07.shot",   # drifts into the set mid-shot (3-frame forced check)
    ),
    "theater_02_rb2": (
        "coop_bs_d_c02.shot", "coop_bs_d_n11.shot", "coop_bs_d_n15.shot", "coop_bs_d_n22.shot",
        "coop_bs_d_n24.shot", "coop_fs_all_n14.shot", "coop_fs_b_n01.shot", "coop_fs_b_n03.shot",
        "coop_fs_front_b07.shot", "coop_fs_front_n01.shot", "coop_fs_kg_n00.shot",
        "coop_MissingCamshot.shot", "coop_z06.shot",
        "coop_bs_d_n05.shot", "coop_bs_d_n21.shot",   # drift into the set mid-shot (v6 song check)
        "coop_bs_d_n07.shot",   # drifts into the set mid-shot (3-frame forced check)
    ),
    "theater_04_rb1": (
        "coop_bs_d_ch.shot", "coop_bs_d_ch01.shot", "coop_bs_d_n05.shot", "coop_bs_d_n07.shot",
        "coop_bs_d_n10.shot", "coop_bs_d_n13.shot", "coop_bs_d_n21.shot", "coop_fs_b_n03.shot",
        "coop_fs_bv_b01.shot", "coop_fs_g_n09.shot", "coop_MissingCamshot01.shot", "coop_z03.shot",
        "coop_z05.shot",
    ),
    "theater_05_rb1": (
        "coop_bs_d_n11.shot", "coop_fs_g_n16.shot", "coop_fs_g_n16_ps3.shot", "coop_fs_g_n21.shot",
        "coop_MissingCamshot.shot", "coop_z05.shot",
        "coop_bs_d_n17.shot",   # drift into the set mid-shot (v6 song check)
    ),
    "theater_05_rb2": (
        "coop_bs_d_ch.shot", "coop_bs_d_n11.shot", "coop_bs_d_n21.shot", "coop_fs_b_c.shot",
        "coop_fs_b_n03.shot", "coop_fs_front_n01.shot", "coop_fs_g_n16.shot", "coop_fs_g_n16_ps3.shot",
        "coop_fs_g_n21.shot", "coop_MissingCamshot.shot", "coop_MissingCamshot01.shot", "coop_z05.shot",
        "coop_z06.shot",
    ),
    "theater_06_rb1": (
        "coop_bs_d_n11.shot", "coop_fs_b_n01.shot", "coop_fs_b_n03.shot", "coop_fs_g_n16.shot",
        "coop_MissingCamshot.shot", "coop_MissingCamshot01.shot",
        "coop_bs_d_n13.shot",   # drift into the set mid-shot (v6 song check)
    ),
    "theater_06_rb2": (
        "coop_fs_g_n09.shot", "coop_fs_g_n16.shot", "coop_fs_g_n18.shot", "coop_fs_g_n21.shot",
        "coop_MissingCamshot.shot", "coop_MissingCamshot01.shot",
    ),
    "theater_07_rb1": (
        "coop_bs_d_ch01.shot", "coop_bs_d_n07.shot", "coop_bs_d_n13.shot", "coop_bs_d_n15.shot",
        "coop_bs_d_n21.shot", "coop_fs_b_c02.shot", "coop_fs_front_n01.shot", "coop_fs_g_n16.shot",
        "coop_fs_g_n16_ps3.shot", "coop_fs_g_n18.shot", "coop_fs_g_n21.shot", "coop_fs_kv_b01.shot",
        "coop_MissingCamshot.shot", "coop_MissingCamshot01.shot", "coop_z03.shot", "coop_z05.shot",
    ),
    "theater_07_rb2": (
        "coop_bs_d_ch.shot", "coop_bs_d_ch01.shot", "coop_bs_d_n07.shot", "coop_bs_d_n13.shot",
        "coop_bs_d_n15.shot", "coop_bs_d_n21.shot", "coop_fs_all_n06.shot", "coop_fs_b_c02.shot",
        "coop_fs_bg_n02.shot", "coop_fs_front_n01.shot", "coop_fs_g_n10.shot", "coop_fs_g_n16.shot",
        "coop_fs_g_n16_ps3.shot", "coop_fs_g_n18.shot", "coop_fs_g_n21.shot", "coop_fs_gv_bpl01.shot",
        "coop_fs_kv_b01.shot", "coop_MissingCamshot.shot", "coop_MissingCamshot01.shot",
        "coop_z03.shot", "coop_z05.shot",
    ),
    "theater_08_rb1": (
        "coop_bs_d_c.shot", "coop_bs_d_n13.shot", "coop_fs_all_n06.shot", "coop_fs_b_c02.shot",
        "coop_fs_b_n03.shot", "coop_fs_front_b07.shot", "coop_z03.shot",
        "coop_bs_d_n10.shot",   # drifts into the set mid-shot (3-frame forced check)
    ),
    "theater_08_rb2": (
        "coop_bs_d_c.shot", "coop_fs_all_n06.shot", "coop_fs_b_c02.shot", "coop_fs_b_n03.shot",
        "coop_fs_front_b07.shot", "coop_MissingCamshot.shot", "coop_z03.shot", "coop_z06.shot",
    ),
    "theater_09_rb1": (
        "coop_bs_d_c.shot", "coop_bs_d_ch.shot", "coop_bs_d_ch01.shot", "coop_bs_d_n05.shot",
        "coop_bs_d_n07.shot", "coop_bs_d_n10.shot", "coop_bs_d_n11.shot", "coop_bs_d_n13.shot",
        "coop_bs_d_n15.shot", "coop_bs_d_n15_arena01.shot", "coop_bs_d_n17.shot", "coop_bs_d_n21.shot",
        "coop_bs_d_n24.shot", "coop_bs_dv_pr.shot", "coop_fs_all_n06.shot", "coop_fs_all_n14.shot",
        "coop_fs_b_c.shot", "coop_fs_b_n01.shot", "coop_fs_b_n10.shot", "coop_fs_b_n10_ps3.shot",
        "coop_fs_b_n12.shot", "coop_fs_bv_n03.shot", "coop_fs_g_n09.shot", "coop_fs_g_n11.shot",
        "coop_fs_g_n16_ps3.shot", "coop_fs_gv_bpl01.shot", "coop_fs_gv_n03.shot", "coop_z05.shot",
    ),
    "theater_09_rb2": (
        "coop_bs_d_c.shot", "coop_bs_d_ch.shot", "coop_bs_d_ch01.shot", "coop_bs_d_n05.shot",
        "coop_bs_d_n07.shot", "coop_bs_d_n10.shot", "coop_bs_d_n11.shot", "coop_bs_d_n13.shot",
        "coop_bs_d_n15.shot", "coop_bs_d_n17.shot", "coop_bs_d_n21.shot", "coop_bs_d_n24.shot",
        "coop_bs_dv_pr.shot", "coop_fs_b_n01.shot", "coop_fs_bg_n02.shot", "coop_fs_bv_n03.shot",
        "coop_fs_g_n16.shot", "coop_fs_gv_bpl01.shot", "coop_MissingCamshot.shot",
        "coop_MissingCamshot01.shot", "coop_z05.shot", "coop_z06.shot",
    ),
    "theater_10_rb2": (
        "coop_bs_d_ch01.shot",
    ),
    "theater_11_rb2": (
        "coop_bs_d_n07.shot", "coop_bs_d_n13.shot", "coop_bs_d_n21.shot", "coop_fs_b_n01.shot",
        "coop_fs_b_n03.shot", "coop_fs_g_n09.shot", "coop_fs_g_n21.shot", "coop_fs_gv_bpl01.shot",
        "coop_fs_bg_n07.shot",   # drift into the set mid-shot (v6 song check)
        "coop_bs_d_ch01.shot",   # drifts into the set mid-shot (3-frame forced check)
    ),
}
for _v, _x in THEATER_EXTRA.items():
    DISABLE[_v] = THEATER_FRONT + _x

# The other 76 clubs/arenas (2026-11-23, camfix/cc: forced pass of every gameplay shot of the host,
# re-forced in the same order as the RB3 host control so both share the song's lighting, then a
# 3-frame pass): only these show no band member (wall / solid colour / black) in repeated captures
# where the host shows the band. The other 67 are clean.
CLUB_ARENA = {
    "small_club_07_rb1": ("coop_all_b01.shot",),   # dark brown wall
    "small_club_07_rb2": ("coop_all_b01.shot",),
    # big_club_08_rb1 also shows ~0.7 s of the set's wall while the camera blends INTO
    # coop_bigclub_g01 / coop_bigclub_d06 at full speed; both shots themselves show the band, so
    # they stay on (switching off one blend target just moves the problem).
    "big_club_08_rb1": ("coop_bv_n02.shot", "coop_dg_n01.shot", "coop_dg_n02.shot", "coop_g_n01.shot"),
    "arena_01_rb1": ("coop_z06.shot",),
    "arena_07_rb1": ("coop_arena_z06.shot", "coop_bs_d_n09.shot"),   # bs_d: drifts into the set
    "arena_07_rb2": ("coop_arena_z06.shot", "coop_bs_d_n07.shot"),
    "arena_08_rb1": ("coop_fs_all_b00.shot", "coop_bs_d_n18.shot"),  # solid dark green
    "arena_08_rb2": ("coop_fs_all_b00.shot", "coop_bs_d_n18.shot"),
    "arena_09_rb2": ("coop_fs_front_b08.shot", "coop_bs_d_n08.shot"),
}
DISABLE.update(CLUB_ARENA)

# RB3's shot categories start with one of these (BandDirector / BandCamShot categories)
CAT = re.compile(rb"(coop|directed|area|dircut|intro|outro|win|lose|stagedive|crowd_surf|shot_5|bftb|solo|world)"
                 rb"[a-z0-9_]*$")


def strings(blob):
    """Every plausible bstr in the blob: (offset, text)."""
    out = []
    for p in range(0, len(blob) - 4):
        n = struct.unpack_from(">I", blob, p)[0]
        if 3 <= n <= 64 and p + 4 + n <= len(blob):
            t = blob[p + 4:p + 4 + n]
            if re.fullmatch(rb"[A-Za-z0-9_.\-]+", t):
                out.append((p, t))
    return out


def category(blob):
    """(offset of the category's bstr, text): the shot's one string that reads as a category."""
    found = [(p, t) for p, t in strings(blob) if CAT.match(t) and b"player_" not in t]
    if len(found) != 1:
        raise ValueError(f"category not unique: {[t for _, t in found]}")
    return found[0]


def host_shots(s, objs):
    return {nm: (st, en) for t, nm, st, en in objs if t == "BandCamShot" and st is not None}


def disable(host, s, objs, names):
    shots = host_shots(s, objs)
    done = []
    for nm in names:
        if nm not in shots:
            raise ValueError(f"host has no shot {nm}")
        st, en = shots[nm]
        p, cat = category(s[st:en])
        host.splice(st + p + 4, 1, b"z", expect=cat[:1])
        done.append((nm, cat.decode()))
    return done


def main():
    import struct as _s
    import venuemap
    from miloedit import Milo
    m = Milo(sys.argv[1])
    s = m.stream()
    nl = _s.unpack_from(">I", s, 16)[0]
    old = s[20:20 + nl].decode()
    tag = f"{old}_base.milo".encode()
    i = s.find(tag, 0, 8192)
    objs = venuemap.base_objects(s, i + len(tag) + 2)
    shots = host_shots(s, objs)
    for nm in sys.argv[2:] or sorted(shots):
        st, en = shots[nm]
        try:
            print(nm, category(s[st:en])[1].decode())
        except ValueError as e:
            print(nm, "?", e)


if __name__ == "__main__":
    main()
