"""Offline Lita mesh and rig probe, using the Band3 glTF writer."""
from dataclasses import dataclass
from io import BytesIO
import re
import struct
import sys

import numpy as np
from PIL import Image

from bl_paths import REPO, STEAM_PACKS, WORK
from package_probe import index, unpack
sys.path.insert(0, str(REPO / "tools" / "gh2"))
from gh2gltf import GlbWriter, mat_list, tangents


@dataclass
class Part:
    material: int
    positions: np.ndarray
    normals: np.ndarray
    uv: np.ndarray
    joints: np.ndarray
    weights: np.ndarray
    faces: np.ndarray
    uv_detail: np.ndarray | None = None
    # Where the material's Layer1 decal shows, 0..1 per vertex: byte 42 of the 48-byte vertex,
    # 255 = none. It traces Ozzy's stubbled jaw, Lionwhyte's chest hair, Lars's and Mangus's
    # tattoos and Kage's shirt logo; without it a layer covers the whole material.
    layer_mask: np.ndarray | None = None


def read_rig(raw):
    count, = struct.unpack_from("<I", raw, 16)
    parents_offset, = struct.unpack_from("<I", raw, 80)
    inverse_offset, = struct.unpack_from("<I", raw, 96)
    base = 112
    joint_names = [name.decode("ascii") for name in raw[base:].split(b"\0", count)[:count]]
    parents = struct.unpack_from(f"<{count}h", raw, base + parents_offset)
    if parents[0] != -1 or any(not 0 <= parent < i for i, parent in enumerate(parents[1:], 1)):
        raise ValueError("Invalid joint hierarchy")
    inverse = np.frombuffer(raw, "<f4", count * 16, base + inverse_offset).reshape(count, 4, 4)
    worlds = np.linalg.inv(inverse.astype(np.float64))
    return joint_names, parents, worlds


def triangles(indices, mode):
    if mode == 2:
        return indices.reshape(-1, 3).copy()
    if mode != 3:
        raise ValueError(f"Unknown index mode {mode}")
    faces = np.lib.stride_tricks.sliding_window_view(indices, 3).copy()
    faces[1::2] = faces[1::2, [1, 0, 2]]
    return faces


def read_mesh(raw, content_size, joint_count):
    if raw[:4] != b"hsem" or raw[80:84] != b"lrtm":
        raise ValueError("Unexpected mesh header")
    count, = struct.unpack_from("<I", raw, 84)
    pos = 88
    materials = []
    for _ in range(count):
        length, = struct.unpack_from("<I", raw, pos)
        materials.append(raw[pos + 4:pos + 4 + length].rstrip(b"\0").decode("ascii"))
        pos += 4 + length
    part_count, = struct.unpack_from("<I", raw, pos)
    begin = len(raw) - content_size
    headers = list(re.finditer(b"tsbs", raw[pos + 4:begin]))
    if len(headers) != part_count:
        raise ValueError(f"Expected {part_count} subsets, found {len(headers)}")
    parts = []
    data = begin
    for header in headers:
        at = pos + 4 + header.start()
        material, = struct.unpack_from("<I", raw, at + 4)
        nv, = struct.unpack_from("<I", raw, at + 16)
        index_header = raw.index(b"BIXD", at + 26, begin)
        ni, mode = struct.unpack_from("<II", raw, index_header + 8)
        palette_length = raw[index_header + 16]
        palette = np.frombuffer(raw, "u1", palette_length, index_header + 17)
        if max(palette) >= joint_count or material >= count:
            raise ValueError("Out-of-range joint palette or material")
        slots = np.ndarray((nv, 4), "u1", raw, data, (48, 1))
        weights = np.ndarray((nv, 4), "u1", raw, data + 4, (48, 1)).astype(np.float32)
        if np.any((slots >= len(palette)) & (weights != 0)) or np.any(weights.sum(1) == 0):
            raise ValueError("Invalid skin weight")
        joints = np.where(weights != 0, palette[np.where(weights != 0, slots, 0)], 0)
        weights /= weights.sum(1, keepdims=True)
        positions = np.ndarray((nv, 3), "<f2", raw, data + 8, (48, 2)).astype(np.float32)
        uv = np.ndarray((nv, 2), "<f2", raw, data + 16, (48, 2)).astype(np.float32)
        normals = np.ndarray((nv, 3), "<f2", raw, data + 24, (48, 2)).astype(np.float32)
        normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-10)
        indices = np.frombuffer(raw, "<u2", ni, data + 48 * nv)
        if indices.max() >= nv:
            raise ValueError(f"Out-of-range index in subset {len(parts)}")
        faces = triangles(indices, mode)
        a, b, c = positions[faces].transpose(1, 0, 2)
        surface = np.cross(b - a, c - a)
        keep = np.linalg.norm(surface, axis=1) > 1e-10
        faces, surface = faces[keep], surface[keep]
        if np.sum(surface * normals[faces].mean(1)) < 0:
            faces = faces[:, [0, 2, 1]]
            surface = -surface
        missing = np.linalg.norm(normals, axis=1) < 0.5
        smooth = np.zeros_like(normals)
        for corner in faces.T:
            np.add.at(smooth, corner, surface)
        length = np.linalg.norm(smooth, axis=1, keepdims=True)
        smooth[length[:, 0] < 1e-10] = (0, 1, 0)
        normals[missing] = (smooth / np.linalg.norm(smooth, axis=1, keepdims=True))[missing]
        uv_detail = np.ndarray((nv, 2), "<f2", raw, data + 20, (48, 2)).astype(np.float32)
        layer_mask = 1 - np.ndarray((nv,), "u1", raw, data + 42, (48,)).astype(np.float32) / 255
        parts.append(Part(material, positions, normals, uv, joints, weights, faces, uv_detail, layer_mask))
        data += nv * 48 + ni * 2
    if data != len(raw):
        raise ValueError("Mesh payload length differs from subset layout")
    return parts, materials


def resources(kind, paths):
    remaining = set(paths)
    results = {}
    for header in sorted(STEAM_PACKS.glob("*.~h")):
        found = [record for record in index(header)
                 if record.kind == kind and record.path in remaining]
        if not found:
            continue
        with header.with_suffix(".~p").open("rb") as stream:
            for record in found:
                results[record.path] = unpack(stream, record)
                remaining.discard(record.path)
        if not remaining:
            break
    return results


def dds_image(data, path):
    offset = data.find(b"DDS ")
    if offset < 0:
        raise ValueError(f"Missing DDS header: {path}")
    with Image.open(BytesIO(data[offset:])) as image:
        return image.convert("RGBA")


def hair_diffuse(utility, ramp):
    # RenderHair treats RGB as shader inputs. Approximate the diffuse ramp in
    # the texture while keeping the original strand coverage in alpha.
    channels = np.asarray(utility)
    colors = np.asarray(ramp)
    ramp_x = (channels[..., 0].astype(np.int32) * (ramp.width - 1) + 127) // 255
    ramp_y = (channels[..., 1].astype(np.int32) * (ramp.height - 1) + 127) // 255
    baked = colors[ramp_y, ramp_x].copy()
    baked[..., 3] = channels[..., 3]
    return Image.fromarray(baked)


def unpack_normal(image):
    data = np.asarray(image, dtype=np.float32)
    xy = data[..., [3, 1]] / 127.5 - 1
    length = np.linalg.norm(xy, axis=-1, keepdims=True)
    xy /= np.maximum(length, 1)
    z = np.sqrt(np.maximum(0, 1 - (xy ** 2).sum(-1, keepdims=True)))
    rgb = np.concatenate([xy, z], axis=-1)
    return Image.fromarray(np.rint((rgb + 1) * 127.5).astype(np.uint8))


def add_materials(doc, writer, paths, normal_materials=None, color_overrides=None):
    if normal_materials is None:
        normal_materials = {"litaskin", "litaleatherclothes", "litaleather", "litashiny"}
    if color_overrides is None:
        color_overrides = {"litachrome": [.45, .45, .45], "litaskin": [1, 1, 1]}
    source = resources("Material", paths)
    defs = {}
    for name, data in source.items():
        text = data.decode("ascii", "replace")
        defs[name] = dict(re.findall(r"([A-Za-z0-9_]+)=([^;]+);", text))
    textures = {entry["DiffuseTexture"][1:] for entry in defs.values()
                if entry.get("DiffuseTexture", "@") != "@"}
    hair = next((entry for entry in defs.values() if entry.get("ShaderName") == "RenderHair"), {})
    ramp = hair.get("Ramp1Texture", "@")[1:]
    normal_paths = {entry["Normal1Texture"][1:] for path, entry in defs.items()
                    if path.rsplit("/", 1)[-1] in normal_materials
                    and entry.get("Normal1Texture", "@") != "@"}
    blobs = resources("Texture", textures | normal_paths | ({ramp} if ramp else set()))
    images = {path: dds_image(data, path) for path, data in blobs.items()}
    hair_texture = hair.get("DiffuseTexture", "@")[1:]
    if hair_texture in images and ramp in images:
        images[hair_texture] = hair_diffuse(images[hair_texture], images[ramp])

    def add_image(path, image):
        png = BytesIO()
        image.save(png, format="PNG")
        index = len(doc["textures"])
        doc["textures"].append({"source": len(doc["images"])})
        doc["images"].append({"name": path.rsplit("/", 1)[-1],
                              "bufferView": writer.view(png.getvalue()), "mimeType": "image/png"})
        return index

    image_ids = {path: add_image(path, images[path]) for path in sorted(textures & images.keys())}
    normal_ids = {path: add_image(path, unpack_normal(images[path]))
                  for path in sorted(normal_paths & images.keys())}
    for name in paths:
        definition = defs.get(name, {})
        short = name.rsplit("/", 1)[-1]
        tex = definition.get("DiffuseTexture", "@")[1:]
        color = [float(value) for value in definition.get("DiffuseColor", "<1,1,1>")[1:-1].split(",")]
        color = color_overrides.get(short, color)
        props = {"baseColorFactor": color + [1], "metallicFactor": 0, "roughnessFactor": 0.75}
        if tex in image_ids:
            props["baseColorTexture"] = {"index": image_ids[tex]}
        material = {"name": short, "pbrMetallicRoughness": props}
        normal = definition.get("Normal1Texture", "@")[1:]
        if normal in normal_ids:
            material["normalTexture"] = {"index": normal_ids[normal]}
        if definition.get("BlendMode") == "kBLEND_Alpha":
            material["alphaMode"] = "BLEND"
            material["doubleSided"] = True
        if (short == "eyelash" or definition.get("ShaderName") == "RenderHair" and
                definition.get("BlendMode") == "kBLEND_Alpha" or
                definition.get("BlendMode") == "kBLEND_BinaryAlpha"):
            material["alphaMode"] = "MASK"
            material["alphaCutoff"] = 0.4
            material["doubleSided"] = definition.get("DoubleSided") == "1" or short == "eyelash"
        doc["materials"].append(material)
    print(f"Resolved {len(source)}/{len(paths)} materials, "
          f"{len(image_ids)}/{len(textures)} diffuse textures and "
          f"{len(normal_ids)}/{len(normal_paths)} normal maps")


def export(dest, names, parents, worlds, parts, materials, add_textures=True,
           mesh_tag="lita", material_writer=add_materials):
    writer = GlbWriter()
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": []}],
           "nodes": [], "skins": [], "meshes": [], "materials": [], "images": [], "textures": []}
    if add_textures:
        material_writer(doc, writer, materials)
    root_nodes = doc["scenes"][0]["nodes"]
    for i, (name, parent) in enumerate(zip(names, parents)):
        local = worlds[i] if parent < 0 else worlds[i] @ np.linalg.inv(worlds[parent])
        doc["nodes"].append({"name": name, "matrix": mat_list(local)})
        if parent < 0:
            root_nodes.append(i)
        else:
            doc["nodes"][parent].setdefault("children", []).append(i)
    bind = np.linalg.inv(worlds)
    bind[:, :3, 3] = 0
    bind[:, 3, 3] = 1
    inv = writer.accessor(bind.astype("<f4").reshape(-1, 16), "MAT4", 5126)
    doc["skins"].append({"joints": list(range(len(names))), "inverseBindMatrices": inv,
                         "skeleton": root_nodes[0]})
    for i, part in enumerate(parts):
        if not len(part.faces) or materials[part.material].endswith(("/nomaterial", "/avatarcornea")):
            continue
        v, n, uv, faces = part.positions, part.normals, part.uv, part.faces
        quantized = np.rint(part.weights * 255).astype(np.int16)
        rows = np.arange(len(v))
        quantized[rows, part.weights.argmax(axis=1)] += 255 - quantized.sum(axis=1)
        weight_acc = writer.accessor(quantized.astype("u1"), "VEC4", 5121)
        writer.accessors[weight_acc]["normalized"] = True
        attributes = {
            "POSITION": writer.accessor(v, "VEC3", 5126, minmax=True),
            "NORMAL": writer.accessor(n, "VEC3", 5126),
            "TEXCOORD_0": writer.accessor(uv, "VEC2", 5126),
            "TANGENT": writer.accessor(tangents(v, n, uv, faces).astype("<f4"), "VEC4", 5126),
            "JOINTS_0": writer.accessor(np.where(quantized != 0, part.joints, 0).astype("<u2"), "VEC4", 5123),
            "WEIGHTS_0": weight_acc,
        }
        face_acc = writer.accessor(faces.astype("<u2").ravel(), "SCALAR", 5123, target=34963)
        primitive = {"attributes": attributes, "indices": face_acc}
        if add_textures:
            primitive["material"] = part.material
        name = f"gltf_{mesh_tag}_{i:02d}"
        root_nodes.append(len(doc["nodes"]))
        doc["nodes"].append({"name": name, "mesh": len(doc["meshes"]), "skin": 0})
        doc["meshes"].append({"name": name, "primitives": [primitive]})
    writer.write(dest, doc)


def load():
    names, parents, worlds = read_rig((WORK / "a20_lita.rig").read_bytes())
    parts, materials = read_mesh((WORK / "a20_lita.mesh").read_bytes(), 986266, len(names))
    print(f"{len(names)} joints, {len(parts)} subsets, "
          f"{sum(len(part.positions) for part in parts):,} vertices, "
          f"{sum(len(part.faces) for part in parts):,} triangles")
    return names, parents, worlds, parts, materials


if __name__ == "__main__":
    export(WORK / "lita-source.glb", *load())
