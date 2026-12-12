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
GHWT_CHARACTERS_RECIPE_VERSION = 1
GHM_CHARACTERS_RECIPE_VERSION = 2
GHVH_CHARACTERS_RECIPE_VERSION = 2
GH5_CHARACTERS_RECIPE_VERSION = 2
GHWOR_CHARACTERS_RECIPE_VERSION = 1
BH_CHARACTERS_RECIPE_VERSION = 2

_GH_DIR = str(Path(__file__).resolve().parents[1] / "gh")
_GHWT_DIR = str(Path(__file__).resolve().parents[1] / "ghwt")
_CUSTOM_REL = ("char", "main", "custom", "characters")
_DELUXE_IMG_REL = ("char", "prefab", "images", "gen")


def _ensure_gh_path() -> None:
    if _GH_DIR not in sys.path:
        sys.path.insert(0, _GH_DIR)


def _ensure_ghwt_path() -> None:
    _ensure_gh_path()
    if _GHWT_DIR not in sys.path:
        sys.path.insert(0, _GHWT_DIR)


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


# ------------------------------------------------------------------ GHWT (10 talents + 18 story chars)

_GHWT_HAIR_AUTO = {"ozzy", "hayleywilliams", "tednugent"}
_GHWT_CLOTH_AUTO = {"tednugent"}
_GHWT_LEG_SMOOTH = {"billy": 2, "ozzy": 7, "travisbarker": 12, "zakkwylde": 7}
_GHWT_PANELS = {
    "ozzy": {"panels": "smooth", "leg_smooth": 7, "crotch": {}},
    "zakkwylde": {
        "panels": "thigh",
        "leg_smooth": 0,
        "panel_field": {"W": 4.5, "p_front": 0.2, "p_back": 0.6, "knee": 0.0},
    },
}
_GHWT_PORTRAIT_TOP = 96


def _render_ghwt_portrait(glb_path: Path, skel_path: Path, row: dict, game_dir: Path) -> None:
    """Render a front-view portrait matching tools/ghwt/dropin.py (`PORTRAIT_TOP = 96`)."""
    import numpy as np
    from PIL import Image

    _ensure_ghwt_path()
    import ghwt_meta
    import render

    js, binc = render.load_glb(str(glb_path))
    tris = render.gather(js, binc, worlds=render.rest_worlds(js, str(skel_path)))
    img = render.render(tris, "front", 520, ((-20.0, 20.0), (-2.0, 78.0)))
    rgba = np.dstack([img, np.where((img == 235).all(-1), 0, 255).astype(np.uint8)])
    pic = Image.fromarray(rgba, "RGBA").resize((256, 480), Image.LANCZOS)
    canvas = np.zeros((512, 256, 4), np.uint8)
    canvas[_GHWT_PORTRAIT_TOP:] = np.asarray(pic)[:512 - _GHWT_PORTRAIT_TOP]
    ghwt_meta.write_portrait(row, str(game_dir), canvas)


def _collect_ghwt_car_disc_paths(db, story_slugs: list[str], disc_set: set[str]) -> set[str]:
    """Collect the exact subset of CAR `.skin.xen`, `.tex.xen`, and swap `.img.xen` disc paths
    referenced by the 18 GHWT story presets so we don't extract hundreds of unused CAS files."""
    import car
    import ghwt_meta

    wanted: set[str] = set()

    def add_mesh(mesh_val) -> None:
        if not mesh_val:
            return
        rel = str(mesh_val).replace("\\", "/").lstrip("/")
        skin_rel = f"data/compressed/{rel}.xen".lower()
        if skin_rel in disc_set:
            wanted.add(skin_rel)
        if skin_rel.endswith(".skin.xen"):
            tex_rel = skin_rel[:-len(".skin.xen")] + ".tex.xen"
            if tex_rel in disc_set:
                wanted.add(tex_rel)

    def add_swaps(opt) -> None:
        if opt is None:
            return
        for kk in ("replace", "replace2", "replace3", "replace4", "replace5"):
            if not opt.get(kk):
                continue
            w = opt.get("with" + kk[7:])
            if not w:
                continue
            p = str(w).replace("\\", "/").lstrip("/")
            for ext in (".dds", ".img", ".tga", ".png"):
                if p.lower().endswith(ext):
                    p = p[:-len(ext)]
            img_rel = f"data/compressed/{p}.img.xen".lower()
            if img_rel in disc_set:
                wanted.add(img_rel)

    for slug in story_slugs:
        preset_name = ghwt_meta.STORY[slug][0]
        p = db.preset(preset_name)
        app = p.get("appearance")
        body_item = app.get("cas_body")
        if body_item is not None:
            bopt = db.option("cas_body", body_item.get("desc_id"))
            if bopt is not None:
                add_mesh(bopt.get("mesh"))
                add_mesh(bopt.get("deform_mesh"))
                add_swaps(bopt)
        for slot, d, opt, _item in car.appearance_rows(db, p):
            if slot in ("cas_body", "cas_physique") or d is None or str(d) == "None" or opt is None:
                continue
            add_mesh(opt.get("mesh"))
            add_mesh(opt.get("deform_mesh"))
            add_swaps(opt)
    return wanted


def _build_one_ghwt_worker(args: tuple) -> tuple[str, str | None]:
    """Convert one GHWT talent or story character into game_dir; returns (prefab, error_or_None)."""
    (
        row,
        extract_dir_s,
        skel_path_s,
        rb3_bones,
        build_dir_s,
        game_dir_s,
        names,
        db,
        acc_pak,
        global_tex_dicts,
    ) = args
    prefab = row["prefab"]
    talent = row["talent"]
    dn = row["dir"]
    gender = row["gender"]
    try:
        _ensure_ghwt_path()
        import ao
        import carbuild
        import gh2gltf
        import ghwt_meta
        import ghwtgltf
        import hairphys
        import lengths as lengths_mod
        import matlight
        from content_import.gh.milo_writer import convert_glb_to_milo

        build_dir = Path(build_dir_s) / dn
        build_dir.mkdir(parents=True, exist_ok=True)
        glb = build_dir / f"{prefab}.glb"
        milo_tmp = build_dir / f"{prefab}.milo_xbox"

        if row.get("story"):
            ex = carbuild.export(
                row["preset"],
                str(glb),
                extract_dir_s,
                skel_path_s,
                face=ghwt_meta.STORY_FACE.get(talent, "nomouth"),
                reweight="hair",
                lip_damp=0.5,
                brows=ghwtgltf.DEFAULT_BROWS,
                hair="physics" if talent in ghwt_meta.STORY_HAIR else "rigid",
                db=db,
                names=names,
                acc_pak=acc_pak,
                global_tex_dicts=global_tex_dicts,
            )
        else:
            pk = dict(_GHWT_PANELS.get(talent, {}))
            leg_smooth = pk.pop("leg_smooth", _GHWT_LEG_SMOOTH.get(talent, 0))
            ex = ghwtgltf.export(
                talent,
                str(glb),
                extract_dir_s,
                "gh3",
                skel_path_s,
                gender,
                names=names,
                global_tex_dicts=global_tex_dicts,
                reweight="hair",
                lip_damp=0.5,
                brows=ghwtgltf.DEFAULT_BROWS,
                coat_pelvis=ghwtgltf.DEFAULT_COAT_PELVIS,
                hair="physics" if talent in _GHWT_HAIR_AUTO else "rigid",
                cloth="physics" if talent in _GHWT_CLOTH_AUTO else "rigid",
                leg_smooth=leg_smooth,
                **pk,
            )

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

        rb3 = gh2gltf.Skeleton(skel_path_s, gender)
        loc = lengths_mod.local_translations(
            lengths_mod.glb_worlds(str(glb)),
            lengths_mod.parent_fn(rb3),
            lengths_mod.SETS["full"],
            rb3.world,
        )
        dst_len = gen_dir / f"{prefab}{lengths_mod.EXT}"
        lengths_mod.write(str(dst_len), loc, f"{prefab}, full set ({gender} rest)")

        _render_ghwt_portrait(glb, Path(skel_path_s), row, game_dir)
        return prefab, None
    except Exception as exc:  # noqa: BLE001
        return prefab, f"{type(exc).__name__}: {exc}"


def build_ghwt_characters(
    copy: Copy,
    out_root: Path,
    *,
    rb3_source: Rb3Source,
    jobs: int = 1,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    """Build all 28 Guitar Hero World Tour characters (10 talents + 18 story chars) into `<out_root>/game/`."""
    _ensure_ghwt_path()
    import car
    import ghwt_meta
    import names as wtnames
    import wtpak
    import wtskel
    import wttex
    from content_import.gh.milo_writer import load_rb3_bone_names

    out_root = Path(out_root)
    game_dir = out_root / "game"
    result = AssetBuildResult()

    with tempfile.TemporaryDirectory(prefix="band3_ghwt_") as tmp_s:
        tmp = Path(tmp_s)
        x_ghwt = tmp / "x_ghwt"
        x_rb3 = tmp / "x_rb3"
        build_dir = tmp / "build"

        disc_list = copy.list_disc()
        disc_set = set(disc_list)

        def materialize(rel_lower: str) -> None:
            parts = rel_lower.split("/")
            # Preserve uppercase DATA/COMPRESSED/{PAK,ZONES,MODELS/TALENT,...} expected by ghwt tools
            parts_fixed = [p.upper() if i < 2 else p for i, p in enumerate(parts)]
            if len(parts_fixed) >= 3 and parts_fixed[2] in ("pak", "zones", "models", "tex"):
                parts_fixed[2] = parts_fixed[2].upper()
            if len(parts_fixed) >= 4 and parts_fixed[2] == "MODELS" and parts_fixed[3] in ("talent", "car"):
                parts_fixed[3] = parts_fixed[3].upper()
            dst = x_ghwt / Path(*parts_fixed)
            if not dst.is_file():
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(copy.read_disc(rel_lower))

        # 1. Stage A: core paks + 10 talent skins/textures
        core_exact = {
            "data/compressed/pak/qb.pak.xen",
            "data/compressed/pak/qb.pab.xen",
            "data/compressed/zones/global.pak.xen",
            "data/compressed/zones/global.pab.xen",
            "data/compressed/pak/global_model_tex.pak.xen",
            "data/compressed/pak/dbg.pak.xen",
            "data/compressed/pak/cas_acc_bones.pak.xen",
        }
        for rel in sorted(core_exact & disc_set):
            materialize(rel)
        for rel in sorted(p for p in disc_list if p.startswith("data/compressed/models/talent/")):
            materialize(rel)

        # Parse dbg names, CAR QB database, global textures, accessory skeletons, and global.pak ONCE
        dbg_pak = str(x_ghwt / "DATA" / "COMPRESSED" / "PAK" / "dbg.pak.xen")
        gpak = str(x_ghwt / "DATA" / "COMPRESSED" / "ZONES" / "global.pak.xen")
        gtex = str(x_ghwt / "DATA" / "COMPRESSED" / "PAK" / "global_model_tex.pak.xen")
        acc_pak_path = str(x_ghwt / "DATA" / "COMPRESSED" / "PAK" / "cas_acc_bones.pak.xen")

        wt_names = wtnames.from_dbg(dbg_pak) if os.path.isfile(dbg_pak) else {}
        db = car.Db(str(x_ghwt), names=wt_names)
        global_tex_dicts = wttex.load_global(gtex) if os.path.isfile(gtex) else []
        acc_pak = (
            {e.full: e for e in wtpak.Pak(acc_pak_path).entries if e.ext() == ".ske"}
            if os.path.isfile(acc_pak_path)
            else {}
        )
        # Pre-warm wtskel pak cache on main thread before spawning workers
        wtskel._pak(gpak)

        # 2. Stage B: materialize only the exact CAR meshes, textures, and swaps used by the 18 story presets
        car_files = _collect_ghwt_car_disc_paths(db, list(ghwt_meta.STORY_ROSTER), disc_set)
        for rel in sorted(car_files):
            materialize(rel)

        # 3. Metadata (BandCharDesc + names_ghwt.txt for all 28 characters)
        all_talents = list(ghwt_meta.ROSTER) + list(ghwt_meta.STORY_ROSTER)
        rows = [ghwt_meta.row(t) for t in all_talents]
        for r in rows:
            ghwt_meta.write_desc(r, str(game_dir))
        ghwt_meta.write_names(rows, str(game_dir))

        # 4. Materialize RB3 skeleton, collides, and animation clips
        genders = {r["gender"] for r in rows}
        skel_path = _materialize_rb3(rb3_source, x_rb3, genders)
        rb3_bones = load_rb3_bone_names(skel_path)

        # 5. Convert all 28 characters
        total = len(rows)
        tasks = [
            (
                r,
                str(x_ghwt),
                str(skel_path),
                rb3_bones,
                str(build_dir),
                str(game_dir),
                wt_names,
                db,
                acc_pak,
                global_tex_dicts,
            )
            for r in rows
        ]
        workers = max(1, int(jobs))
        done = 0
        if workers == 1:
            for t in tasks:
                prefab, err = _build_one_ghwt_worker(t)
                done += 1
                if err:
                    result.items_failed[prefab] = err
                    _emit_progress(on_progress, "characters", done, total, prefab, error=err)
                else:
                    result.items_built.append(prefab)
                    _emit_progress(on_progress, "characters", done, total, prefab)
        else:
            import ao, carbuild, gh2gltf, ghwtgltf, hairphys, lengths, matlight, rb3clip, render  # noqa: F401
            with cf.ThreadPoolExecutor(max_workers=workers) as ex:
                futs = {ex.submit(_build_one_ghwt_worker, t): t[0]["prefab"] for t in tasks}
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

        # 6. Floor & drum seat sidecar adjustments
        if result.items_built:
            _apply_floor_and_seat_pass(rows, set(result.items_built), x_rb3, skel_path, game_dir)

    written = sorted(p for p in game_dir.rglob("*") if p.is_file())
    result.files = _record_files(out_root, written)
    return result


# ------------------------------------------------------------------ GH: Metallica / Van Halen / GH5 / WoR / Band Hero

def _build_one_gh5_family_worker(args: tuple) -> tuple[str, str | None]:
    """Convert one GH:M / GH:VH / GH5 / GH:WoR / Band Hero character into game_dir; returns (prefab, error_or_None)."""
    (
        row,
        panels_kw,
        hair_mode,
        extract_dir_s,
        skel_path_s,
        rb3_bones,
        build_dir_s,
        game_dir_s,
        names,
        global_tex_dicts,
    ) = args
    prefab = row["prefab"]
    talent = row["talent"]
    dn = row["dir"]
    gender = row["gender"]
    try:
        _ensure_ghwt_path()
        import ao
        import gh2gltf
        import ghwtgltf
        import hairphys
        import lengths as lengths_mod
        import matlight
        from content_import.gh.milo_writer import convert_glb_to_milo

        build_dir = Path(build_dir_s) / dn
        build_dir.mkdir(parents=True, exist_ok=True)
        glb = build_dir / f"{prefab}.glb"
        milo_tmp = build_dir / f"{prefab}.milo_xbox"

        pk = dict(panels_kw)
        leg_smooth = pk.pop("leg_smooth", 0)
        ex = ghwtgltf.export(
            talent,
            str(glb),
            extract_dir_s,
            "gh3",
            skel_path_s,
            gender,
            names=names,
            skel_name=row.get("skeleton"),
            global_tex_dicts=global_tex_dicts,
            reweight="hair",
            lip_damp=0.5,
            brows=ghwtgltf.DEFAULT_BROWS,
            coat_pelvis=ghwtgltf.DEFAULT_COAT_PELVIS,
            hair=hair_mode,
            cloth="rigid",
            leg_smooth=leg_smooth,
            **pk,
        )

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

        rb3 = gh2gltf.Skeleton(skel_path_s, gender)
        loc = lengths_mod.local_translations(
            lengths_mod.glb_worlds(str(glb)),
            lengths_mod.parent_fn(rb3),
            lengths_mod.SETS["full"],
            rb3.world,
        )
        dst_len = gen_dir / f"{prefab}{lengths_mod.EXT}"
        lengths_mod.write(str(dst_len), loc, f"{prefab}, full set ({gender} rest)")

        _render_ghwt_portrait(glb, Path(skel_path_s), row, game_dir)
        return prefab, None
    except Exception as exc:  # noqa: BLE001
        return prefab, f"{type(exc).__name__}: {exc}"


def build_gh5_family_characters(
    copy: Copy,
    game_id: str,
    out_root: Path,
    *,
    rb3_source: Rb3Source,
    jobs: int = 1,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    """Build curated GH5 (15), Warriors of Rock (22), or Band Hero (17) characters into `<out_root>/game/`.

    Streams only the needed `.skin`/`.tex`/`.ske` entries out of `cas_pieces.pab.xen` via
    `Copy.read_disc_slice()` so we never copy the 500-640 MB `.pab.xen` archive to temp disk.
    """
    _ensure_ghwt_path()
    import chnk
    import g5pak
    import games as wt_games
    import ghwt_meta
    import names as wtnames
    import wtpak
    import wtskel
    import wttex
    from content_import.gh.milo_writer import load_rb3_bone_names

    g = wt_games.GAMES[game_id]
    curated = list(g.curated or g.talents)
    full_roster = list(g.talents)
    wanted_stems = {t.lower() for t in curated}
    wanted_skels = {g.talents[t][1].lower() for t in curated}

    out_root = Path(out_root)
    game_dir = out_root / "game"
    result = AssetBuildResult()

    with tempfile.TemporaryDirectory(prefix=f"band3_{game_id}_") as tmp_s:
        tmp = Path(tmp_s)
        x_dir = tmp / f"x_{game_id}"
        x_rb3 = tmp / "x_rb3"
        build_dir = tmp / "build"
        comp_dir = x_dir / "DATA" / "COMPRESSED"
        talent_dir = comp_dir / "MODELS" / "TALENT"
        skel_dir = comp_dir / "SKELETONS"
        talent_dir.mkdir(parents=True, exist_ok=True)
        skel_dir.mkdir(parents=True, exist_ok=True)

        disc_set = set(copy.list_disc())

        # 1. Materialize only the tiny core paks (~5-8 MB total)
        for rel, dst in (
            ("data/compressed/zones/global.pak.xen", comp_dir / "ZONES" / "global.pak.xen"),
            ("data/compressed/pak/global_model_tex.pak.xen", comp_dir / "PAK" / "global_model_tex.pak.xen"),
            ("data/compressed/pak/global_rag_skel.pak.xen", comp_dir / "PAK" / "global_rag_skel.pak.xen"),
            ("data/compressed/pak/dbg.pak.xen", comp_dir / "PAK" / "dbg.pak.xen"),
        ):
            if rel in disc_set:
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(copy.read_disc(rel))

        dbg_pak = str(comp_dir / "PAK" / "dbg.pak.xen")
        gpak = str(comp_dir / "ZONES" / "global.pak.xen")
        gtex = str(comp_dir / "PAK" / "global_model_tex.pak.xen")
        rag_pak = str(comp_dir / "PAK" / "global_rag_skel.pak.xen")

        wt_names = wtnames.from_dbg(dbg_pak) if os.path.isfile(dbg_pak) else {}
        global_tex_dicts = wttex.load_global(gtex) if os.path.isfile(gtex) else []
        if os.path.isfile(gpak):
            wtskel._pak(gpak)

        # 2. Stream ONLY the curated characters' .skin/.tex and needed .ske entries from cas_pieces / cas_globalarchive
        for arch_name in ("cas_pieces", "cas_globalarchive"):
            pak_rel = f"data/pak/archive/{arch_name}.pak.xen"
            pab_rel = f"data/pak/archive/{arch_name}.pab.xen"
            if pak_rel not in disc_set or pab_rel not in disc_set:
                continue
            arch = g5pak.Archive(
                pak_bytes=copy.read_disc(pak_rel),
                read_slice=lambda off, sz, _pab=pab_rel: copy.read_disc_slice(_pab, off, sz),
            )
            for e in arch.entries:
                fn = wt_names.get(e.full, "").replace("\\", "/").lower()
                if not fn:
                    continue
                base = os.path.basename(fn)
                ext = e.ext()
                if ext in (".skin", ".tex") and ("/gh_rockers/" in fn or "/talent/" in fn):
                    stem = base[:-len(ext + ".xen")] if base.endswith(ext + ".xen") else os.path.splitext(base)[0]
                    if stem in wanted_stems:
                        (talent_dir / base).write_bytes(e.read())
                elif ext == ".ske" and "/skeletons/gh_" in fn:
                    stem = base[:-len(".ske.xen")] if base.endswith(".ske.xen") else os.path.splitext(base)[0]
                    if stem in wanted_skels:
                        (skel_dir / base).write_bytes(e.read())

        if os.path.isfile(rag_pak):
            for e in wtpak.Pak(rag_pak).entries:
                fn = wt_names.get(e.full, "").replace("\\", "/").lower()
                if e.ext() == ".ske" and "/skeletons/gh_" in fn:
                    base = os.path.basename(fn)
                    stem = base[:-len(".ske.xen")] if base.endswith(".ske.xen") else os.path.splitext(base)[0]
                    if stem in wanted_skels:
                        (skel_dir / base).write_bytes(chnk.decompress(e.data))

        # 3. Metadata (BandCharDesc for curated chars, names_<game>.txt for full roster)
        rows = [ghwt_meta.row(t, game_id) for t in curated]
        for r in rows:
            ghwt_meta.write_desc(r, str(game_dir))
        ghwt_meta.write_names(
            [ghwt_meta.row(t, game_id) for t in full_roster],
            str(game_dir),
            g.names_file,
        )

        # 4. Materialize RB3 skeleton, collides, and animation clips
        genders = {r["gender"] for r in rows}
        skel_path = _materialize_rb3(rb3_source, x_rb3, genders)
        rb3_bones = load_rb3_bone_names(skel_path)

        # 5. Convert all curated characters
        total = len(rows)
        hair_auto = set(g.hair_auto)
        tasks = [
            (
                r,
                dict(g.panels.get(r["talent"], g.panels_default)),
                "physics" if r["talent"] in hair_auto else "rigid",
                str(x_dir),
                str(skel_path),
                rb3_bones,
                str(build_dir),
                str(game_dir),
                wt_names,
                global_tex_dicts,
            )
            for r in rows
        ]
        workers = max(1, int(jobs))
        done = 0
        if workers == 1:
            for t in tasks:
                prefab, err = _build_one_gh5_family_worker(t)
                done += 1
                if err:
                    result.items_failed[prefab] = err
                    _emit_progress(on_progress, "characters", done, total, prefab, error=err)
                else:
                    result.items_built.append(prefab)
                    _emit_progress(on_progress, "characters", done, total, prefab)
        else:
            import ao, gh2gltf, ghwtgltf, hairphys, lengths, matlight, rb3clip, render  # noqa: F401
            with cf.ThreadPoolExecutor(max_workers=workers) as ex:
                futs = {ex.submit(_build_one_gh5_family_worker, t): t[0]["prefab"] for t in tasks}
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

        # 6. Floor & drum seat sidecar adjustments
        if result.items_built:
            _apply_floor_and_seat_pass(rows, set(result.items_built), x_rb3, skel_path, game_dir)

    written = sorted(p for p in game_dir.rglob("*") if p.is_file())
    result.files = _record_files(out_root, written)
    return result


def build_ghm_family_characters(
    copy: Copy,
    game_id: str,
    out_root: Path,
    *,
    rb3_source: Rb3Source,
    jobs: int = 1,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    """Build Guitar Hero: Metallica (16) or Guitar Hero: Van Halen (8) characters into `<out_root>/game/`.

    Both run World Tour's engine with talent skins/textures packed as GZ entries inside
    `DATA/PAK/CAS/cas_full_parts.pak.xen` and rocker skeletons in `DATA/COMPRESSED/ZONES/global.pak/.pab`.
    """
    _ensure_ghwt_path()
    import games as wt_games
    import ghwt_meta
    import names as wtnames
    import wtpak
    import wtskel
    import wttex
    from content_import.gh.milo_writer import load_rb3_bone_names

    g = wt_games.GAMES[game_id]
    roster = list(g.curated or g.talents)
    full_roster = list(g.talents)
    wanted_stems = {t.lower() for t in roster}

    out_root = Path(out_root)
    game_dir = out_root / "game"
    result = AssetBuildResult()

    with tempfile.TemporaryDirectory(prefix=f"band3_{game_id}_") as tmp_s:
        tmp = Path(tmp_s)
        x_dir = tmp / f"x_{game_id}"
        x_rb3 = tmp / "x_rb3"
        build_dir = tmp / "build"
        comp_dir = x_dir / "DATA" / "COMPRESSED"
        talent_dir = comp_dir / "MODELS" / "TALENT"
        cas_dir = x_dir / "DATA" / "PAK" / "CAS"
        talent_dir.mkdir(parents=True, exist_ok=True)
        cas_dir.mkdir(parents=True, exist_ok=True)

        disc_set = set(copy.list_disc())

        # 1. Materialize core paks + cas_full_parts (holds all talent .skin/.tex GZ entries)
        for rel, dst in (
            ("data/compressed/zones/global.pak.xen", comp_dir / "ZONES" / "global.pak.xen"),
            ("data/compressed/zones/global.pab.xen", comp_dir / "ZONES" / "global.pab.xen"),
            ("data/compressed/pak/global_model_tex.pak.xen", comp_dir / "PAK" / "global_model_tex.pak.xen"),
            ("data/compressed/pak/dbg.pak.xen", comp_dir / "PAK" / "dbg.pak.xen"),
            ("data/pak/cas/cas_full_parts.pak.xen", cas_dir / "cas_full_parts.pak.xen"),
            ("data/pak/cas/cas_full_parts.pab.xen", cas_dir / "cas_full_parts.pab.xen"),
        ):
            if rel in disc_set:
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(copy.read_disc(rel))

        dbg_pak = str(comp_dir / "PAK" / "dbg.pak.xen")
        gpak = str(comp_dir / "ZONES" / "global.pak.xen")
        gtex = str(comp_dir / "PAK" / "global_model_tex.pak.xen")
        cas_pak = str(cas_dir / "cas_full_parts.pak.xen")

        wt_names = wtnames.from_dbg(dbg_pak) if os.path.isfile(dbg_pak) else {}
        global_tex_dicts = wttex.load_global(gtex) if os.path.isfile(gtex) else []
        if os.path.isfile(gpak):
            wtskel._pak(gpak)

        # 2. Unpack only the roster's talent .skin/.tex entries into DATA/COMPRESSED/MODELS/TALENT
        if os.path.isfile(cas_pak):
            for e in wtpak.Pak(cas_pak).entries:
                fn = (e.filename or wt_names.get(e.full, "")).replace("\\", "/").lower()
                ext = e.ext()
                if "/talent/" not in fn or ext not in (".skin", ".tex"):
                    continue
                base = os.path.basename(fn)
                stem = base[:-len(ext + ".xen")] if base.endswith(ext + ".xen") else os.path.splitext(base)[0]
                if stem in wanted_stems:
                    (talent_dir / base).write_bytes(e.data)

        # 3. Metadata (BandCharDesc + names_<game>.txt)
        rows = [ghwt_meta.row(t, game_id) for t in roster]
        for r in rows:
            ghwt_meta.write_desc(r, str(game_dir))
        ghwt_meta.write_names(
            [ghwt_meta.row(t, game_id) for t in full_roster],
            str(game_dir),
            g.names_file,
        )

        # 4. Materialize RB3 skeleton, collides, and animation clips
        genders = {r["gender"] for r in rows}
        skel_path = _materialize_rb3(rb3_source, x_rb3, genders)
        rb3_bones = load_rb3_bone_names(skel_path)

        # 5. Convert all characters
        total = len(rows)
        hair_auto = set(g.hair_auto)
        tasks = [
            (
                r,
                dict(g.panels.get(r["talent"], g.panels_default)),
                "physics" if r["talent"] in hair_auto else "rigid",
                str(x_dir),
                str(skel_path),
                rb3_bones,
                str(build_dir),
                str(game_dir),
                wt_names,
                global_tex_dicts,
            )
            for r in rows
        ]
        workers = max(1, int(jobs))
        done = 0
        if workers == 1:
            for t in tasks:
                prefab, err = _build_one_gh5_family_worker(t)
                done += 1
                if err:
                    result.items_failed[prefab] = err
                    _emit_progress(on_progress, "characters", done, total, prefab, error=err)
                else:
                    result.items_built.append(prefab)
                    _emit_progress(on_progress, "characters", done, total, prefab)
        else:
            import ao, gh2gltf, ghwtgltf, hairphys, lengths, matlight, rb3clip, render  # noqa: F401
            with cf.ThreadPoolExecutor(max_workers=workers) as ex:
                futs = {ex.submit(_build_one_gh5_family_worker, t): t[0]["prefab"] for t in tasks}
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

        # 6. Floor & drum seat sidecar adjustments
        if result.items_built:
            _apply_floor_and_seat_pass(rows, set(result.items_built), x_rb3, skel_path, game_dir)

    written = sorted(p for p in game_dir.rglob("*") if p.is_file())
    result.files = _record_files(out_root, written)
    return result
