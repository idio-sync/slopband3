"""Unified Copy abstraction and copy discovery for Xbox 360 game dumps.

Supports:
  - Games on Demand (GoD): either a `<hash>.data` directory, a `00007000`
    folder, or a `<titleid>` root containing `00007000/<hash>.data`
  - Xbox 360 disc images (`.iso`)
  - Extracted disc folders (`gen/*.hdr` + `gen/*.ark`)
  - Extracted ARK roots (`songs/gen/songs.dtb` unpacked on disk)
"""
from __future__ import annotations

from dataclasses import asdict, dataclass
import hashlib
import os
from pathlib import Path
import struct

from ..dtb import decrypt, parse_dtb
from ..stfs import read_stfs_header_info
from .ark import ArkError, DirArk, StreamArk
from .xdvdfs import GodStream, IsoStream, SECTOR, VolumeError, find_volume, walk

# Xbox 360 Title IDs -> internal game slug
TITLE_IDS: dict[int, str] = {
    0x45410829: "rb1",
    0x45410869: "rb2",
    0x45410914: "rb3",
    0x415607E7: "gh2",
    0x415607F7: "gh3",
    0x41560819: "gha",
    0x4156081A: "ghwt",
    0x41560830: "ghm",
    0x4156083D: "ghvh",
    0x41560840: "gh5",
    0x41560883: "ghwor",
    0x4156085C: "bh",
}

IMPORTABLE_GAMES = ("rb1", "rb2", "gh2", "gh3", "gha", "ghwt", "ghm", "ghvh", "gh5", "ghwor", "bh")

GAME_NAMES: dict[str, str] = {
    "rb1": "Rock Band",
    "rb2": "Rock Band 2",
    "rb3": "Rock Band 3",
    "gh2": "Guitar Hero II",
    "gh3": "Guitar Hero III",
    "gha": "Guitar Hero: Aerosmith",
    "ghwt": "Guitar Hero World Tour",
    "ghm": "Guitar Hero: Metallica",
    "ghvh": "Guitar Hero: Van Halen",
    "gh5": "Guitar Hero 5",
    "ghwor": "Guitar Hero: Warriors of Rock",
    "bh": "Band Hero",
}

# Fixed set of Neversoft paks hashed to fingerprint GH3 / GH:A discs (fast, ~1.2-1.4 MB).
GH3_FINGERPRINT_PAKS = (
    "data/compressed/pak/qb.pak.xen",
    "data/compressed/pak/qb.pab.xen",
    "data/compressed/zones/global.pak.xen",
)

# Verified SHA-256 fingerprints of ARK headers / GH3 pak sets (hashes only; never game bytes).
TESTED_FINGERPRINTS: dict[str, set[str]] = {
    "rb1": {
        "0752db944b7c923674c69238f230590097afc14f8b9331cb3a086816dba37389",  # Rock Band (Xbox 360)
    },
    "rb2": {
        "09235dcd51dc5dc10fa137dae1145ed0b1b8288994f5b8c632fd90ffcb9fc905",  # Rock Band 2 (Xbox 360)
    },
    "gh2": {
        "2f414294916aa872c9efe5a4011b18aa71e7de7f974e18852d3ef4db9ba4491e",  # Guitar Hero II (Xbox 360)
    },
    "gh3": {
        "49c35d688ba8aa144470fec6a5563246e452e2534214fa0cd5c053517ce1b4c7",  # Guitar Hero III (Xbox 360)
    },
    "gha": {
        "8a737c6f373a17b945e3b652b34ca7b25ff45bb8244a613831bcbe90f74fe737",  # Guitar Hero: Aerosmith (Xbox 360)
    },
    "ghwt": {
        "c0e35515a57c31f17578cbae8ed8cef40ffe41e914e00a3c7b7c9028dd4e4e42",  # Guitar Hero World Tour (Xbox 360)
    },
    "ghm": {
        "6c2e508a670c4583cbfd36df82b280e84fee70ef99cb55d42556ed1ef28ab7bb",  # Guitar Hero: Metallica (Xbox 360)
    },
    "ghvh": {
        "c5a3c5c993e39b8c067d6f88f115b744f6a4fc1a4c0685596750ae67f8fc521e",  # Guitar Hero: Van Halen (Xbox 360)
    },
    "gh5": {
        "72b93a6bf3ed6f3bbb29a93aa84a534d83626273537331216336fa6f329a60e2",  # Guitar Hero 5 (Xbox 360)
    },
    "ghwor": {
        "7b4a1d2ed5479e11b1a8bfc2d256e72107260c6f5693e9f72d6b6daba415514e",  # Guitar Hero: Warriors of Rock (Xbox 360)
    },
    "bh": {
        "cbec4175cad423550d8b7d572c3368da27043e5f2059a04ddc2d62608d6c4ffc",  # Band Hero (Xbox 360)
    },
}

# XEX2 optional header key for Execution Info (media id, version, base version, title id).
_XEX_EXECUTION_INFO = 0x00040006
_XEX_MAX_HEADER = 0x10000


class SourceError(ValueError):
    """Raised when a copy cannot be opened or identified."""


@dataclass(frozen=True)
class CopyInfo:
    game: str
    display_name: str
    format: str           # "god" | "iso" | "extracted_disc" | "extracted_ark"
    path: str             # normalized host path
    title_id: str | None  # 8-hex uppercase, e.g. "45410869"
    fingerprint: str      # SHA-256 hex of ARK .hdr (or "dtb:<sha256>" for extracted_ark)
    tested: bool
    ark_version: int | None = None

    def to_dict(self) -> dict:
        return asdict(self)


def read_xex_title_id(data: bytes) -> int | None:
    """Extract the 32-bit Xbox 360 Title ID from a XEX2 header buffer."""
    if len(data) < 0x18 or data[:4] != b"XEX2":
        return None
    count = struct.unpack_from(">I", data, 0x14)[0]
    for i in range(min(count, 64)):
        off = 0x18 + i * 8
        if off + 8 > len(data):
            return None
        key, value = struct.unpack_from(">II", data, off)
        if key == _XEX_EXECUTION_INFO:
            if value + 16 > len(data):
                return None
            return struct.unpack_from(">I", data, value + 12)[0]
    return None


def _is_god_data_dir(path: Path) -> bool:
    if not path.is_dir():
        return False
    try:
        with os.scandir(path) as it:
            for entry in it:
                if entry.is_file() and entry.name == "Data0000":
                    return True
    except OSError:
        return False
    return False


def _resolve_god_data_dir(path: Path) -> tuple[Path, int | None] | None:
    """If path is a GoD `.data` dir, `00007000` dir, or `<titleid>` root, return
    `(data_dir, header_title_id)`. Returns None if path is not a single GoD copy."""
    if _is_god_data_dir(path):
        return path, _sibling_god_title_id(path)
    if not path.is_dir():
        return None
    # Check `<path>/<hash>.data` (i.e. `00007000` folder) or `<path>/00007000/<hash>.data`
    search_dirs = [path]
    sub = path / "00007000"
    if sub.is_dir():
        search_dirs.insert(0, sub)
    for d in search_dirs:
        try:
            with os.scandir(d) as it:
                candidates = sorted(
                    Path(e.path) for e in it
                    if e.is_dir() and e.name.lower().endswith(".data") and _is_god_data_dir(Path(e.path))
                )
        except OSError:
            continue
        if len(candidates) == 1:
            return candidates[0], _sibling_god_title_id(candidates[0])
    return None


def _sibling_god_title_id(data_dir: Path) -> int | None:
    """Read Title ID from the GoD container header beside `<hash>.data` if present."""
    name = data_dir.name
    if not name.lower().endswith(".data"):
        return None
    header_path = data_dir.parent / name[:-5]
    if not header_path.is_file():
        return None
    info = read_stfs_header_info(header_path)
    if info and info["content_type"] == 0x7000:
        return info["title_id"]
    return None


def god_data_dir(path: Path) -> Path | None:
    """The `<hash>.data` folder of the GoD package `path`, or of the one copy in the folder `path`."""
    if path.is_file():
        data_dir = path.with_name(path.name + ".data")
        return data_dir if _is_god_data_dir(data_dir) else None
    found = _resolve_god_data_dir(path)
    return found[0] if found else None


def _find_main_hdr(names: list[str]) -> str | None:
    """Pick the main ARK header from a list of disc paths (preferring main*.hdr over patch*.hdr)."""
    hdrs = [p for p in names if p.lower().startswith("gen/") and p.lower().endswith(".hdr")]
    if not hdrs:
        return None
    mains = [p for p in hdrs if Path(p).name.lower().startswith("main")]
    if mains:
        return sorted(mains, key=str.lower)[0]
    return sorted(hdrs, key=str.lower)[0]


def _guess_game_from_ark(version: int, paths: set[str], title_id: int | None) -> str | None:
    if title_id in TITLE_IDS:
        return TITLE_IDS[title_id]
    if "config/gen/gh2.dtb" in paths:
        return "gh2"
    has_songs_dtb = "songs/gen/songs.dtb" in paths
    if version == 3 and has_songs_dtb:
        return "rb1"
    if version == 5 and has_songs_dtb:
        return "rb2"
    if version == 6 and has_songs_dtb:
        return "rb3"
    return None


_NEVERSOFT_GAMES = ("gh3", "gha", "ghwt", "ghm", "ghvh", "gh5", "ghwor", "bh")


def _guess_gh3_family(disc_lower: set[str], title_id: int | None, game_hint: str | None) -> str | None:
    if title_id is not None:
        g = TITLE_IDS.get(title_id)
        return g if g in _NEVERSOFT_GAMES else None
    if "data/compressed/pak/qb.pak.xen" not in disc_lower:
        return None
    if "data/compressed/zones/global.pak.xen" not in disc_lower:
        return None
    if game_hint in _NEVERSOFT_GAMES:
        return game_hint
    if "data/pak/archive/cas_pieces.pak.xen" in disc_lower:
        if "data/compressed/zones/z_barbarian.pak.xen" in disc_lower:
            return "ghwor"
        if "data/compressed/zones/z_awardshow.pak.xen" in disc_lower:
            return "bh"
        if "data/compressed/zones/z_carhenge.pak.xen" in disc_lower:
            return "gh5"
        return None
    if "data/pak/cas/cas_full_parts.pak.xen" in disc_lower:
        if "data/compressed/zones/z_mop.pak.xen" in disc_lower:
            return "ghm"
        if "data/compressed/zones/z_frankenstrat.pak.xen" in disc_lower:
            return "ghvh"
    if (
        "data/compressed/models/talent/ozzy.skin.xen" in disc_lower
        and "data/compressed/models/talent/hayleywilliams.skin.xen" in disc_lower
    ):
        return "ghwt"
    if "data/compressed/pak/joep_1.pak.xen" in disc_lower or "data/compressed/pak/aero_singer.pak.xen" in disc_lower:
        return "gha"
    if "data/compressed/pak/axel_1.pak.xen" in disc_lower:
        return "gh3"
    return None


def _fingerprint_gh3_paks(read_fn, disc_lower: set[str]) -> str:
    h = hashlib.sha256()
    h.update(b"gh-paks:")
    for pak_rel in GH3_FINGERPRINT_PAKS:
        if pak_rel in disc_lower:
            h.update(
                pak_rel.encode("ascii")
                + b"="
                + hashlib.sha256(read_fn(pak_rel)).hexdigest().encode("ascii")
                + b"|"
            )
    return h.hexdigest()


def _guess_game_from_extracted_ark(root: Path, dtb_bytes: bytes, game_hint: str | None) -> str | None:
    if game_hint in ("rb1", "rb2", "rb3"):
        return game_hint
    if (root / "config" / "gen" / "prefabs.dtb").is_file() or (root / "config" / "gen" / "prefabs.dta").is_file():
        return "rb2"
    # Inspect songs.dtb for game_origin / format hints
    for raw in (dtb_bytes,):
        for candidate in (raw,):
            try:
                items = parse_dtb(candidate)
            except Exception:
                try:
                    items = parse_dtb(decrypt(candidate))
                except Exception:
                    return None
            for entry in items:
                if not isinstance(entry, list):
                    continue
                for field in entry[1:]:
                    if not isinstance(field, list) or len(field) < 2:
                        continue
                    if field[0] == "game_origin" and field[1] in ("rb1", "rb2", "rb3"):
                        return field[1]
                    if field[0] == "format" and field[1] == 3:
                        return "rb1"
                    if field[0] == "format" and field[1] == 4:
                        return "rb2"
    return None


class Copy:
    """Read-only interface to an Xbox 360 game copy (GoD, ISO, extracted disc, or extracted ARK)."""

    def __init__(
        self,
        info: CopyInfo,
        *,
        ark=None,
        stream=None,
        disc_files: dict[str, tuple[int, int]] | None = None,
        disc_dir: Path | None = None,
        extracted_files: dict[str, Path] | None = None,
    ):
        self._info = info
        self._ark = ark
        self._stream = stream
        self._disc_files = disc_files or {}
        self._disc_files_lower = {k.lower(): k for k in self._disc_files}
        self._disc_dir = disc_dir
        self._disc_dir_index: dict[str, Path] | None = None
        self._extracted_files = extracted_files

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def close(self):
        if self._stream is not None:
            self._stream.close()
            self._stream = None

    def identify(self) -> CopyInfo:
        return self._info

    def list(self) -> list[str]:
        """List normalized lowercase POSIX paths inside the game's ARK (or extracted ARK)."""
        if self._ark is not None:
            return self._ark.list()
        if self._extracted_files is not None:
            return sorted(self._extracted_files)
        return []

    def exists(self, path: str) -> bool:
        key = path.replace("\\", "/").lstrip("./").lower()
        if self._ark is not None:
            return key in self._ark.entries
        if self._extracted_files is not None:
            return key in self._extracted_files
        return False

    def read(self, path: str) -> bytes:
        """Read a file from the game's ARK (or extracted ARK)."""
        key = path.replace("\\", "/").lstrip("./").lower()
        if self._ark is not None:
            return self._ark.read(key)
        if self._extracted_files is not None:
            if key not in self._extracted_files:
                raise FileNotFoundError(path)
            return self._extracted_files[key].read_bytes()
        raise FileNotFoundError(path)

    def _ensure_disc_dir_index(self) -> dict[str, Path]:
        if self._disc_dir_index is None:
            idx: dict[str, Path] = {}
            if self._disc_dir is not None:
                for p in self._disc_dir.rglob("*"):
                    if p.is_file():
                        idx[p.relative_to(self._disc_dir).as_posix().lower()] = p
            self._disc_dir_index = idx
        return self._disc_dir_index

    def list_disc(self) -> list[str]:
        """List loose files on the disc filesystem (e.g. `videos/...`, `default.xex`, GH3 paks)."""
        if self._disc_files:
            return sorted(self._disc_files_lower)
        if self._disc_dir is not None:
            return sorted(self._ensure_disc_dir_index())
        return []

    def exists_disc(self, path: str) -> bool:
        key = path.replace("\\", "/").lstrip("./").lower()
        if self._disc_files:
            return key in self._disc_files_lower
        if self._disc_dir is not None:
            candidate = self._disc_dir / Path(*key.split("/"))
            if candidate.is_file():
                return True
            return key in self._ensure_disc_dir_index()
        return False

    def read_disc(self, path: str) -> bytes:
        """Read a loose file from the disc filesystem (outside the ARK)."""
        key = path.replace("\\", "/").lstrip("./").lower()
        if self._stream is not None and key in self._disc_files_lower:
            off, size = self._disc_files[self._disc_files_lower[key]]
            return self._stream.read(off, size)
        if self._disc_dir is not None:
            candidate = self._disc_dir / Path(*key.split("/"))
            if candidate.is_file():
                return candidate.read_bytes()
            idx = self._ensure_disc_dir_index()
            if key in idx:
                return idx[key].read_bytes()
        raise FileNotFoundError(path)

    def read_disc_slice(self, path: str, offset: int, size: int) -> bytes:
        """Read `[offset : offset + size]` of a loose disc file without reading the whole file."""
        key = path.replace("\\", "/").lstrip("./").lower()
        if self._stream is not None and key in self._disc_files_lower:
            base_off, file_size = self._disc_files[self._disc_files_lower[key]]
            if offset < 0 or offset + size > file_size:
                raise ValueError(f"slice {offset}+{size} out of bounds for {path} ({file_size} bytes)")
            return self._stream.read(base_off + offset, size)
        if self._disc_dir is not None:
            candidate = self._disc_dir / Path(*key.split("/"))
            target = candidate if candidate.is_file() else self._ensure_disc_dir_index().get(key)
            if target is not None:
                with open(target, "rb") as f:
                    f.seek(offset)
                    return f.read(size)
        raise FileNotFoundError(path)


def _open_xdvdfs_copy(
    stream,
    fmt: str,
    reported_path: Path,
    *,
    header_title_id: int | None = None,
    game_hint: str | None = None,
) -> Copy:
    try:
        root_sector, root_size = find_volume(stream)
        disc_files = {
            p: (sector * SECTOR, size)
            for p, sector, size in walk(stream, root_sector, root_size)
        }
        disc_lower = {k.lower(): k for k in disc_files}
        title_id = header_title_id
        if "default.xex" in disc_lower:
            xex_off, xex_size = disc_files[disc_lower["default.xex"]]
            xex_tid = read_xex_title_id(stream.read(xex_off, min(xex_size, _XEX_MAX_HEADER)))
            if xex_tid is not None:
                title_id = xex_tid
        hdr_path = _find_main_hdr(list(disc_files))
        if hdr_path is None:
            # Neversoft loose-pak discs (Guitar Hero III, Guitar Hero: Aerosmith)
            gh_game = _guess_gh3_family(set(disc_lower), title_id, game_hint)
            if gh_game is not None:
                def _read_stream(rel: str) -> bytes:
                    off, sz = disc_files[disc_lower[rel]]
                    return stream.read(off, sz)

                fingerprint = _fingerprint_gh3_paks(_read_stream, set(disc_lower))
                info = CopyInfo(
                    game=gh_game,
                    display_name=GAME_NAMES.get(gh_game, gh_game.upper()),
                    format=fmt,
                    path=str(reported_path.resolve()),
                    title_id=f"{title_id:08X}" if title_id is not None else None,
                    fingerprint=fingerprint,
                    tested=fingerprint in TESTED_FINGERPRINTS.get(gh_game, set()),
                    ark_version=None,
                )
                return Copy(info, stream=stream, disc_files=disc_files)
            raise SourceError(f"no supported Xbox 360 game archive in {reported_path}")
        ark = StreamArk(stream, disc_files, hdr_path)
        game = _guess_game_from_ark(ark.version, set(ark.entries), title_id) or game_hint
        if not game:
            raise SourceError(f"unrecognized Harmonix Xbox 360 disc at {reported_path}")
        fingerprint = hashlib.sha256(ark.raw_hdr).hexdigest()
        info = CopyInfo(
            game=game,
            display_name=GAME_NAMES.get(game, game.upper()),
            format=fmt,
            path=str(reported_path.resolve()),
            title_id=f"{title_id:08X}" if title_id is not None else None,
            fingerprint=fingerprint,
            tested=fingerprint in TESTED_FINGERPRINTS.get(game, set()),
            ark_version=ark.version,
        )
        return Copy(info, ark=ark, stream=stream, disc_files=disc_files)
    except Exception:
        stream.close()
        raise


def open_copy(path: Path | str, *, game_hint: str | None = None) -> Copy:
    """Open a GoD dump, Xbox 360 .iso, extracted disc folder, or extracted ARK root."""
    target = Path(path)
    if not target.exists():
        raise SourceError(f"path does not exist: {target}")

    # 1. Disc image (.iso)
    if target.is_file():
        if target.suffix.lower() != ".iso":
            raise SourceError(f"unsupported file (expected .iso): {target}")
        try:
            stream = IsoStream(target)
        except OSError as exc:
            raise SourceError(f"cannot open {target}: {exc}") from exc
        try:
            return _open_xdvdfs_copy(stream, "iso", target, game_hint=game_hint)
        except (VolumeError, ArkError) as exc:
            raise SourceError(str(exc)) from exc

    # 2. Games on Demand (.data dir, 00007000 dir, or <titleid> root)
    god = _resolve_god_data_dir(target)
    if god is not None:
        data_dir, header_tid = god
        try:
            stream = GodStream(data_dir)
            return _open_xdvdfs_copy(
                stream, "god", target, header_title_id=header_tid, game_hint=game_hint
            )
        except (VolumeError, ArkError, OSError) as exc:
            raise SourceError(str(exc)) from exc

    # 3. Extracted disc folder (contains gen/*.hdr)
    gen_dir = target / "gen"
    if gen_dir.is_dir():
        hdr_names = [f"gen/{p.name}" for p in gen_dir.iterdir() if p.is_file() and p.suffix.lower() == ".hdr"]
        hdr_rel = _find_main_hdr(hdr_names)
        if hdr_rel is not None:
            try:
                ark = DirArk(target, target / Path(*hdr_rel.split("/")))
            except (ArkError, OSError) as exc:
                raise SourceError(str(exc)) from exc
            title_id = None
            xex_path = target / "default.xex"
            if xex_path.is_file():
                try:
                    with open(xex_path, "rb") as f:
                        title_id = read_xex_title_id(f.read(_XEX_MAX_HEADER))
                except OSError:
                    pass
            game = _guess_game_from_ark(ark.version, set(ark.entries), title_id) or game_hint
            if not game:
                raise SourceError(f"unrecognized extracted Harmonix disc at {target}")
            fingerprint = hashlib.sha256(ark.raw_hdr).hexdigest()
            info = CopyInfo(
                game=game,
                display_name=GAME_NAMES.get(game, game.upper()),
                format="extracted_disc",
                path=str(target.resolve()),
                title_id=f"{title_id:08X}" if title_id is not None else None,
                fingerprint=fingerprint,
                tested=fingerprint in TESTED_FINGERPRINTS.get(game, set()),
                ark_version=ark.version,
            )
            return Copy(info, ark=ark, disc_dir=target)

    # 4. Extracted GH3 / GH:A disc folder (contains DATA/COMPRESSED/PAK/qb.pak.xen)
    data_comp = None
    for child_name in ("DATA", "data"):
        cand = target / child_name
        if cand.is_dir():
            for sub_name in ("COMPRESSED", "compressed"):
                if (cand / sub_name).is_dir():
                    data_comp = cand / sub_name
                    break
            if data_comp is not None:
                break
    if data_comp is not None:
        disc_map = {
            p.relative_to(target).as_posix().lower(): p
            for p in target.rglob("*")
            if p.is_file()
        }
        title_id = None
        if "default.xex" in disc_map:
            try:
                with open(disc_map["default.xex"], "rb") as f:
                    title_id = read_xex_title_id(f.read(_XEX_MAX_HEADER))
            except OSError:
                pass
        gh_game = _guess_gh3_family(set(disc_map), title_id, game_hint)
        if gh_game is not None:
            fingerprint = _fingerprint_gh3_paks(lambda rel: disc_map[rel].read_bytes(), set(disc_map))
            info = CopyInfo(
                game=gh_game,
                display_name=GAME_NAMES.get(gh_game, gh_game.upper()),
                format="extracted_disc",
                path=str(target.resolve()),
                title_id=f"{title_id:08X}" if title_id is not None else None,
                fingerprint=fingerprint,
                tested=fingerprint in TESTED_FINGERPRINTS.get(gh_game, set()),
                ark_version=None,
            )
            c = Copy(info, disc_dir=target)
            c._disc_dir_index = disc_map
            return c

    # 5. Extracted ARK root (unpacked files with songs/gen/songs.dtb or full GH2 char/ + config/gen/gh2.dtb)
    gh2_dtb = target / "config" / "gen" / "gh2.dtb"
    if gh2_dtb.is_file() and (target / "char" / "metal1").is_dir():
        dtb_bytes = gh2_dtb.read_bytes()
        extracted = {
            p.relative_to(target).as_posix().lower(): p
            for p in target.rglob("*")
            if p.is_file()
        }
        fingerprint = "dtb:" + hashlib.sha256(dtb_bytes).hexdigest()
        info = CopyInfo(
            game="gh2",
            display_name=GAME_NAMES["gh2"],
            format="extracted_ark",
            path=str(target.resolve()),
            title_id=None,
            fingerprint=fingerprint,
            tested=False,
            ark_version=None,
        )
        return Copy(info, extracted_files=extracted, disc_dir=target)

    catalog_path = target / "songs" / "gen" / "songs.dtb"
    if catalog_path.is_file():
        dtb_bytes = catalog_path.read_bytes()
        game = _guess_game_from_extracted_ark(target, dtb_bytes, game_hint)
        if not game:
            raise SourceError(f"could not determine which Rock Band game is extracted at {target}")
        extracted = {
            p.relative_to(target).as_posix().lower(): p
            for p in target.rglob("*")
            if p.is_file()
        }
        fingerprint = "dtb:" + hashlib.sha256(dtb_bytes).hexdigest()
        info = CopyInfo(
            game=game,
            display_name=GAME_NAMES.get(game, game.upper()),
            format="extracted_ark",
            path=str(target.resolve()),
            title_id=None,
            fingerprint=fingerprint,
            tested=False,
            ark_version=None,
        )
        return Copy(info, extracted_files=extracted, disc_dir=target)

    raise SourceError(f"no supported Xbox 360 copy found at {target}")


def discover_copies(
    path: Path | str,
    *,
    max_depth: int = 4,
    include_rb3: bool = False,
) -> list[CopyInfo]:
    """Identify all game copies inside a picked file or folder (bounded depth).

    Never searches outside `path`. Once a folder is identified as a copy (GoD,
    extracted disc, or extracted ARK), its subdirectories are not descended into.
    """
    root = Path(path)
    if not root.exists():
        raise SourceError(f"path does not exist: {root}")

    allowed = set(IMPORTABLE_GAMES) | ({"rb3"} if include_rb3 else set())
    found: list[CopyInfo] = []
    seen_paths: set[str] = set()

    def try_record(candidate: Path) -> bool:
        try:
            with open_copy(candidate) as copy:
                info = copy.identify()
        except SourceError:
            return False
        if info.game in allowed:
            norm = os.path.normcase(info.path)
            if norm not in seen_paths:
                seen_paths.add(norm)
                found.append(info)
        # Even if it's RB3 (excluded), it's a single game copy — don't recurse into it.
        return True

    if root.is_file():
        try_record(root)
        return found

    if try_record(root):
        return found

    def scan(directory: Path, depth: int):
        if depth > max_depth:
            return
        try:
            with os.scandir(directory) as it:
                entries = sorted(it, key=lambda e: e.name.lower())
        except OSError:
            return
        for entry in entries:
            entry_path = Path(entry.path)
            try:
                is_file = entry.is_file(follow_symlinks=False)
                is_dir = entry.is_dir(follow_symlinks=False)
            except OSError:
                continue
            if is_file:
                if entry.name.lower().endswith(".iso"):
                    try_record(entry_path)
            elif is_dir:
                if try_record(entry_path):
                    continue
                if depth < max_depth:
                    scan(entry_path, depth + 1)

    scan(root, 1)
    return found
