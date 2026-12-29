"""Rock Band 3 ARK v6 reader: the game's main archive and the patch archive over it.

Reads `gen/main_xbox.hdr` + `gen/main_xbox_*.ark` and, when present, `gen/patch_xbox.hdr` +
`gen/patch_xbox_*.ark` from the player's copy, as band3 plays it (src/Content/game_version.h):
a folder, an `.iso` or a Games on Demand copy, with an added version's files (Title Update 5's
or Rock Band 3 Deluxe's) in place of the copy's own patch.

Computes a deterministic `fingerprint` covering both headers, the same for the same files
whatever they're read from, so switching version (or updating Deluxe) marks RB3-dependent
import types stale.
"""
from __future__ import annotations

import hashlib
from pathlib import Path

from .ark import ArkError, DirArk, StreamArk
from .copy import SourceError, god_data_dir
from .xdvdfs import SECTOR, GodStream, IsoStream, VolumeError, find_volume, walk

MAIN_HDR = "main_xbox.hdr"
PATCH_HDR = "patch_xbox.hdr"


class Rb3Source:
    """Read-only view over a copy of Rock Band 3, with a version's files over it."""

    def __init__(self, copy: Path | str, version: Path | str | None = None):
        self.root = Path(copy).resolve()
        self._stream: GodStream | IsoStream | None = None
        self._disc_files: dict[str, tuple[int, int]] = {}
        if not self.root.exists():
            raise SourceError(f"Rock Band 3 not found: {self.root}")
        try:
            if self._find_hdr(self.root, MAIN_HDR) is None:
                self._open_image()
            self._open_arks(Path(version) if version else None)
        except (ArkError, VolumeError, OSError) as exc:
            self.close()
            raise SourceError(f"Could not open Rock Band 3 at {self.root}: {exc}") from exc
        except SourceError:
            self.close()
            raise

        self._main_list = self.main_ark.list()
        self._main_set = set(self._main_list)
        self._patch_list = self.patch_ark.list() if self.patch_ark else []
        self._patch_set = set(self._patch_list)
        self._all_list = sorted(self._main_set | self._patch_set)

        h = hashlib.sha256()
        h.update(b"rb3-main:")
        h.update(hashlib.sha256(self.main_ark.raw_hdr).hexdigest().encode("ascii"))
        if self.patch_ark is not None:
            h.update(b"|patch:")
            h.update(hashlib.sha256(self.patch_ark.raw_hdr).hexdigest().encode("ascii"))
        else:
            h.update(b"|patch:none")
        self.fingerprint = h.hexdigest()

    def _open_image(self) -> None:
        """Open the copy as a disc image."""
        data_dir = god_data_dir(self.root)
        if data_dir is not None:
            self._stream = GodStream(data_dir)
        elif self.root.is_file():
            self._stream = IsoStream(self.root)
        else:
            return  # a folder without the game: _open_arks says so
        sector, size = find_volume(self._stream)
        self._disc_files = {
            path: (start * SECTOR, length) for path, start, length in walk(self._stream, sector, size)
        }

    def _open_arks(self, version: Path | None) -> None:
        main_ark = self._copy_ark(MAIN_HDR)
        if main_ark is None:
            raise SourceError(f"Rock Band 3 archive header (gen/{MAIN_HDR}) not found in {self.root}")
        self.main_ark = main_ark
        version_hdr = self._find_hdr(version, PATCH_HDR) if version else None
        self.patch_ark = DirArk(version, version_hdr) if version_hdr else self._copy_ark(PATCH_HDR)

    def _copy_ark(self, hdr_name: str) -> DirArk | StreamArk | None:
        """An archive of the copy itself; None when it doesn't have it."""
        if self._stream is None:
            hdr = self._find_hdr(self.root, hdr_name)
            return DirArk(self.root, hdr) if hdr else None
        for path in self._disc_files:
            if path.lower() == f"gen/{hdr_name}":
                return StreamArk(self._stream, self._disc_files, path)
        return None

    @staticmethod
    def _find_hdr(root: Path, filename: str) -> Path | None:
        gen = root / "gen"
        if not gen.is_dir():
            return None
        direct = gen / filename
        if direct.is_file():
            return direct
        target = filename.lower()
        for child in gen.iterdir():
            if child.is_file() and child.name.lower() == target:
                return child
        return None

    @property
    def has_patch(self) -> bool:
        return self.patch_ark is not None

    def list_main(self) -> list[str]:
        return list(self._main_list)

    def list_patch(self) -> list[str]:
        return list(self._patch_list)

    def list(self) -> list[str]:
        return list(self._all_list)

    def exists(self, relpath: str) -> bool:
        key = relpath.replace("\\", "/").lstrip("/").lower()
        return key in self._patch_set or key in self._main_set

    def read(self, relpath: str, *, prefer_patch: bool = True) -> bytes:
        key = relpath.replace("\\", "/").lstrip("/").lower()
        if prefer_patch and self.patch_ark is not None and key in self._patch_set:
            return self.patch_ark.read(key)
        if key in self._main_set:
            return self.main_ark.read(key)
        if self.patch_ark is not None and key in self._patch_set:
            return self.patch_ark.read(key)
        raise FileNotFoundError(f"Not found in Rock Band 3 ARK: {relpath}")

    def read_main(self, relpath: str) -> bytes:
        key = relpath.replace("\\", "/").lstrip("/").lower()
        return self.main_ark.read(key)

    def close(self) -> None:
        if self._stream is not None:
            self._stream.close()
            self._stream = None

    def __enter__(self) -> Rb3Source:
        return self

    def __exit__(self, *_exc) -> None:
        self.close()
