"""Rock Band 1 & Rock Band 2 game-layer asset builders (no listings/ needed).

Builds into `<out_root>/game/` directly from `Copy` (GoD/ISO/extracted) and
`Rb3Source` (RB3 main ARK v6 + optional Deluxe patch ARK v6):
  - movies:     videos/rb1/*.bik or videos/rb2/*.bik
  - sounds:     sfx/classic/gen/ingame_bank.milo_xbox
  - venues:     world/venue/{small_club,big_club,arena,theater,rb1|rb2}/ + ui/resource/fonts/gen/
  - clothes:    char/main/{torso,legs,feet,hands,hair,facehair}/ + char/main/classic/clothes.txt
  - characters: char/main/classic/characters/gen/prefab_classic_*

Every builder returns `AssetBuildResult` (items_built, items_skipped,
items_failed, files=[BuiltFile(relpath, sha256, size)]), emits `@@IMPORT`
progress events, isolates per-item failures, and produces deterministic output.
"""
from __future__ import annotations

import collections
from dataclasses import dataclass, field
import difflib
import hashlib
import os
from pathlib import Path
import posixpath
import re
import shutil
import struct
import sys
import tempfile
from typing import Callable

from ..dtb import decrypt, parse_dtb
from ..sources.copy import Copy
from ..sources.rb3 import Rb3Source
from .songs import BuiltFile

MOVIES_RECIPE_VERSION = 1
SOUNDS_RECIPE_VERSION = 1
VENUES_RECIPE_VERSION = 1
CLOTHES_RECIPE_VERSION = 1
CHARACTERS_RECIPE_VERSION = 1

_RB12_DIR = str(Path(__file__).resolve().parents[1] / "rb12")


def _ensure_rb12_path() -> None:
    if _RB12_DIR not in sys.path:
        sys.path.insert(0, _RB12_DIR)


@dataclass
class AssetBuildResult:
    items_built: list[str] = field(default_factory=list)
    items_skipped: list[str] = field(default_factory=list)
    items_failed: dict[str, str] = field(default_factory=dict)
    files: list[BuiltFile] = field(default_factory=list)


def _sha256_file(path: Path) -> tuple[str, int]:
    h = hashlib.sha256()
    total = 0
    with path.open("rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
            total += len(chunk)
    return h.hexdigest(), total


def _record_files(out_root: Path, paths: list[Path]) -> list[BuiltFile]:
    seen: set[str] = set()
    built: list[BuiltFile] = []
    for p in sorted(paths, key=lambda x: x.as_posix().lower()):
        if not p.is_file():
            continue
        rel = p.relative_to(out_root).as_posix()
        if rel in seen:
            continue
        seen.add(rel)
        sha, size = _sha256_file(p)
        built.append(BuiltFile(relpath=rel, sha256=sha, size=size))
    return built


def _collect_tree_files(root: Path) -> list[Path]:
    if not root.is_dir():
        return []
    return sorted(p for p in root.rglob("*") if p.is_file())


def _parse_dtb_bytes(raw: bytes) -> list:
    for cand in (raw,):
        try:
            return parse_dtb(decrypt(cand))
        except Exception:  # noqa: BLE001
            pass
    return parse_dtb(raw)


def _write_bytes(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def _emit_progress(
    on_progress: Callable[[dict], None] | None,
    type_id: str,
    done: int,
    total: int,
    item: str,
    *,
    error: str | None = None,
    skipped: str | None = None,
) -> None:
    if not on_progress:
        return
    ev: dict = {
        "stage": "progress",
        "type": type_id,
        "done": done,
        "total": total,
        "item": item,
    }
    if error:
        ev["error"] = error
    if skipped:
        ev["skipped"] = skipped
    on_progress(ev)


# ---------------------------------------------------------------------------
# Movies
# ---------------------------------------------------------------------------

_GAME_MOVIES: dict[int, tuple[tuple[str, str], ...]] = {
    1: (
        ("videos/rb_cinematic.bik", "game/videos/rb1/rb_cinematic.bik"),
        ("videos/rb_endcredits.bik", "game/videos/rb1/rb_endcredits.bik"),
    ),
    2: (
        ("videos/rb2_cinematic.bik", "game/videos/rb2/rb2_cinematic.bik"),
        ("videos/rb2_endcredits.bik", "game/videos/rb2/rb2_endcredits.bik"),
    ),
}


def build_movies(
    copy: Copy,
    game_num: int,
    out_root: Path,
    *,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    out_root = Path(out_root)
    result = AssetBuildResult()
    pairs = _GAME_MOVIES[game_num]
    written: list[Path] = []
    total = len(pairs)

    for idx, (disc_rel, out_rel) in enumerate(pairs, start=1):
        stem = posixpath.basename(disc_rel)
        try:
            data = copy.read_disc(disc_rel)
            dst = out_root / Path(*out_rel.split("/"))
            _write_bytes(dst, data)
            written.append(dst)
            result.items_built.append(stem)
            _emit_progress(on_progress, "movies", idx, total, stem)
        except Exception as exc:  # noqa: BLE001
            result.items_failed[stem] = str(exc)
            _emit_progress(on_progress, "movies", idx, total, stem, error=str(exc))

    result.files = _record_files(out_root, written)
    return result


# ---------------------------------------------------------------------------
# Classic in-game sounds
# ---------------------------------------------------------------------------


def build_sounds(
    copy: Copy,
    game_num: int,
    out_root: Path,
    *,
    rb3_source: Rb3Source | None = None,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    if rb3_source is None:
        raise ValueError("Rock Band 3 game data (--rb3) is required to build classic sounds")
    _ensure_rb12_path()
    import sfxgraft  # type: ignore  # noqa: E402

    out_root = Path(out_root)
    result = AssetBuildResult()
    bank_rel = "sfx/gen/ingame_bank.milo_xbox"
    dst = out_root / "game" / "sfx" / "classic" / "gen" / "ingame_bank.milo_xbox"

    with tempfile.TemporaryDirectory(prefix="b3ci_sfx_") as tmp:
        tmp_path = Path(tmp)
        rb3_bank = tmp_path / "rb3_ingame_bank.milo_xbox"
        old_bank = tmp_path / f"rb{game_num}_ingame_bank.milo_xbox"
        _write_bytes(rb3_bank, rb3_source.read(bank_rel))
        _write_bytes(old_bank, copy.read(bank_rel))
        m, blocks, _replace, _add, _clash, _touched = sfxgraft.build(str(rb3_bank), str(old_bank))
        dst.parent.mkdir(parents=True, exist_ok=True)
        sfxgraft.save(m, blocks, str(dst))

    result.items_built.append("ingame_bank")
    result.files = _record_files(out_root, [dst])
    _emit_progress(on_progress, "sounds", 1, 1, "ingame_bank")
    return result


# ---------------------------------------------------------------------------
# Venues (small_club, big_club, arena, theater + crowd + band-name fonts)
# ---------------------------------------------------------------------------


def _extract_label_font_map(copy: Copy) -> dict[str, str]:
    """Parse BandLabel/UILabel font type -> resource stem directly from ui/gen/ui_objects.dtb."""
    out: dict[str, str] = {}
    if not copy.exists("ui/gen/ui_objects.dtb"):
        return out
    tree = _parse_dtb_bytes(copy.read("ui/gen/ui_objects.dtb"))
    for node in tree:
        if not (isinstance(node, list) and node and node[0] in ("BandLabel", "UILabel")):
            continue
        for sub in node[1:]:
            if not (isinstance(sub, list) and sub and sub[0] == "types"):
                continue
            for t in sub[1:]:
                if not (isinstance(t, list) and t and isinstance(t[0], str)):
                    continue
                for kv in t[1:]:
                    if (
                        isinstance(kv, list)
                        and len(kv) >= 2
                        and kv[0] == "resource_file"
                        and isinstance(kv[1], str)
                    ):
                        stem = kv[1].replace("\\", "/")
                        if stem.startswith("resource/"):
                            stem = stem[len("resource/"):]
                        if stem.endswith(".milo"):
                            stem = stem[:-len(".milo")]
                        out.setdefault(t[0], stem)
    return out


def _rb3_font_stems(rb3_source: Rb3Source) -> set[str]:
    have: set[str] = set()
    for path in rb3_source.list():
        m = re.fullmatch(r"ui/resource/fonts/gen/([^/]+)\.milo_xbox", path)
        if m:
            have.add(m.group(1).lower())
    return have


def _collect_bandlabel_types(tree_root: Path, dropobjs, miloinfo, parents: set[str]) -> set[str]:
    types: set[str] = set()
    for p in sorted(tree_root.rglob("*.milo_xbox")):
        if p.name[:-len(".milo_xbox")] in parents:
            continue
        d = miloinfo.decompress(p.read_bytes())[1]
        if b"BandLabel" not in d:
            continue
        for _, _, ents, end in dropobjs.headers(d):
            segs = dropobjs.segments(d, end, len(ents))
            if segs is None or not all(
                dropobjs.rev_ok(t, struct.unpack_from(">I", d, s)[0] & 0xFFFF)
                for (t, _, _, _), (s, _) in zip(ents, segs)
            ):
                segs = dropobjs.walk_segments(d, end, ents)
            if not segs:
                continue
            for (t, _, _, _), (s, _) in zip(ents, segs):
                if t != "BandLabel":
                    continue
                r = miloinfo.R(d)
                r.p = s
                if r.u32() != 15:
                    continue
                r.u32()
                r.u32()
                r.u32()
                typ = r.s()
                if re.fullmatch(r"\w+", typ):
                    types.add(typ)
    return types


def build_venues(
    copy: Copy,
    game_num: int,
    out_root: Path,
    *,
    rb3_source: Rb3Source | None = None,
    peer_copy: Copy | None = None,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    """Build all venues (small_club, big_club, arena, theater), crowd banks/loops,
    and band-name label fonts for RB1 or RB2 into `<out_root>/game/`."""
    if rb3_source is None:
        raise ValueError("Rock Band 3 game data (--rb3) is required to build venues")
    _ensure_rb12_path()
    import crowd  # type: ignore  # noqa: E402
    import dropobjs  # type: ignore  # noqa: E402
    import fontconv  # type: ignore  # noqa: E402
    import graft  # type: ignore  # noqa: E402
    import hidegroups  # type: ignore  # noqa: E402
    import labelfix  # type: ignore  # noqa: E402
    import lightmats  # type: ignore  # noqa: E402
    import miloinfo  # type: ignore  # noqa: E402
    from labelpass import DROP, PARENTS  # type: ignore  # noqa: E402

    g = f"rb{game_num}"
    out_root = Path(out_root)
    game_dir = out_root / "game"
    venue_root = game_dir / "world" / "venue"
    old_dst = venue_root / g
    fonts_out_dir = game_dir / "ui" / "resource" / "fonts" / "gen"
    result = AssetBuildResult()

    world_prefixes = (
        "world/small_club/",
        "world/big_club/",
        "world/arena/",
        "world/theater/",
        "world/shared/",
    )

    with tempfile.TemporaryDirectory(prefix=f"b3ci_venues_{g}_") as tmp:
        tmp_root = Path(tmp)
        x_old = tmp_root / f"x_{g}"
        x_rb3 = tmp_root / "x_rb3"

        # 1. Materialize old game's world/ files into both x_<g>/world (read-only reference
        #    for lightmats/learn_revs) and <out>/game/world/venue/<g>/ (processed in place).
        old_world_files = sorted(
            p for p in copy.list() if p.startswith(world_prefixes)
        )
        for rel in old_world_files:
            data = copy.read(rel)
            _write_bytes(x_old / Path(*rel.split("/")), data)
            sub_rel = rel[len("world/"):]
            _write_bytes(old_dst / Path(*sub_rel.split("/")), data)

        # Learn object revisions from this game's world milos
        milo_files = sorted(str(p) for p in (x_old / "world").rglob("*.milo_xbox"))
        dropobjs.learn_revs(milo_files)

        # Determine which venues exist in this copy
        venue_jobs: list[tuple[str, str]] = []
        for cls in ("small_club", "big_club", "arena", "theater"):
            cls_dir = x_old / "world" / cls
            if not cls_dir.is_dir():
                continue
            for child in sorted(cls_dir.iterdir()):
                if child.is_dir() and re.fullmatch(rf"{cls}_\d+", child.name):
                    if (old_dst / cls / child.name / "gen" / f"{child.name}.milo_xbox").is_file():
                        venue_jobs.append((cls, child.name))

        # 2. Materialize only the needed RB3 host venues + gangly font + ingame_bank
        rb3_main_set = set(rb3_source.list_main())
        rb3_hosts_needed: set[tuple[str, str]] = {("arena", "arena_01")}
        for cls, name in venue_jobs:
            if cls == "theater":
                rb3_hosts_needed.add(("arena", "arena_01"))
            else:
                cand = f"world/venue/{cls}/{name}/gen/{name}.milo_xbox"
                host_name = name if cand in rb3_main_set else f"{cls}_01"
                rb3_hosts_needed.add((cls, host_name))
        for cls, host_name in sorted(rb3_hosts_needed):
            rel = f"world/venue/{cls}/{host_name}/gen/{host_name}.milo_xbox"
            _write_bytes(x_rb3 / Path(*rel.split("/")), rb3_source.read(rel))

        gangly_rel = "ui/resource/fonts/gen/gangly.milo_xbox"
        _write_bytes(x_rb3 / Path(*gangly_rel.split("/")), rb3_source.read(gangly_rel))
        bank_rel = "sfx/gen/ingame_bank.milo_xbox"
        _write_bytes(x_rb3 / Path(*bank_rel.split("/")), rb3_source.read(bank_rel))

        # 3. Compute label font table from RB2 (peer_copy or copy) then RB1 (copy),
        #    and discover which BandLabel font types this game's venues use.
        font_table: dict[str, str] = {}
        # Prefer RB2's ui_objects.dtb mapping when available (matches labelfonts.py),
        # then fill in any types from RB1's own ui_objects.dtb.
        font_sources: list[tuple[str, Copy]] = []
        if game_num == 2:
            font_sources.append(("rb2", copy))
            if peer_copy is not None:
                font_sources.append(("rb1", peer_copy))
        else:
            if peer_copy is not None:
                font_sources.append(("rb2", peer_copy))
            font_sources.append(("rb1", copy))

        for _src_g, src_copy in font_sources:
            for k, v in _extract_label_font_map(src_copy).items():
                font_table.setdefault(k, v)

        rb3_have_fonts = _rb3_font_stems(rb3_source)
        used_fonts = _collect_bandlabel_types(x_old / "world", dropobjs, miloinfo, PARENTS)

        # Install missing fonts and record any that cannot be supplied (fallback -> "default")
        font_fallback: dict[str, str] = {}
        template_font = str(x_rb3 / Path(*gangly_rel.split("/")))
        for font_type in sorted(used_fonts):
            if font_type.lower() in rb3_have_fonts:
                continue
            stem = font_table.get(font_type, font_type)
            res_rel = f"ui/resource/gen/{stem}.milo_xbox"
            raw_font: bytes | None = None
            for _src_g, src_copy in font_sources:
                if src_copy.exists(res_rel):
                    raw_font = src_copy.read(res_rel)
                    break
            if raw_font is None:
                # Fallback to RB3's built-in "default" font so labels never crash RB3
                font_fallback[font_type] = "default"
                continue
            tmp_font = tmp_root / f"font_{font_type}.milo_xbox"
            _write_bytes(tmp_font, raw_font)
            fonts_out_dir.mkdir(parents=True, exist_ok=True)
            fontconv.convert(template_font, str(tmp_font), str(fonts_out_dir / f"{font_type}.milo_xbox"))

        # 4. Strip unsupported classes, fix materials/flares, fix BandLabels, hide arena
        #    bounding boxes, clamp crowd bank pans, and build theater crowd loops.
        xworld_str = str(x_old / "world")
        lm_sources: dict[str, dict] = {}
        for cls in ("small_club", "big_club", "arena", "theater"):
            if (x_old / "world" / cls).is_dir():
                lm_sources[cls] = lightmats.sources(xworld_str, cls)

        for p in sorted(old_dst.rglob("*.milo_xbox")):
            if p.name[:-len(".milo_xbox")] in PARENTS:
                continue
            fpath = str(p)
            d = miloinfo.decompress(p.read_bytes())[1]
            if any(c.encode() in d for c in DROP):
                dropobjs.drop_classes(fpath, DROP)
            m = re.search(
                r"[\\/](small_club|big_club|arena|theater)[\\/]\1_\d+[\\/]gen[\\/]\1_\d+\.milo_xbox$",
                fpath,
            )
            cls = m.group(1) if m else None
            lightmats.fix_file(xworld_str, fpath, cls, src=lm_sources.get(cls) if cls else None)
            if b"BandLabel" in miloinfo.decompress(p.read_bytes())[1]:
                labelfix.fix_labels(fpath, fonts=font_fallback if font_fallback else None)

        if game_num == 2:
            eq = old_dst / "shared" / "fx" / "eq" / "gen" / "eq_parsers.milo_xbox"
            if eq.is_file():
                dropobjs.drop_classes(str(eq), {"CharClipSet"})

        arena_shell = old_dst / "arena" / "gen" / "arena_geom.milo_xbox"
        if arena_shell.is_file():
            hidegroups.hide(str(arena_shell), ["bounding_box_*"])

        for cls in ("small_club", "big_club", "arena", "theater"):
            bank = old_dst / cls / "gen" / f"{cls}_bank.milo_xbox"
            if bank.is_file():
                crowd.clamp_bank_pans(str(bank))

        # Theater crowd loops
        theater_streams = old_dst / "theater" / "streams"
        if theater_streams.is_dir():
            crowd.build_loops(
                str(x_rb3 / "world" / "venue" / "arena" / "arena_01" / "gen" / "arena_01.milo_xbox"),
                str(x_rb3 / Path(*bank_rel.split("/"))),
                str(theater_streams),
                "theater",
                "theater_crowd",
                str(old_dst / "theater" / "gen" / "theater_crowd.milo_xbox"),
            )

        # 5. Graft each venue onto its RB3 host
        bank_name_cache: dict[str, set[str]] = {}
        total = len(venue_jobs)
        for idx, (cls, name) in enumerate(venue_jobs, start=1):
            venue = f"{name}_{g}"
            set_rel = f"{g}/{cls}/{name}/gen/{name}.milo_xbox"
            cls_bank_rel = f"{g}/{cls}/gen/{cls}_bank.milo_xbox"
            try:
                graft.drop_parent(str(venue_root / Path(*set_rel.split("/"))), cls)
                if cls not in bank_name_cache:
                    bank_name_cache[cls] = crowd.bank_names(
                        str(venue_root / Path(*cls_bank_rel.split("/")))
                    )
                rename = set(bank_name_cache[cls])

                if cls == "theater":
                    host = x_rb3 / "world" / "venue" / "arena" / "arena_01" / "gen" / "arena_01.milo_xbox"
                    subs = [
                        set_rel,
                        f"{g}/theater/gen/theater_geom.milo_xbox",
                        cls_bank_rel,
                        f"{g}/theater/gen/theater_crowd.milo_xbox",
                    ]
                    rename |= {f"crowd_{lv}.mogg" for lv in crowd.LEVELS}
                    graft.graft_host(str(host), str(game_dir), venue, subs, rename=rename)
                elif cls == "arena":
                    cand = f"world/venue/{cls}/{name}/gen/{name}.milo_xbox"
                    host_name = name if cand in rb3_main_set else f"{cls}_01"
                    host = x_rb3 / "world" / "venue" / cls / host_name / "gen" / f"{host_name}.milo_xbox"
                    graft.graft_host(
                        str(host),
                        str(game_dir),
                        venue,
                        [set_rel, cls_bank_rel],
                        keep_groups=("arena_geom.grp", "stage_geom.grp"),
                        keep_meshes=("crowd_floor.mesh",),
                        rename=rename,
                    )
                else:
                    cand = f"world/venue/{cls}/{name}/gen/{name}.milo_xbox"
                    host_name = name if cand in rb3_main_set else f"{cls}_01"
                    host = x_rb3 / "world" / "venue" / cls / host_name / "gen" / f"{host_name}.milo_xbox"
                    graft.graft_host(
                        str(host),
                        str(game_dir),
                        venue,
                        [set_rel, f"{g}/{cls}/gen/{cls}_geom.milo_xbox", cls_bank_rel],
                        rename=rename,
                    )
                result.items_built.append(venue)
                _emit_progress(on_progress, "venues", idx, total, venue)
            except Exception as exc:  # noqa: BLE001
                result.items_failed[venue] = str(exc)
                _emit_progress(on_progress, "venues", idx, total, venue, error=str(exc))

    written = _collect_tree_files(venue_root) + _collect_tree_files(fonts_out_dir)
    result.files = _record_files(out_root, written)
    return result


# ---------------------------------------------------------------------------
# Classic clothes (RB2 only)
# ---------------------------------------------------------------------------


def _read_rb2_locale_text(rb2_copy: Copy) -> dict[str, str]:
    """English names and descriptions directly from RB2's ui/eng/gen/*.dtb."""
    out: dict[str, str] = {}
    dtb_paths = sorted(
        p for p in rb2_copy.list() if p.startswith("ui/eng/gen/") and p.endswith(".dtb")
    )
    for rel in dtb_paths:
        try:
            tree = _parse_dtb_bytes(rb2_copy.read(rel))
        except Exception:  # noqa: BLE001
            continue
        for node in tree:
            if (
                isinstance(node, list)
                and len(node) == 2
                and isinstance(node[0], str)
                and isinstance(node[1], str)
            ):
                out.setdefault(node[0], " ".join(node[1].split()))
    return out


def _read_rb3_boutiques(rb3_source: Rb3Source) -> dict[str, str]:
    """item -> boutique directly from RB3 main ARK's ui/customize/gen/assets.dtb."""
    out: dict[str, str] = {}
    tree = _parse_dtb_bytes(rb3_source.read_main("ui/customize/gen/assets.dtb"))
    for node in tree:
        if not (isinstance(node, list) and node and isinstance(node[0], str)):
            continue
        for kv in node[1:]:
            if isinstance(kv, list) and len(kv) >= 2 and kv[0] == "boutique" and isinstance(kv[1], str):
                out[node[0]] = kv[1]
                break
    return out


def build_clothes(
    copy: Copy,
    out_root: Path,
    *,
    rb3_source: Rb3Source | None = None,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    """Build RB2 classic clothes (template tops, baked patches, swaps, and RB2-only
    garment models) + `char/main/classic/clothes.txt` into `<out_root>/game/`."""
    if rb3_source is None:
        raise ValueError("Rock Band 3 game data (--rb3) is required to build classic clothes")
    _ensure_rb12_path()
    import charoverlap  # type: ignore  # noqa: E402
    import clothes  # type: ignore  # noqa: E402
    import clothes_survey  # type: ignore  # noqa: E402
    import garment  # type: ignore  # noqa: E402

    # Clear module-level caches across repeated builds in one process.
    garment._palettes.clear()
    garment._rb3_objs.clear()
    if clothes.rb3_roles.__defaults__:
        clothes.rb3_roles.__defaults__[0].clear()

    out_root = Path(out_root)
    game_dir = out_root / "game"
    result = AssetBuildResult()

    rb2_paths = copy.list()
    rb3_main_paths = rb3_source.list_main()
    dx_paths = rb3_source.list_patch()

    rb2_items = clothes_survey.old_items_g(rb2_paths)
    rb3_items = clothes_survey.rb3_items_g(rb3_main_paths)
    dx_items = clothes_survey.rb3_items_g(dx_paths)
    have_norm = {charoverlap.norm(n) for src in (rb3_items, dx_items) for v in src.values() for n in v}

    text = _read_rb2_locale_text(copy)
    shop = _read_rb3_boutiques(rb3_source)

    with tempfile.TemporaryDirectory(prefix="b3ci_clothes_") as tmp:
        ext = Path(tmp)
        x_rb2 = ext / "x_rb2"
        x_rb3 = ext / "x_rb3"

        # 1. Materialize required RB2 outfit milos, resources, and colorpalettes
        rb2_extract = [
            p
            for p in rb2_paths
            if (
                p.startswith("char/male/outfits/")
                or p.startswith("char/female/outfits/")
                or p == "char/gen/colorpalettes.milo_xbox"
            )
            and p.endswith(".milo_xbox")
        ]
        for rel in sorted(rb2_extract):
            _write_bytes(x_rb2 / Path(*rel.split("/")), copy.read(rel))

        # 2. Materialize required RB3 outfit milos, skeleton, and shared colorpalettes
        rb3_needed: set[str] = {
            "char/main/gen/skeleton.milo_xbox",
            "char/main/shared/gen/colorpalettes.milo_xbox",
        }
        # Templates for clothes.plan (RB3 items in CATS)
        for (g, cat), names in rb3_items.items():
            if cat in clothes.CATS:
                for n in names:
                    rb3_needed.add(f"char/main/{cat}/{g}/gen/{n}.milo_xbox")
        # Templates for SWAPS (e.g. bandana)
        for _new, (g, folder, _ctype, template, _texs, _key) in clothes.SWAPS.items():
            rb3_needed.add(f"char/main/{folder}/{g}/gen/{template}.milo_xbox")
        # Reference files garment.py pulls RB3 objects from (render targets, shaders, etc.)
        for p in rb3_main_paths:
            if p.startswith("char/main/") and p.endswith(".milo_xbox"):
                # Pull swap/reference targets if any garment references them
                if any(
                    tok in p
                    for tok in (
                        "char/main/hair/",
                        "char/main/hands/",
                        "char/main/legs/",
                        "char/main/torso/",
                    )
                ):
                    rb3_needed.add(p)

        rb3_main_set = set(rb3_main_paths)
        for rel in sorted(rb3_needed):
            if rel in rb3_main_set:
                _write_bytes(x_rb3 / Path(*rel.split("/")), rb3_source.read_main(rel))

        # 3. Run clothes planning directly against the in-memory item sets (no listings/)
        ext_str = str(ext)
        cache: dict = {}

        def rb2_split(g, cat, item):
            k = (g, cat, item)
            if k not in cache:
                import outfitmilo  # type: ignore  # noqa: E402
                cache[k] = clothes.split(outfitmilo.load(clothes.rb2_path(ext_str, g, cat, item)), item)
            return cache[k]

        rows: list[dict] = []
        import outfitmilo  # type: ignore  # noqa: E402
        for (g, cat), names in sorted(rb2_items.items()):
            if cat not in clothes.CATS:
                continue
            both = sorted(n for n in names if n in rb3_items[(g, cat)])
            for item in sorted(names):
                if charoverlap.norm(item) in have_norm:
                    continue
                base = item.split("_")[0]
                if item in clothes.EXCLUDE:
                    continue
                row = dict(gender=g, cat=cat, item=item, template=None, mode="exact", roles=[], why="")
                try:
                    design, shared = rb2_split(g, cat, item)
                except Exception as exc:  # noqa: BLE001
                    row["why"] = f"rb2 load: {exc}"
                    rows.append(row)
                    continue
                row["roles"] = sorted(design)
                for t in both:
                    if t.split("_")[0] != base or t == item:
                        continue
                    try:
                        td, ts = rb2_split(g, cat, t)
                    except Exception:  # noqa: BLE001
                        continue
                    if design and sorted(td) == sorted(design) and ts == shared:
                        row["template"] = t
                        break
                if design and not row["template"]:
                    for t in both:
                        if t.split("_")[0] != base or t == item:
                            continue
                        try:
                            td, ts = rb2_split(g, cat, t)
                        except Exception:  # noqa: BLE001
                            continue
                        meshes = {k for k in shared if not k.endswith(".tex")}
                        if (
                            sorted(td) == sorted(design)
                            and meshes == {k for k in ts if not k.endswith(".tex")}
                            and all(ts[k] == shared[k] for k in meshes)
                            and set(shared) <= set(ts)
                        ):
                            row["template"], row["mode"] = t, "shared"
                            break
                o2 = outfitmilo.load(clothes.rb2_path(ext_str, g, cat, item))
                design_n, _ = clothes.split(o2, item, normalize=True)
                if design_n and not row["template"] and cat == "torso":
                    patched = clothes.patch_texture(o2) is not None
                    if patched:
                        try:
                            roles = set(clothes.baked_design(ext_str, g, cat, item, roles_only=True))
                            full = clothes.full_print_template(
                                ext_str, g, cat, item, rb3_items[(g, cat)], clothes.rb3_roles, roles
                            )
                            if full:
                                row["template"], row["mode"] = full[0], "baked"
                        except Exception as exc:  # noqa: BLE001
                            row["why"] = f"patch bake: {exc}"
                    else:
                        full = clothes.full_print_template(
                            ext_str,
                            g,
                            cat,
                            item,
                            rb3_items[(g, cat)],
                            clothes.rb3_roles,
                            {r for r in design_n if not r.startswith("_patch")},
                        )
                        if full:
                            row["template"], row["mode"] = full
                if row["template"]:
                    rows.append(row)

        planned = [r for r in rows if r["template"]]
        total = len(planned) + len(clothes.SWAPS) + len(garment.ITEMS)
        done = 0

        names_count = collections.Counter(r["item"] for r in planned)
        lines = [
            "# Rock Band 1/2 clothes as Rock Band 3 items (content_import)",
            "# item\tgender\ttype\tboutique\tname\tdescription",
        ]
        written_files: list[Path] = []

        # 4. Build template-based tops
        for r in planned:
            done += 1
            new_name = r["item"] if names_count[r["item"]] == 1 else f"{r['gender']}_{r['item']}"
            try:
                o, parts, _swapped = clothes.build_item(
                    ext_str, r["gender"], r["cat"], r["item"], r["template"], new_name, r.get("mode", "exact")
                )
                dst = game_dir / "char" / "main" / r["cat"] / r["gender"] / "gen" / f"{new_name}.milo_xbox"
                clothes.save(o, parts, str(dst))
                written_files.append(dst)
                label = clothes.clean(text.get(r["item"], r["item"].replace("_", " ").title()))
                desc = clothes.clean(text.get(r["item"] + "_desc", ""))
                lines.append(
                    "\t".join(
                        [new_name, r["gender"], r["cat"], shop.get(r["template"], "boutique_tshirts"), label]
                        + ([desc] if desc else [])
                    )
                )
                result.items_built.append(new_name)
                _emit_progress(on_progress, "clothes", done, total, new_name)
            except Exception as exc:  # noqa: BLE001
                result.items_failed[new_name] = str(exc)
                _emit_progress(on_progress, "clothes", done, total, new_name, error=str(exc))

        # 5. Build SWAPS (Glamma Bandana)
        for new_name, (g, folder, ctype, template, texs, key) in clothes.SWAPS.items():
            done += 1
            try:
                o3 = outfitmilo.load(
                    str(x_rb3 / "char" / "main" / folder / g / "gen" / f"{template}.milo_xbox")
                )
                for obj in o3.objs:
                    if obj[0] == "Tex" and obj[1] in texs:
                        rb2_item, rb2_tex = texs[obj[1]]
                        o2 = outfitmilo.load(
                            str(x_rb2 / "char" / g / "outfits" / folder / "gen" / f"{rb2_item}.milo_xbox")
                        )
                        obj[2] = outfitmilo.tex10_to_11(next(b for _t, nm, b in o2.objs if nm == rb2_tex))
                parts = clothes.renamed(o3, new_name)
                dst = game_dir / "char" / "main" / folder / g / "gen" / f"{new_name}.milo_xbox"
                clothes.save(o3, parts, str(dst))
                written_files.append(dst)
                label = clothes.clean(text.get(key, new_name))
                desc = clothes.clean(text.get(key + "_desc", ""))
                lines.append("\t".join([new_name, g, ctype, "-", label] + ([desc] if desc else [])))
                result.items_built.append(new_name)
                _emit_progress(on_progress, "clothes", done, total, new_name)
            except Exception as exc:  # noqa: BLE001
                result.items_failed[new_name] = str(exc)
                _emit_progress(on_progress, "clothes", done, total, new_name, error=str(exc))

        # 6. Build RB2-only garment models (garment.ITEMS)
        skel_cache: dict = {}
        for item, (g, cat, ctype, item_shop) in garment.ITEMS.items():
            done += 1
            try:
                if g not in skel_cache:
                    skel_cache[g] = (garment.rb3_skeleton(ext_str, g), garment.rest_matrices(ext_str, g))
                dst_str, _report, _props = garment.build(ext_str, str(game_dir), g, cat, item, *skel_cache[g])
                written_files.append(Path(dst_str))
                key = next(
                    (
                        k
                        for k in (
                            garment.TEXT_AS.get(item, item),
                            re.sub(r"^(fe)?malegloves_", "gloves_", item),
                        )
                        if k in text
                    ),
                    None,
                )
                label = clothes.clean(
                    garment.NAMES.get(item) or (text[key] if key else item.replace("_", " ").title())
                )
                desc = clothes.clean(text.get(key + "_desc", "")) if key else ""
                lines.append("\t".join([item, g, ctype, item_shop, label] + ([desc] if desc else [])))
                result.items_built.append(item)
                _emit_progress(on_progress, "clothes", done, total, item)
            except Exception as exc:  # noqa: BLE001
                result.items_failed[item] = str(exc)
                _emit_progress(on_progress, "clothes", done, total, item, error=str(exc))

        lst_path = game_dir / "char" / "main" / "classic" / "clothes.txt"
        lst_path.parent.mkdir(parents=True, exist_ok=True)
        lst_path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        written_files.append(lst_path)

    result.files = _record_files(out_root, written_files)
    return result


# ---------------------------------------------------------------------------
# Classic characters (RB2 only, depends on clothes)
# ---------------------------------------------------------------------------

_CHAR_CATEGORIES = (
    "eyebrows", "earrings", "facehair", "glasses", "hair", "piercings",
    "feet", "hands", "legs", "rings", "torso", "wrist",
)
_CHAR_KINDS = ("guitar", "bass", "drum", "mic", "keyboard")
_CHAR_ROLES = {
    "guitar": "Guitarist",
    "bass": "Bassist",
    "drum": "Drummer",
    "drums": "Drummer",
    "vocals": "Singer",
    "mic": "Singer",
}
_CHAR_FACE = {"shape": 18, "chin": 9, "nose": 18, "eye": 17, "mouth": 12}


def _dtb_field(entry: list, key: str):
    for x in entry[1:]:
        if isinstance(x, list) and x and x[0] == key:
            return x[1:]
    return None


def _number_in(name: str, default: int = 0) -> int:
    m = re.search(r"(\d+)", name or "")
    return int(m.group(1)) if m else default


def _rb3_char_catalog(rb3_source: Rb3Source) -> dict[tuple[str, str | None], set[str]]:
    cat: dict[tuple[str, str | None], set[str]] = collections.defaultdict(set)
    for p in rb3_source.list():
        m = re.fullmatch(r"char/main/(\w+)/(?:(male|female)/)?gen/(\w+)\.milo_xbox", p)
        if m:
            cat[(m.group(1), m.group(2))].add(m.group(3))
    return cat


class _CharMapper:
    def __init__(self, catalog, norm_fn):
        self.catalog = catalog
        self.norm = norm_fn

    def items(self, category: str, gender: str | None) -> list[str]:
        names = self.catalog.get((category, gender), set()) | self.catalog.get((category, None), set())
        if category == "drum":
            names = {re.sub(r"_(arena|big_club|small_club|festival|video|theater)$", "", n) for n in names}
        return sorted(names)

    def find(self, category: str, gender: str | None, name: str) -> str:
        if not name or name in ("none", "null"):
            return ""
        have = self.items(category, gender)
        if name in have:
            return name
        by_norm = {self.norm(h): h for h in have}
        n = self.norm(name)
        if n in by_norm:
            return by_norm[n]
        if category == "feet" and "barefeet" in n:
            hit = [h for h in have if h.endswith("feet_naked")]
            if hit:
                return hit[0]
        if category == "hands" and n in ("naked", ""):
            hit = [h for h in have if h.endswith("naked")]
            if hit:
                return hit[0]
        words = [w for w in n.split("_") if w and w != "hat"]

        def covers(h: str) -> bool:
            hw = [w for w in self.norm(h).split("_") if w and w not in ("hat", "hands", "gloves")]
            return all(any(a.startswith(b) or b.startswith(a) for b in hw) for a in words)

        hatted = re.search(r"hat|cap|helm|visor|fedora|tam|beret|bandann?a|veil|headdress", n)
        token_hits = [h for h in have if covers(h) and (hatted or "_hat_" not in h)]
        if token_hits:
            return min(token_hits, key=len)
        close = difflib.get_close_matches(n, list(by_norm), n=1, cutoff=0.75)
        if close:
            return by_norm[close[0]]
        stem = n.split("_")[0]
        alike = [h for h in have if self.norm(h).split("_")[0] == stem]
        if alike:
            return alike[0]
        return ""


def _build_char_dict(entry: list, mapper: _CharMapper, number_in_role: int, source: str) -> dict:
    name = str(entry[0])
    gender = str(_dtb_field(entry, "gender")[0])
    outfit_raw = _dtb_field(entry, "outfit") or []
    outfit: dict[str, tuple[str, list]] = {}
    for x in outfit_raw:
        if not (isinstance(x, list) and len(x) >= 2):
            continue
        colors = x[2][1:] if len(x) > 2 and isinstance(x[2], list) else [0, 0]
        outfit[str(x[0])] = (str(x[1]), colors)

    inst = (_dtb_field(entry, "instrument") or ["guitar"])[0]
    role = _CHAR_ROLES.get(str(inst), "Musician")
    head_n = _number_in(outfit.get("heads", ("head_1",))[0], 1)
    eyes_n = _number_in((outfit.get("eyes", ("",))[0] or "").split("eyes")[-1], 0)
    lips_n = _number_in((outfit.get("lips", ("",))[0] or "").split("lips")[-1], 0)
    eyebrow_items = (
        [i for i in mapper.items("eyebrows", gender) if gender in i]
        or mapper.items("eyebrows", gender)
    )

    d = {
        "note": f"[{source}] {role} {number_in_role}",
        "prefab": f"prefab_classic_{name}",
        "gender": gender,
        "skin_color": min(max(int((_dtb_field(entry, "skin_color_index") or [0])[0]), 0), 6),
        "head": {
            "hide": False,
            "eye_color": int((_dtb_field(entry, "eye_color_index") or [0])[0]) % 10,
            "shape": (head_n - 1) % _CHAR_FACE["shape"],
            "chin": (head_n + eyes_n) % _CHAR_FACE["chin"],
            "chin_width": 0.5,
            "chin_height": 1.0,
            "jaw_width": 0.5,
            "jaw_height": 0.5,
            "nose": (head_n * 3 + lips_n) % _CHAR_FACE["nose"],
            "nose_width": 0.5,
            "nose_height": 0.5,
            "eye": eyes_n % _CHAR_FACE["eye"],
            "eye_separation": 0.5,
            "eye_height": 1.0,
            "eye_rotation": 0.5,
            "mouth": lips_n % _CHAR_FACE["mouth"],
            "mouth_width": 0.5,
            "mouth_height": 1.0,
            "brow_separation": 0.5,
            "brow_height": 0.3,
        },
        "outfit": {},
        "height": float((_dtb_field(entry, "height") or [0.5])[0]),
        "weight": float((_dtb_field(entry, "weight") or [0.5])[0]),
        "muscle": 0.5,
        "instruments": {},
        "patches": [],
    }
    brow_color = int((_dtb_field(entry, "eyebrow_color_index") or [0])[0])
    d["outfit"]["eyebrows"] = (
        eyebrow_items[head_n % len(eyebrow_items)] if eyebrow_items else "",
        [brow_color, 0, 0],
    )
    for cat in _CHAR_CATEGORIES[1:]:
        item, colors = outfit.get(cat, ("", [0, 0]))
        mapped = mapper.find(cat, gender, item)
        d["outfit"][cat] = (
            mapped,
            [int(colors[0]) if colors else 0, int(colors[1]) if len(colors) > 1 else 0, 0],
        )
    defaults = {
        "guitar": "51squier_paint",
        "bass": "precision01_paint",
        "drum": "ludclassic_diamond",
        "mic": "beta57_resource",
        "keyboard": "m50_resource",
    }
    for kind in _CHAR_KINDS:
        item, colors = outfit.get(kind, ("", [0, 0]))
        mapped = mapper.find(kind, None, item) if kind != "keyboard" else ""
        if not mapped:
            mapped = defaults[kind]
        d["instruments"][kind] = (
            mapped,
            [int(colors[0]) if colors else 0, int(colors[1]) if len(colors) > 1 else 0, 0],
        )
    return d


def _rb1_prefab_names(rb1_copy: Copy) -> set[str]:
    tree = _parse_dtb_bytes(rb1_copy.read("config/gen/characters.dtb"))
    for node in tree:
        if isinstance(node, list) and node and node[0] == "prefab":
            return {str(n[0]) for n in node[1:] if isinstance(n, list) and n}
    return set()


def build_characters(
    copy: Copy,
    out_root: Path,
    *,
    rb3_source: Rb3Source | None = None,
    peer_copy: Copy | None = None,
    existing_clothes_txt: Path | None = None,
    on_progress: Callable[[dict], None] | None = None,
    **_kwargs,
) -> AssetBuildResult:
    """Build Rock Band 1/2 classic BandCharDesc prefabs from RB2's `config/gen/prefabs.dtb`."""
    if rb3_source is None:
        raise ValueError("Rock Band 3 game data (--rb3) is required to build classic characters")
    _ensure_rb12_path()
    import chardesc  # type: ignore  # noqa: E402
    import charoverlap  # type: ignore  # noqa: E402

    out_root = Path(out_root)
    game_dir = out_root / "game"
    chars_dir = game_dir / "char" / "main" / "classic" / "characters" / "gen"
    chars_dir.mkdir(parents=True, exist_ok=True)
    result = AssetBuildResult()

    prefabs_tree = _parse_dtb_bytes(copy.read("config/gen/prefabs.dtb"))
    # prefabs.dtb wraps entries in (prefab (name ...) ...)
    prefab_block = next(
        (n for n in prefabs_tree if isinstance(n, list) and n and n[0] == "prefab"),
        None,
    )
    if prefab_block is None:
        raise ValueError("RB2 config/gen/prefabs.dtb has no prefab list")
    entries = [e for e in prefab_block[1:] if isinstance(e, list) and e and _dtb_field(e, "outfit")]

    catalog = _rb3_char_catalog(rb3_source)
    clothes_txt = game_dir / "char" / "main" / "classic" / "clothes.txt"
    if not clothes_txt.is_file() and existing_clothes_txt and existing_clothes_txt.is_file():
        clothes_txt = existing_clothes_txt
    if clothes_txt.is_file():
        folder_map = {"bandana": "facehair", "hat": "hair"}
        for line in clothes_txt.read_text(encoding="utf-8").splitlines():
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) >= 5:
                catalog[(folder_map.get(parts[2], parts[2]), parts[1])].add(parts[0])

    rb1_names = _rb1_prefab_names(peer_copy) if peer_copy is not None else None
    mapper = _CharMapper(catalog, charoverlap.norm)
    per_role: collections.Counter = collections.Counter()
    written: list[Path] = []
    total = len(entries)

    for idx, entry in enumerate(entries, start=1):
        raw_name = str(entry[0])
        try:
            inst = (_dtb_field(entry, "instrument") or ["guitar"])[0]
            role = _CHAR_ROLES.get(str(inst), "Musician")
            if rb1_names is not None:
                source = "RB1" if raw_name in rb1_names else "RB2"
            else:
                # RB2-alone fallback: RB2's own new prefabs contain "rb2" in their id,
                # while RB1-origin stock characters omit it.
                source = "RB2" if "rb2" in raw_name.lower() else "RB1"
            per_role[(source, role)] += 1
            d = _build_char_dict(entry, mapper, per_role[(source, role)], source)
            dst = chars_dir / d["prefab"]
            dst.write_bytes(chardesc.write(d))
            written.append(dst)
            result.items_built.append(d["prefab"])
            _emit_progress(on_progress, "characters", idx, total, d["prefab"])
        except Exception as exc:  # noqa: BLE001
            result.items_failed[raw_name] = str(exc)
            _emit_progress(on_progress, "characters", idx, total, raw_name, error=str(exc))

    result.files = _record_files(out_root, written)
    return result
