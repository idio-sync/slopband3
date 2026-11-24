"""Old games' crowd audio for imported venues.

Rock Band 3 plays the crowd from the venue's own world dir (CrowdAudio::SetBank(mCurWorld)):
MoggClip loops named crowd_<level>.mogg and the reaction cues (crowd_upto_good, claps, win_5.cue,
bre_success.cue...) found by name. ObjectDir::FindObject looks at the dir's own objects first,
then its subdirs, so an imported venue gets its game's crowd by
  - attaching the old game's <class>_bank.milo (its reactions, under RB3's cue names) and, for
    theaters (RB3 has none), a dir of theater crowd loops as subdirs, and
  - renaming the host's own objects of those names (first letter -> 'z'), so lookups reach them.
Club and arena crowd loops are the same audio in all three games, so only theaters get loops.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import miloinfo  # noqa: E402
import samplecmp  # noqa: E402
import sfxgraft  # noqa: E402
import venuemap  # noqa: E402
from miloedit import Milo, bstr  # noqa: E402

LEVELS = ("intro", "danger", "poor", "norm", "good", "peak")
MARK = b"\xAD\xDE\xAD\xDE"


def bank_names(path):
    return set(samplecmp.objects(path))


def base_table(s, hdr):
    """[(name, offset of the name's first character)] in an embedded dir's object table."""
    r = miloinfo.R(s)
    r.p = hdr + 4
    r.s()
    r.s()
    r.u32()
    r.u32()
    out = []
    for _ in range(r.u32()):
        r.s()
        p = r.p
        nm = r.s()
        out.append((nm, p + 4))
    return out


def rename_objects(host, s, hdr, names):
    """Hide the host base dir's objects called `names` from lookups: first letter -> 'z'
    (same length, a one-byte edit, so blocks and table sizes stay as they are)."""
    done = []
    for nm, at in base_table(s, hdr):
        if nm in names and not nm.startswith("z"):
            host.splice(at, 1, b"z", expect=nm[:1].encode())
            done.append(nm)
    return done


def clamp_bank_pans(path):
    """An old bank's Sfx map pans past +-1 brought to +-1 in place (see sfxgraft.clamp_pans)."""
    m = Milo(path)
    s = m.stream()
    objs = samplecmp.objects(path)
    samples = [nm for nm, (t, _) in objs.items() if t == "SynthSample"]
    changed = 0
    for nm in samples:
        tag = bstr(nm)
        i = s.find(tag)
        while i != -1:
            p = i + len(tag) + 4
            pan = struct.unpack_from(">f", s, p)[0]
            if 1.0 < abs(pan) < 16.0:
                m.splice(p, 4, struct.pack(">f", 1.0 if pan > 0 else -1.0))
                changed += 1
            i = s.find(tag, i + 1)
    if changed:
        m.save(path)
    return changed


def host_clips(host_path):
    d = miloinfo.decompress(open(host_path, "rb").read())[1]
    n = struct.unpack_from(">I", d, 16)[0]
    tag = f"{d[20:20 + n].decode()}_base.milo".encode()
    hdr = d.find(tag, 0, 8192) + len(tag) + 2
    return {nm: d[st:en] for t, nm, st, en in venuemap.base_objects(d, hdr) if t == "MoggClip" and st is not None}


def clip_with(blob, new_path, mogg):
    """A host MoggClip (rev 2: Object, file path, volume, loop, loop points, embedded mogg as
    a big-endian size and the bytes) with another file's path and data."""
    r = miloinfo.R(blob)
    r.p = 4                      # MoggClip rev
    r.u32()                      # Object rev
    r.s()                        # type
    if blob[r.p]:
        raise ValueError("clip with props")
    r.p += 1
    r.s()                        # note
    path_at = r.p
    old_path = r.s()
    rest = blob[r.p:]
    size_at = len(rest) - 0
    # the embedded data is the tail: find its size field (BE u32 == bytes after it)
    for k in range(0, len(rest) - 4):
        if struct.unpack_from(">I", rest, k)[0] == len(rest) - k - 4:
            size_at = k
            break
    else:
        raise ValueError("no embedded mogg")
    out = blob[:path_at] + bstr(new_path) + rest[:size_at] + struct.pack(">I", len(mogg)) + mogg
    return out if out.endswith(MARK) else out + MARK


def build_loops(rb3_host, template_bank, streams_dir, cls, dir_name, out):
    """A dir of crowd_<level>.mogg MoggClips playing <streams_dir>/crowd_<cls>_<level>.mogg."""
    clips = host_clips(rb3_host)
    m, parts, _, _, _ = sfxgraft.load(template_bank)
    names = [f"crowd_{lv}.mogg" for lv in LEVELS]
    objs = []
    for lv, nm in zip(LEVELS, names):
        mogg = open(os.path.join(streams_dir, f"crowd_{cls}_{lv}.mogg"), "rb").read()
        objs.append(clip_with(clips[nm], f"../streams/crowd_{cls}_{lv}.mogg", mogg))
    head = parts[0]
    rev = head[:4]
    entries = [("MoggClip", nm) for nm in names]
    table = (rev + bstr("ObjectDir") + bstr(dir_name)
             + struct.pack(">II", 2 * (len(entries) + 1), sum(len(n) + 1 for n in names) + len(dir_name) + 1)
             + struct.pack(">I", len(entries)) + b"".join(bstr(t) + bstr(n) for t, n in entries))
    sfxgraft.save(m, [table, parts[1]] + objs, out)
    return names
