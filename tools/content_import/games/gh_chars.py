"""Guitar Hero II / III / Aerosmith character builders for Content Import.

Builds directly from a `Copy` (GoD, `.iso`, or extracted folder) and `Rb3Source`
using the pure-Python RB3 character milo writer (`content_import.gh.milo_writer`)
plus vendored conversion modules (`gh2gltf`, `gh3gltf`, `hairphys`, `matlight`,
`ao`, `lengths`, `reweight`, `rb3clip`, `rig`, `poses`).
"""
from __future__ import annotations

import concurrent.futures as cf
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
from typing import Callable

from ..sources.copy import Copy
from ..sources.rb3 import Rb3Source
from .rb12_assets import AssetBuildResult, _emit_progress, _record_files

GH2_CHARACTERS_RECIPE_VERSION = 1
GH3_CHARACTERS_RECIPE_VERSION = 1
GHA_CHARACTERS_RECIPE_VERSION = 1

_GH_DIR = str(Path(__file__).resolve().parents[1] / "gh")
_CUSTOM_REL = ("char", "main", "custom", "characters")
_DELUXE_IMG_REL = ("char", "prefab", "images", "gen")


def _ensure_gh_path() -> None:
    if _GH_DIR not in sys.path:
        sys.path.insert(0, _GH_DIR)


# ------------------------------------------------------------------ RB3 extraction

_RB3_CORE_FILES = (
    "char/main/gen/skeleton.milo_xbox",
    "char/main/gen/main.milo_xbox",
    "char/main/shared/gen/deform.milo_xbox",
    "char/main/shared/gen/viseme_male.milo_xbox",
    "char/main/shared/gen/viseme_female.milo_xbox",
    "char/main/shared/gen/head_male_clips.milo_xbox",
    "char/main/shared/gen/head_female_clips.milo_xbox",
    # Hair/cloth collision templates & reference body meshes (hairphys.SOURCES + LEG_SOURCES)
    "char/main/head/male/gen/head.milo_xbox",
    "char/main/head/female/gen/head.milo_xbox",
    "char/main/torso/male/gen/male_torso_naked.milo_xbox",
    "char/main/torso/male/gen/alexjacket_leather.milo_xbox",
    "char/main/torso/female/gen/tubetop_solid.milo_xbox",
    "char/main/torso/female/gen/female_torso_naked.milo_xbox",
    "char/main/legs/male/gen/basictightpants_jeans.milo_xbox",
    "char/main/legs/male/gen/male_legs_naked.milo_xbox",
    "char/main/legs/female/gen/armorleggings_nylon.milo_xbox",
    "char/main/legs/female/gen/female_legs_naked.milo_xbox",
)


def _spread_list(seq: list[str], n: int) -> list[str]:
    import numpy as np

    if n <= 0 or len(seq) <= n:
        return list(seq)
    idx = np.unique(np.round(np.linspace(0, len(seq) - 1, n)).astype(int))
    return [seq[int(i)] for i in idx]


def _materialize_rb3(rb3: Rb3Source, dst_root: Path, genders: set[str]) -> Path:
    """Materialize only the RB3 skeleton, head/torso/leg collides, and sampled body clips needed."""
    for rel in _RB3_CORE_FILES:
        if rb3.exists(rel):
            out = dst_root / Path(*rel.split("/"))
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(rb3.read(rel))

    # Materialize the exact spread of animation clip sets used by floor() and pedals()
    all_paths = rb3.list()
    for gender in sorted(genders):
        for inst, sets_n, dircut_n in (
            ("guitar", 16, 12),
            ("keyboard", 16, 12),
            ("mic", 16, 12),
            ("drum", 40, 0),
        ):
            body_prefix = f"char/main/anim/{inst}/body/{gender}/gen/"
            body_files = sorted(
                p for p in all_paths if p.startswith(body_prefix) and p.endswith(".milo_xbox")
            )
            for rel in _spread_list(body_files, sets_n):
                out = dst_root / Path(*rel.split("/"))
                out.parent.mkdir(parents=True, exist_ok=True)
                out.write_bytes(rb3.read(rel))
            if dircut_n > 0:
                dc_prefix = f"char/main/anim/{inst}/dircut/{gender}/gen/"
                dc_files = sorted(
                    p for p in all_paths if p.startswith(dc_prefix) and p.endswith(".milo_xbox")
                )
                for rel in _spread_list(dc_files, dircut_n):
                    out = dst_root / Path(*rel.split("/"))
                    out.parent.mkdir(parents=True, exist_ok=True)
                    out.write_bytes(rb3.read(rel))

    return dst_root / "char" / "main" / "gen" / "skeleton.milo_xbox"


# ------------------------------------------------------------------ sidecar floor & drum_seat

_STANDING_INSTS = ("guitar", "keyboard", "mic")
_FOOT_BONES = ("bone_L-ankle.mesh", "bone_L-toe.mesh", "bone_R-ankle.mesh", "bone_R-toe.mesh")
_FLOOR_TOLERANCE = 1.0
_FLOOR_STEP = 3

# Measured drum kick-pedal geometry (matching tools/ghcheck/ownlen.py)
_KICK_TOE = (7.2, 26.4, 1.5)
_KICK_TOE_DIR = (0.13, 0.99, -0.07)
_LEG_REACH = 0.95
_REACH_BIAS = 1.6
_REACH_GATE = 2.8
_SEATED_Z = 33.0
_SEAT_DOWN_MAX = 3.0
_SEAT_MIN = 0.5


def _posed_worlds(rig, rb3clip, gender: str, body: dict, lengths_map: dict) -> dict:
    loc = rb3clip.apply_channels(rig.rest, rig._deform[gender].channel_values(0))
    loc = rig.with_lengths(loc, lengths_map)
    s = rig.ikscale(gender, loc)
    loc = rb3clip.apply_channels(loc, body)
    if "bone_pelvis.pos" in body:
        m = loc["bone_pelvis.mesh"].copy()
        m[3, 2] *= s
        loc["bone_pelvis.mesh"] = m
    return rig.worlds(loc)


def _skin_mesh_z(mesh_obj: dict, worlds: dict) -> float:
    """Minimum skinned Z of one RB3 milo mesh under `worlds`."""
    import numpy as np

    bones = mesh_obj["bones"]
    if not bones:
        return float(np.min(mesh_obj["pos"][:, 2]))
    pos = mesh_obj["pos"]
    w = mesh_obj["weights"]
    bi = mesh_obj["bone_idx"]
    p4 = np.c_[pos, np.ones(len(pos))]
    mats = np.stack([
        off @ worlds[b] if b in worlds else np.eye(4)
        for b, off in bones
    ])
    M = np.zeros((len(pos), 4, 4), dtype=np.float64)
    for k in range(4):
        wk = w[:, k]
        mask = wk > 0.0
        if mask.any():
            idx = np.clip(bi[mask, k], 0, len(mats) - 1)
            M[mask] += wk[mask, None, None] * mats[idx]
    z = np.einsum("vi,vi->v", p4, M[:, :, 2])
    return float(np.min(z))


def _adjust_sidecar_floor_and_seat(
    sidecar_path: Path,
    milo_path: Path,
    gender: str,
    rig,
    standing_poses: list,
    drum_poses: list,
) -> None:
    """Apply `floor` (pelvis Z standing adjustment) and `drum_seat` (kick-pedal reach) to `.lengths`."""
    import numpy as np

    _ensure_gh_path()
    import lengths as lengths_mod
    import milo
    import rb3clip

    L = lengths_mod.read(str(sidecar_path))
    pj = "bone_pelvis.mesh"
    if pj not in L:
        return

    # 1. Floor check (stands hooves / unusual leg lengths on the stage floor)
    if standing_poses:
        d = milo.MiloDir(str(milo_path))
        meshes = [d.get(nm) for nm in d.names("Mesh")]
        feet = [m for m in meshes if any(bn in _FOOT_BONES for bn, _ in m["bones"])] or meshes
        rest = rb3clip.apply_channels(rig.rest, rig._deform[gender].channel_values(0))
        s = rig.ikscale(gender, rig.with_lengths(rest, L))
        lows, clip_z = [], []
        for i, (_, _, _, vals, _, _) in enumerate(standing_poses):
            if i % _FLOOR_STEP:
                continue
            w = _posed_worlds(rig, rb3clip, gender, vals, L)
            lows.append(min(_skin_mesh_z(m, w) for m in feet if len(m["pos"])))
            clip_z.append(float(w[pj][3, 2]) / s)
        if lows:
            med = float(np.median(np.array(lows)))
            cz = float(np.median(np.array(clip_z)))
            z = float(L[pj][2])
            if abs(med) > _FLOOR_TOLERANCE and cz > 0:
                new_z = z * (s - med / cz) / s
                lines = sidecar_path.read_text(encoding="utf-8").splitlines()
                out_lines = []
                for line in lines:
                    parts = line.split()
                    if parts and parts[0] == pj and len(parts) == 4:
                        out_lines.append(
                            f"# {pj} z {z:.4f} -> {new_z:.4f}: lowest vertex sat {med:+.2f} in off the floor"
                        )
                        out_lines.append(f"{pj} {parts[1]} {parts[2]} {new_z:.4f}")
                    else:
                        out_lines.append(line)
                sidecar_path.write_text("\n".join(out_lines) + "\n", encoding="utf-8")
                L[pj] = np.array([L[pj][0], L[pj][1], new_z])

    # 2. Drum pedal reach check (lowers seated drummer throne if kick foot cannot reach pedal)
    if drum_poses:
        rest = rb3clip.apply_channels(rig.rest, rig._deform[gender].channel_values(0))
        own = rig.with_lengths(rest, L)
        leg = {
            j: (L[j] if j in L else rest[j][3, :3])
            for j in ("bone_R-knee.mesh", "bone_R-ankle.mesh", "bone_R-toe.mesh")
        }
        kick_toe = np.array(_KICK_TOE, dtype=np.float64)
        kick_toe_dir = np.array(_KICK_TOE_DIR, dtype=np.float64)
        ankle = kick_toe - np.linalg.norm(leg["bone_R-toe.mesh"]) * kick_toe_dir / np.linalg.norm(kick_toe_dir)
        reach = _LEG_REACH * (np.linalg.norm(leg["bone_R-knee.mesh"]) + np.linalg.norm(leg["bone_R-ankle.mesh"]))
        diffs, shorts = [], []
        for _, _, _, vals, _, _ in drum_poses:
            wr = rig.worlds(rb3clip.apply_channels(rest, vals))
            if wr[pj][3, 2] > _SEATED_Z:
                continue
            wo = rig.worlds(rb3clip.apply_channels(own, vals))
            diffs.append(wr["bone_R-toe.mesh"][3, :3] - wo["bone_R-toe.mesh"][3, :3])
            shorts.append(np.linalg.norm(ankle - wo["bone_R-thigh.mesh"][3, :3]) - reach)
        if diffs:
            off = np.median(np.array(diffs), axis=0)
            short = float(np.median(shorts))
            if short - _REACH_BIAS > _REACH_GATE:
                down = float(min(-off[2], _SEAT_DOWN_MAX))
                if down >= _SEAT_MIN:
                    down = round(down, 2)
                    lines = [
                        ln for ln in sidecar_path.read_text(encoding="utf-8").splitlines()
                        if not ln.startswith(("drum_seat ", "# drum_seat"))
                    ]
                    k = next(i for i, ln in enumerate(lines) if ln.strip() == lengths_mod.MAGIC) + 1
                    lines[k:k] = [
                        f"# drum_seat: kick pedal {short:.2f} in out of reach; FK kick toe {-off[2]:.2f} in over RB3's",
                        f"drum_seat 0.0000 {down:.4f}",
                    ]
                    sidecar_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


# ------------------------------------------------------------------ rendered portrait helper

def _render_portrait(glb_path: Path, skel_path: Path, prefab: str, game_dir: Path) -> None:
    """Render a front-view portrait from the converted GLB (for photo-less GH3/GHA characters)."""
    import numpy as np

    _ensure_gh_path()
    from PIL import Image
    import gh2_meta
    import gh3_meta
    import render

    js, binc = render.load_glb(str(glb_path))
    tris = render.gather(js, binc, worlds=render.rest_worlds(js, str(skel_path)))
    img = render.render(tris, "front", 520, ((-20.0, 20.0), (-2.0, 78.0)))
    rgba = np.dstack([img, np.where((img == 235).all(-1), 0, 255).astype(np.uint8)])
    pic = Image.fromarray(rgba, "RGBA").resize((256, 480), Image.LANCZOS)
    canvas = np.zeros((512, 256, 4), np.uint8)
    canvas[gh3_meta.PHOTO_TOP:] = np.asarray(pic)
    mine, dx = gh3_meta.portrait_from_rgba(canvas)
    gh2_meta.write(str(game_dir.joinpath(*_CUSTOM_REL, "gen", prefab + ".bmp_xbox")), mine)
    gh2_meta.write(str(game_dir.joinpath(*_DELUXE_IMG_REL, prefab + "_keep.bmp_xbox")), dx)


# ------------------------------------------------------------------ worker functions (top-level for pickling)

def _build_one_gh2_worker(args: tuple) -> tuple[str, str | None]:
    """Convert one GH2 outfit into game_dir; returns (prefab, error_or_None)."""
    row, extract_dir_s, skel_path_s, rb3_bones, build_dir_s, game_dir_s = args
    prefab = row["prefab"]
    dn = row["dir"]
    gender = row["gender"]
    try:
        _ensure_gh_path()
        import ao
        import gh2gltf
        import hairphys
        import lengths as lengths_mod
        import matlight
        import reweight
        from content_import.gh.milo_writer import convert_glb_to_milo

        build_dir = Path(build_dir_s) / dn
        build_dir.mkdir(parents=True, exist_ok=True)
        glb = build_dir / f"{prefab}.glb"
        milo_tmp = build_dir / f"{prefab}.milo_xbox"

        skel = gh2gltf.Skeleton(skel_path_s, gender)
        ex = gh2gltf.Exporter(
            gh2gltf.find_milo(dn, extract_dir_s),
            skel,
            bind="gh2",
            alpha="mask",
            lod=0,
            face="rb3",
            lip_damp=0.5,
            hand_fit=True,
            reweight=reweight.auto(prefab),
            hair="physics",
            eye_pivot="lid",
        )
        ex.export(str(glb))

        convert_glb_to_milo(glb, milo_tmp, rb3_bones, ignore_tex_size_limits=True)

        if ex.hair_spec:
            hairphys.patch(
                str(milo_tmp),
                json.loads(Path(ex.hair_spec).read_text(encoding="utf-8")),
                note=lambda *_: None,
            )
        if ex.light_spec:
            matlight.patch(
                str(milo_tmp),
                json.loads(Path(ex.light_spec).read_text(encoding="utf-8")),
                note=lambda *_: None,
            )
        ao.bake(str(milo_tmp), str(glb), note=lambda *_: None)

        gen_dir = Path(game_dir_s).joinpath(*_CUSTOM_REL, "gen")
        gen_dir.mkdir(parents=True, exist_ok=True)
        dst_milo = gen_dir / f"{prefab}.milo_xbox"
        shutil.copyfile(milo_tmp, dst_milo)

        loc = lengths_mod.local_translations(
            lengths_mod.glb_worlds(str(glb)),
            lengths_mod.parent_fn(skel),
            lengths_mod.SETS["full"],
            skel.world,
        )
        if ex.own_lengths:
            loc.update(ex.own_lengths)
        dst_len = gen_dir / f"{prefab}{lengths_mod.EXT}"
        lengths_mod.write(
            str(dst_len),
            loc,
            f"{prefab}, full set ({gender} rest)",
            blink_scale=ex.sidecar_blink_scale,
        )
        return prefab, None
    except Exception as exc:  # noqa: BLE001
        return prefab, f"{type(exc).__name__}: {exc}"


def _build_one_gh3_worker(args: tuple) -> tuple[str, str | None]:
    """Convert one GH3 or GH:A outfit into game_dir; returns (prefab, error_or_None)."""
    row, game_id, extract_dir_s, skel_path_s, rb3_bones, build_dir_s, game_dir_s = args
    prefab = row["prefab"]
    dn = row["dir"]
    gender = row["gender"]
    try:
        _ensure_gh_path()
        import ao
        import gh2gltf
        import gh3_meta
        import gh3gltf
        import hairphys
        import lengths as lengths_mod
        import matlight
        import reweight
        from content_import.gh.milo_writer import convert_glb_to_milo

        gh3_meta.use(game_id)
        build_dir = Path(build_dir_s) / dn
        build_dir.mkdir(parents=True, exist_ok=True)
        glb = build_dir / f"{prefab}.glb"
        milo_tmp = build_dir / f"{prefab}.milo_xbox"

        rb3 = gh2gltf.Skeleton(skel_path_s, gender)
        gpak = os.path.join(extract_dir_s, "DATA", "COMPRESSED", "ZONES", "global.pak.xen")
        cloth_mode = "physics" if dn in gh3gltf.CLOTH_DEFAULT else "rigid"
        ex = gh3gltf.Exporter(
            gh3gltf.find_pak(row["pak"], extract_dir_s),
            rb3,
            gpak,
            bind="gh3",
            alpha="mask",
            skel_name=gh3_meta.SKELETON.get(dn),
            face_fit="eyes",
            eye_weight=0.5,
            hand_fit=True,
            lip_damp=0.5,
            reweight=reweight.auto(prefab),
            hair="physics",
            cloth=cloth_mode,
        )
        ex.export(str(glb))

        convert_glb_to_milo(glb, milo_tmp, rb3_bones, ignore_tex_size_limits=True)

        if ex.hair_spec:
            hairphys.patch(
                str(milo_tmp),
                json.loads(Path(ex.hair_spec).read_text(encoding="utf-8")),
                note=lambda *_: None,
            )
        if ex.light_spec:
            matlight.patch(
                str(milo_tmp),
                json.loads(Path(ex.light_spec).read_text(encoding="utf-8")),
                note=lambda *_: None,
            )
        ao.bake(str(milo_tmp), str(glb), note=lambda *_: None)

        game_dir = Path(game_dir_s)
        gen_dir = game_dir.joinpath(*_CUSTOM_REL, "gen")
        gen_dir.mkdir(parents=True, exist_ok=True)
        dst_milo = gen_dir / f"{prefab}.milo_xbox"
        shutil.copyfile(milo_tmp, dst_milo)

        loc = lengths_mod.local_translations(
            lengths_mod.glb_worlds(str(glb)),
            lengths_mod.parent_fn(rb3),
            lengths_mod.SETS["full"],
            rb3.world,
        )
        dst_len = gen_dir / f"{prefab}{lengths_mod.EXT}"
        lengths_mod.write(str(dst_len), loc, f"{prefab}, full set ({gender} rest)")

        if dn in gh3_meta.RENDER_PORTRAIT:
            _render_portrait(glb, Path(skel_path_s), prefab, game_dir)
        return prefab, None
    except Exception as exc:  # noqa: BLE001
        return prefab, f"{type(exc).__name__}: {exc}"


# ------------------------------------------------------------------ public builders

def _apply_floor_and_seat_pass(
    rows: list[dict],
    built_set: set[str],
    rb3_dir: Path,
    skel_path: Path,
    game_dir: Path,
) -> None:
    """Compute standing floor and seated drum-pedal adjustments once per gender across built outfits."""
    _ensure_gh_path()
    import poses as poses_mod
    import rig as rig_mod

    anim_root = str(rb3_dir / "char" / "main" / "anim")
    rig = rig_mod.Rig(str(skel_path))
    cache = poses_mod.ClipCache()
    genders = sorted({r["gender"] for r in rows if r["prefab"] in built_set})
    standing_by_gender: dict[str, list] = {}
    drum_by_gender: dict[str, list] = {}
    for g in genders:
        standing_by_gender[g] = poses_mod.body_poses(
            g, cache, instruments=_STANDING_INSTS, anim_root=anim_root
        )
        drum_by_gender[g] = poses_mod.body_poses(
            g, cache, sets_per_inst=40, clips_per_set=4, frames_per_clip=4,
            dircut_files=0, instruments=("drum",), anim_root=anim_root,
        )

    gen_dir = game_dir.joinpath(*_CUSTOM_REL, "gen")
    for r in rows:
        prefab = r["prefab"]
        if prefab not in built_set:
            continue
        sidecar = gen_dir / f"{prefab}.lengths"
        milo_path = gen_dir / f"{prefab}.milo_xbox"
        if sidecar.is_file() and milo_path.is_file():
            _adjust_sidecar_floor_and_seat(
                sidecar,
                milo_path,
                r["gender"],
                rig,
                standing_by_gender[r["gender"]],
                drum_by_gender[r["gender"]],
            )


def build_gh2_characters(
    copy: Copy,
    out_root: Path,
    *,
    rb3_source: Rb3Source,
    jobs: int = 1,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    """Build all 19 Guitar Hero II characters into `<out_root>/game/`."""
    _ensure_gh_path()
    import gh2_meta
    from content_import.gh.milo_writer import load_rb3_bone_names

    out_root = Path(out_root)
    game_dir = out_root / "game"
    result = AssetBuildResult()

    with tempfile.TemporaryDirectory(prefix="band3_gh2_") as tmp_s:
        tmp = Path(tmp_s)
        x_gh2 = tmp / "x_gh2"
        x_rb3 = tmp / "x_rb3"
        build_dir = tmp / "build"

        # 1. Materialize required GH2 files from ARK
        needed_prefixes = tuple(f"char/{d}/" for d in gh2_meta.OUTFITS) + (
            "char/shared/",
            "ui/image/ng/gen/photo_",
        )
        needed_exact = {"config/gen/gh2.dtb", "ui/eng/gen/locale.dtb"}
        for rel in copy.list():
            if rel in needed_exact or rel.startswith(needed_prefixes):
                dst = x_gh2 / Path(*rel.split("/"))
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(copy.read(rel))

        # 2. Metadata (names, portraits, BandCharDesc)
        rows = gh2_meta.table(str(x_gh2))
        gh2_meta.write_game(rows, str(x_gh2), str(game_dir))

        # 3. Materialize RB3 skeleton, collides, and animation clips
        genders = {r["gender"] for r in rows}
        skel_path = _materialize_rb3(rb3_source, x_rb3, genders)
        rb3_bones = load_rb3_bone_names(skel_path)

        # 4. Convert each outfit
        total = len(rows)
        tasks = [
            (r, str(x_gh2), str(skel_path), rb3_bones, str(build_dir), str(game_dir))
            for r in rows
        ]
        workers = max(1, int(jobs))
        done = 0
        if workers == 1:
            for t in tasks:
                prefab, err = _build_one_gh2_worker(t)
                done += 1
                if err:
                    result.items_failed[prefab] = err
                    _emit_progress(on_progress, "characters", done, total, prefab, error=err)
                else:
                    result.items_built.append(prefab)
                    _emit_progress(on_progress, "characters", done, total, prefab)
        else:
            # Pre-import modules on main thread before spawning worker threads
            import ao, gh2gltf, hairphys, lengths, matlight, rb3clip, reweight  # noqa: F401
            with cf.ThreadPoolExecutor(max_workers=workers) as ex:
                futs = {ex.submit(_build_one_gh2_worker, t): t[0]["prefab"] for t in tasks}
                for fut in cf.as_completed(futs):
                    prefab, err = fut.result()
                    done += 1
                    if err:
                        result.items_failed[prefab] = err
                        _emit_progress(on_progress, "characters", done, total, prefab, error=err)
                    else:
                        result.items_built.append(prefab)
                        _emit_progress(on_progress, "characters", done, total, prefab)

        result.items_built.sort()

        # 5. Floor & drum seat sidecar adjustments
        if result.items_built:
            _apply_floor_and_seat_pass(rows, set(result.items_built), x_rb3, skel_path, game_dir)

    # Record all output files
    written = sorted(p for p in game_dir.rglob("*") if p.is_file())
    result.files = _record_files(out_root, written)
    return result


def build_gh3_family_characters(
    copy: Copy,
    game_id: str,
    out_root: Path,
    *,
    rb3_source: Rb3Source,
    jobs: int = 1,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    """Build all Guitar Hero III (23) or Guitar Hero: Aerosmith (6) characters into `<out_root>/game/`."""
    _ensure_gh_path()
    import gh3_meta
    from content_import.gh.milo_writer import load_rb3_bone_names

    gh3_meta.use(game_id)
    out_root = Path(out_root)
    game_dir = out_root / "game"
    result = AssetBuildResult()

    with tempfile.TemporaryDirectory(prefix=f"band3_{game_id}_") as tmp_s:
        tmp = Path(tmp_s)
        x_gh3 = tmp / f"x_{game_id}"
        x_rb3 = tmp / "x_rb3"
        build_dir = tmp / "build"

        # 1. Materialize required GH3 / GH:A paks from disc
        wanted_lower = {
            "data/compressed/pak/qb.pak.xen",
            "data/compressed/pak/qb.pab.xen",
            "data/compressed/zones/global.pak.xen",
            "data/compressed/zones/global.pab.xen",
        }
        for pak_name in gh3_meta.ROSTER:
            wanted_lower.add(f"data/compressed/pak/{pak_name.lower()}.pak.xen")
            wanted_lower.add(f"data/compressed/pak/{pak_name.lower()}.pab.xen")

        disc_list = set(copy.list_disc())
        for rel in sorted(wanted_lower & disc_list):
            # Preserve expected uppercase DATA/COMPRESSED/{PAK,ZONES} layout for gh3_meta/gh3gltf
            parts = rel.split("/")
            parts_fixed = [p.upper() if i < 3 else p for i, p in enumerate(parts)]
            dst = x_gh3 / Path(*parts_fixed)
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(copy.read_disc(rel))

        # 2. Metadata (names, photo portraits, BandCharDesc)
        rows = gh3_meta.table(str(x_gh3))
        gh3_meta.write_game(rows, str(game_dir), extract=str(x_gh3))

        # 3. Materialize RB3 skeleton, collides, and animation clips
        genders = {r["gender"] for r in rows}
        skel_path = _materialize_rb3(rb3_source, x_rb3, genders)
        rb3_bones = load_rb3_bone_names(skel_path)

        # 4. Convert each outfit
        total = len(rows)
        tasks = [
            (r, game_id, str(x_gh3), str(skel_path), rb3_bones, str(build_dir), str(game_dir))
            for r in rows
        ]
        workers = max(1, int(jobs))
        done = 0
        if workers == 1:
            for t in tasks:
                prefab, err = _build_one_gh3_worker(t)
                done += 1
                if err:
                    result.items_failed[prefab] = err
                    _emit_progress(on_progress, "characters", done, total, prefab, error=err)
                else:
                    result.items_built.append(prefab)
                    _emit_progress(on_progress, "characters", done, total, prefab)
        else:
            import ao, gh2gltf, gh3gltf, hairphys, lengths, matlight, rb3clip, render, reweight  # noqa: F401
            with cf.ThreadPoolExecutor(max_workers=workers) as ex:
                futs = {ex.submit(_build_one_gh3_worker, t): t[0]["prefab"] for t in tasks}
                for fut in cf.as_completed(futs):
                    prefab, err = fut.result()
                    done += 1
                    if err:
                        result.items_failed[prefab] = err
                        _emit_progress(on_progress, "characters", done, total, prefab, error=err)
                    else:
                        result.items_built.append(prefab)
                        _emit_progress(on_progress, "characters", done, total, prefab)

        result.items_built.sort()

        # 5. Floor & drum seat sidecar adjustments
        if result.items_built:
            _apply_floor_and_seat_pass(rows, set(result.items_built), x_rb3, skel_path, game_dir)

    written = sorted(p for p in game_dir.rglob("*") if p.is_file())
    result.files = _record_files(out_root, written)
    return result
