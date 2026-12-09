"""A converted character milo (glTFMilo output, Mesh rev 37/38) as arrays, skinned the way
the game skins it.

Per mesh (milo.read_mesh_rb3): vertices in mesh space, up to 4 (bone slot, weight) pairs per
vertex, the mesh's bone list with each bone's offset. glTFMilo writes offset = mesh world @
inverse(bone bind world). The game's linear blend skinning, per vertex:
    p_world = sum_k w_k * [p, 1] @ S[slot_k],   S[slot] = offset[slot] @ bone world (posed)
(normals with the 3x3 part). At the bind, S = mesh world and the vertex lands where it was
authored.
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from rb3clip import milo  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import rb_imports  # noqa: E402  (tools/rb_imports.py: the RB_IMPORTS folder)

DROPINS = {
    "gh2": rb_imports.path(r"gh2-work\dropin"),
    "gh3": rb_imports.path(r"gh3-work\dropin"),
}
GEN = os.path.join("game", "char", "main", "custom", "characters", "gen")


def roster(dropins=None):
    """[(game, prefab, milo path, description path)] for every converted character (in
    `dropins`, {game: drop-in folder}, default DROPINS)."""
    out = []
    for game, root in (dropins or DROPINS).items():
        gen = os.path.join(root, GEN)
        if not os.path.isdir(gen):
            continue
        for f in sorted(os.listdir(gen)):
            if f.endswith(".milo_xbox") and f.startswith("prefab_"):
                pre = f[:-len(".milo_xbox")]
                out.append((game, pre, os.path.join(gen, f), os.path.join(gen, pre)))
    return out


def gender_of(desc_path):
    """The BandCharDesc's gender symbol (gh2_meta.chardesc writes it after the prefab name)."""
    try:
        with open(desc_path, "rb") as f:
            b = f.read()
    except OSError:
        return "male"
    return "female" if b"\x00\x00\x00\x06female" in b else "male"


class Mesh:
    def __init__(self, name, m):
        self.name = name
        self.raw = m
        self.world = m["world"]
        self.pos = m["pos"]
        self.normal = m["normal"]
        self.tangent = m.get("tangent")
        self.uv = m["uv"]
        self.color = m.get("color")
        self.faces = m["faces"]
        self.bones = [b for b, _ in m["bones"]]
        self.offsets = np.stack([o for _, o in m["bones"]]) if m["bones"] else np.zeros((0, 4, 4))
        self.weights = m["weights"]
        self.slots = np.minimum(m["bone_idx"], max(len(self.bones) - 1, 0))
        self.bad_slots = int((m["bone_idx"][m["weights"] > 1e-4] >= len(self.bones)).sum())
        self.mat = m["mat"]
        self.showing = m.get("showing", True)

    extras = {}     # the milo's own Trans (joints RB3 doesn't have): name -> (local, parent)

    def extra_world(self, b, worlds):
        """A joint of the milo's own (e.g. the bone_hair_* strands of --hair physics) carried
        rigidly by its parent at its local: the hair as if it didn't simulate."""
        local, parent = self.extras[b]
        if parent in worlds:
            return local @ worlds[parent]
        if parent in self.extras:
            return local @ self.extra_world(parent, worlds)
        return None

    def skin_mats(self, worlds):
        """S per bone slot for the given bone worlds (missing bones: the milo's own joints on
        their parents, else their bind)."""
        S = np.empty((len(self.bones), 4, 4))
        for k, b in enumerate(self.bones):
            w = worlds.get(b)
            if w is None and b in self.extras:
                w = self.extra_world(b, worlds)
            S[k] = self.offsets[k] @ w if w is not None else self.world
        return S

    def skin(self, worlds, S=None):
        if S is None:
            S = self.skin_mats(worlds)
        if len(self.bones) == 0:
            p4 = np.c_[self.pos, np.ones(len(self.pos))] @ self.world
            return p4[:, :3], self.normal @ self.world[:3, :3]
        M = np.einsum("vk,vkij->vij", self.weights, S[self.slots])
        p = np.einsum("vi,vij->vj", np.c_[self.pos, np.ones(len(self.pos))], M)[:, :3]
        n = np.einsum("vi,vij->vj", self.normal, M[:, :3, :3])
        return p, n

    def dominant(self):
        """Per vertex: the slot with the largest weight."""
        return self.slots[np.arange(len(self.pos)), np.argmax(self.weights, axis=1)]

    def bind_worlds(self):
        return {b: np.linalg.inv(self.offsets[k]) @ self.world for k, b in enumerate(self.bones)}


class Character:
    def __init__(self, path, game=None, prefab=None, desc=None):
        self.path = path
        self.prefab = prefab or os.path.basename(path).rsplit(".", 1)[0]
        self.game = game or ("gh3" if "gh3" in self.prefab else "gh2")
        desc = desc if desc is not None else path.rsplit(".", 1)[0]
        self.gender = gender_of(desc)
        self.dir = milo.MiloDir(path)
        self.meshes = [Mesh(nm, self.dir.get(nm)) for nm in self.dir.names("Mesh")]
        extras = {}
        for nm in self.dir.names("Trans"):
            t = self.dir.get(nm)
            extras[nm] = (t["local"], t.get("parent", ""))
        for m in self.meshes:
            m.extras = extras
        self.mats = {}
        for nm in self.dir.names("Mat"):
            try:
                self.mats[nm] = self.dir.get(nm)
            except Exception as ex:  # noqa: BLE001 - reported by the static checks
                self.mats[nm] = {"_error": str(ex)}
        self._tex = {}

    def bind_worlds(self):
        bw = {}
        for m in self.meshes:
            for b, w in m.bind_worlds().items():
                bw.setdefault(b, w)
        return bw

    def bones(self):
        return sorted({b for m in self.meshes for b in m.bones})

    def texture(self, mat_name):
        """RGBA image of the material's diffuse texture as the game samples it (row 0 at
        v = 0; equal to the glb's image, glTFMilo's vertical flip undone by xtex's decode
        order), or None."""
        if mat_name in self._tex:
            return self._tex[mat_name]
        img = None
        mt = self.mats.get(mat_name) or {}
        tn = mt.get("diffuse")
        if tn and self.dir.types.get(tn) == "Tex":
            import xtex
            t = self.dir.get(tn)
            b = t.get("bitmap")
            if b:
                img = xtex.decode(b["levels"][0], b["width"], b["height"], b["encoding"], tiled=False)
        self._tex[mat_name] = img
        return img

    def skin_all(self, worlds):
        """[(mesh, positions, normals, S)] in world space."""
        out = []
        for m in self.meshes:
            S = m.skin_mats(worlds)
            p, n = m.skin(worlds, S)
            out.append((m, p, n, S))
        return out
