"""Synthetic unit tests for the pure-Python RB3 character milo writer."""
from __future__ import annotations

import io
import json
from pathlib import Path
import struct
import tempfile
import unittest

try:
    import numpy as np
    from PIL import Image
    from content_import.gh import hairphys, matlight, milo, milo_writer, xtex
    _HAS_DEPS = True
except ModuleNotFoundError:
    np = None  # type: ignore[assignment]
    Image = None  # type: ignore[assignment]
    hairphys = matlight = milo = milo_writer = xtex = None  # type: ignore[assignment]
    _HAS_DEPS = False


def _make_png_bytes(arr: np.ndarray) -> bytes:
    buf = io.BytesIO()
    mode = "RGBA" if arr.shape[2] == 4 else "RGB"
    Image.fromarray(arr, mode).save(buf, format="PNG")
    return buf.getvalue()


def _build_synthetic_glb(
    path: Path,
    *,
    num_bones: int = 2,
    include_hair: bool = True,
    weight_hair_tip: bool = True,
    alpha_mode: str = "MASK",
    include_normal: bool = True,
    include_spec: bool = True,
) -> Path:
    """Build a minimal valid skinned GLB in Milo space with synthetic triangles and textures."""
    bin_buf = bytearray()
    views = []
    accessors = []

    def add_view(data: bytes, target: int | None = None) -> int:
        while len(bin_buf) % 4:
            bin_buf.append(0)
        v = {"buffer": 0, "byteOffset": len(bin_buf), "byteLength": len(data)}
        if target is not None:
            v["target"] = target
        bin_buf.extend(data)
        views.append(v)
        return len(views) - 1

    def add_acc(arr: np.ndarray, typ: str, ctype: int, target: int | None = None) -> int:
        arr = np.ascontiguousarray(arr)
        a = {
            "bufferView": add_view(arr.tobytes(), target),
            "componentType": ctype,
            "count": int(arr.shape[0]),
            "type": typ,
        }
        accessors.append(a)
        return len(accessors) - 1

    # Nodes: body bones (RB3-named) + optional extra hair chain
    nodes = []
    joint_indices = []
    for bi in range(num_bones):
        name = f"bone_test_{bi:02d}.mesh"
        m = np.eye(4, dtype=np.float64)
        m[3, 2] = float(bi) * 2.0
        nd = {"name": name, "matrix": m.reshape(-1).tolist()}
        nodes.append(nd)
        joint_indices.append(bi)

    if include_hair:
        h0 = len(nodes)
        m0 = np.eye(4, dtype=np.float64)
        m0[3, :3] = [0.0, -2.0, 60.0]
        nodes.append({
            "name": "bone_hair_back-01",
            "matrix": m0.reshape(-1).tolist(),
            "children": [h0 + 1],
            "extras": {"milo_hair_stiffness": 0.1, "milo_hair_gravity": 1.0},
        })
        m1 = np.eye(4, dtype=np.float64)
        m1[3, :3] = [0.0, 0.0, -3.0]
        nodes.append({"name": "bone_hair_back-02", "matrix": m1.reshape(-1).tolist()})
        nodes[0].setdefault("children", []).append(h0)
        joint_indices.extend([h0, h0 + 1])

    # Build one triangle per weighted bone so splitting can be exercised when num_bones > 40
    weighted_count = len(joint_indices) - (1 if (include_hair and not weight_hair_tip) else 0)
    n_tris = weighted_count
    pos = np.zeros((n_tris * 3, 3), dtype=np.float32)
    nrm = np.tile(np.array([0.0, 1.0, 0.0], dtype=np.float32), (n_tris * 3, 1))
    tan = np.tile(np.array([1.0, 0.0, 0.0, 1.0], dtype=np.float32), (n_tris * 3, 1))
    tan[1::2, 3] = -1.0
    uv = np.zeros((n_tris * 3, 2), dtype=np.float32)
    joints_0 = np.zeros((n_tris * 3, 4), dtype=np.uint16)
    weights_0 = np.zeros((n_tris * 3, 4), dtype=np.float32)
    faces = np.arange(n_tris * 3, dtype=np.uint16).reshape(n_tris, 3)

    for ti in range(n_tris):
        base = ti * 3
        pos[base + 0] = [float(ti), 0.0, 10.0]
        pos[base + 1] = [float(ti) + 1.0, 0.0, 10.0]
        pos[base + 2] = [float(ti), 0.0, 11.0]
        uv[base + 0] = [0.0, 0.0]
        uv[base + 1] = [1.0, 0.0]
        uv[base + 2] = [0.0, 1.0]
        joints_0[base:base + 3, 0] = ti
        weights_0[base:base + 3, 0] = 1.0

    # Textures (8x8 gradients)
    yy, xx = np.mgrid[0:8, 0:8]
    diff_rgba = np.stack([xx * 32, yy * 32, np.full((8, 8), 180), np.where(xx < 4, 255, 64)], -1).astype(np.uint8)
    images = [{"name": "diff", "bufferView": add_view(_make_png_bytes(diff_rgba)), "mimeType": "image/png"}]
    textures = [{"source": 0, "sampler": 0}]
    mat = {
        "name": "gh_test_body_skin",
        "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}},
        "alphaMode": alpha_mode,
        "alphaCutoff": 0.5,
        "doubleSided": True,
    }
    if include_normal:
        norm_rgb = np.stack([np.full((8, 8), 128), np.full((8, 8), 128), np.full((8, 8), 255)], -1).astype(np.uint8)
        images.append({"name": "norm", "bufferView": add_view(_make_png_bytes(norm_rgb)), "mimeType": "image/png"})
        textures.append({"source": len(images) - 1, "sampler": 0})
        mat["normalTexture"] = {"index": len(textures) - 1}
    if include_spec:
        spec_rgba = np.full((8, 8, 4), 200, dtype=np.uint8)
        images.append({"name": "spec", "bufferView": add_view(_make_png_bytes(spec_rgba)), "mimeType": "image/png"})
        textures.append({"source": len(images) - 1, "sampler": 0})
        mat["extensions"] = {"KHR_materials_specular": {"specularColorTexture": {"index": len(textures) - 1}}}

    ibm = np.stack([np.eye(4, dtype=np.float32) for _ in joint_indices]).reshape(-1, 16)
    ibm_acc = add_acc(ibm, "MAT4", 5126)

    attrs = {
        "POSITION": add_acc(pos, "VEC3", 5126, 34962),
        "NORMAL": add_acc(nrm, "VEC3", 5126, 34962),
        "TANGENT": add_acc(tan, "VEC4", 5126, 34962),
        "TEXCOORD_0": add_acc(uv, "VEC2", 5126, 34962),
        "JOINTS_0": add_acc(joints_0, "VEC4", 5123, 34962),
        "WEIGHTS_0": add_acc(weights_0, "VEC4", 5126, 34962),
    }
    ind_acc = add_acc(faces.reshape(-1), "SCALAR", 5123, 34963)
    mesh_node_idx = len(nodes)
    nodes.append({"name": "gltf_body", "mesh": 0, "skin": 0})

    while len(bin_buf) % 4:
        bin_buf.append(0)

    gltf = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"name": "test", "nodes": list(range(num_bones)) + [mesh_node_idx]}],
        "nodes": nodes,
        "meshes": [{"name": "gltf_body", "primitives": [{"attributes": attrs, "indices": ind_acc, "material": 0, "mode": 4}]}],
        "skins": [{"joints": joint_indices, "inverseBindMatrices": ibm_acc}],
        "materials": [mat],
        "textures": textures,
        "images": images,
        "samplers": [{"wrapS": 10497, "wrapT": 10497}],
        "buffers": [{"byteLength": len(bin_buf)}],
        "bufferViews": views,
        "accessors": accessors,
    }
    js_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    while len(js_bytes) % 4:
        js_bytes += b" "
    total = 12 + 8 + len(js_bytes) + 8 + len(bin_buf)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total))
        f.write(struct.pack("<II", len(js_bytes), 0x4E4F534A))
        f.write(js_bytes)
        f.write(struct.pack("<II", len(bin_buf), 0x004E4942))
        f.write(bin_buf)
    return path


@unittest.skipUnless(_HAS_DEPS, "numpy and Pillow required for milo_writer tests")
class MiloWriterTests(unittest.TestCase):
    def test_round_trip_and_determinism(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            glb = _build_synthetic_glb(root / "prefab_gh_test.glb", num_bones=3, include_hair=True)
            rb3_bones = {"bone_test_00.mesh", "bone_test_01.mesh", "bone_test_02.mesh"}
            out1 = root / "out1.milo_xbox"
            out2 = root / "out2.milo_xbox"

            milo_writer.convert_glb_to_milo(glb, out1, rb3_bones)
            milo_writer.convert_glb_to_milo(glb, out2, rb3_bones)
            self.assertEqual(out1.read_bytes(), out2.read_bytes())

            d = milo.MiloDir(str(out1))
            self.assertEqual(d.version, 28)
            self.assertEqual(d.dir_type, "Character")
            self.assertEqual(d.dir_name, "prefab_gh_test")
            self.assertIn(b"../../shared/char_shared.milo", d.dir_data)

            # Non-RB3 hair joints become Trans objects + hair.hair CharHair
            self.assertEqual(sorted(d.names("Trans")), ["bone_hair_back-01", "bone_hair_back-02"])
            self.assertEqual(d.names("CharHair"), ["hair.hair"])
            h = hairphys.read_hair(milo.Reader(d.data["hair.hair"], d.e))
            self.assertEqual(len(h["strands"]), 1)
            self.assertEqual([p["bone"] for p in h["strands"][0]["points"]], ["bone_hair_back-01", "bone_hair_back-02"])

            # Mat rev 68 with skin shader variation & alpha cut, patchable by matlight
            self.assertEqual(d.names("Mat"), ["gh_test_body_skin.mat"])
            mat = d.get("gh_test_body_skin.mat")
            self.assertEqual(mat["mat_rev"], 68)
            self.assertEqual(mat["shader_variation"], 1)
            self.assertTrue(mat["alpha_cut"])
            self.assertEqual(mat["alpha_threshold"], 127)
            self.assertFalse(mat["cull"])
            self.assertEqual(mat["diffuse"], "gh_test_body_skin.tex")
            self.assertEqual(mat["normal_map"], "gh_test_body_skin_norm.tex")
            self.assertEqual(mat["specular_map"], "gh_test_body_skin_spec.tex")
            self.assertIsNone(mat.get("_left"))

            # Tex rev 11 decoding round-trip
            for tname, exp_enc in (
                ("gh_test_body_skin.tex", xtex.ENC_DXT5),
                ("gh_test_body_skin_norm.tex", xtex.ENC_DXN),
                ("gh_test_body_skin_spec.tex", xtex.ENC_DXT5),
            ):
                tx = d.get(tname)
                self.assertEqual(tx["bitmap"]["encoding"], exp_enc)
                img = xtex.decode_tex(tx)
                self.assertEqual(img.shape, (8, 8, 4))

            # matlight.patch succeeds cleanly on writer output
            matlight.patch(
                str(out1),
                {"gh_test_body_skin.mat": matlight.entry("gh_test_body_skin", True, specular=[0.8, 0.7, 0.6, 20.0])},
                note=lambda *_: None,
                detail=False,
            )

    def test_auto_splits_over_40_bones(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            glb = _build_synthetic_glb(root / "prefab_gh_split.glb", num_bones=45, include_hair=False)
            rb3_bones = {f"bone_test_{i:02d}.mesh" for i in range(45)}
            out = root / "prefab_gh_split.milo_xbox"
            milo_writer.convert_glb_to_milo(glb, out, rb3_bones)

            d = milo.MiloDir(str(out))
            mesh_names = sorted(d.names("Mesh"))
            self.assertEqual(mesh_names, ["gltf_body.01.mesh", "gltf_body.mesh"])
            total_faces = 0
            for nm in mesh_names:
                m = d.get(nm)
                self.assertLessEqual(len(m["bones"]), 40)
                total_faces += len(m["faces"])
            self.assertEqual(total_faces, 45)

    def test_unweighted_hair_tip_preserved_in_active_strand(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            glb = _build_synthetic_glb(
                root / "prefab_gh_tip.glb",
                num_bones=2,
                include_hair=True,
                weight_hair_tip=False,
            )
            rb3_bones = {"bone_test_00.mesh", "bone_test_01.mesh"}
            out = root / "prefab_gh_tip.milo_xbox"
            milo_writer.convert_glb_to_milo(glb, out, rb3_bones)

            d = milo.MiloDir(str(out))
            self.assertEqual(d.names("CharHair"), ["hair.hair"])
            h = hairphys.read_hair(milo.Reader(d.data["hair.hair"], d.e))
            self.assertEqual(len(h["strands"]), 1)
            self.assertEqual(
                [p["bone"] for p in h["strands"][0]["points"]],
                ["bone_hair_back-01", "bone_hair_back-02"],
            )


if __name__ == "__main__":
    unittest.main()
