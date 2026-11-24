"""Rock Band 3 (+ optional Rock Band 3 Deluxe patch) ARK v6 reader.

Reads `gen/main_xbox.hdr` + `gen/main_xbox_*.ark` and, when present,
`gen/patch_xbox.hdr` + `gen/patch_xbox_*.ark` from band3's `game_data_root`.
Computes a deterministic `fingerprint` covering both headers so switching
between plain RB3 and RB3 Deluxe (or updating Deluxe) marks RB3-dependent
import types stale.
"""
from __future__ import annotations

import hashlib
from pathlib import Path

from .ark import ArkError, DirArk
from .copy import SourceError


class Rb3Source:
    """Read-only view over a Rock Band 3 game data directory."""

    def __init__(self, game_data_root: Path | str):
        self.root = Path(game_data_root).resolve()
        if not self.root.is_dir():
            raise SourceError(f"Rock Band 3 game data folder not found: {self.root}")
        main_hdr = self._find_hdr("main_xbox.hdr")
        if main_hdr is None:
            raise SourceError(
                f"Rock Band 3 archive header (gen/main_xbox.hdr) not found in {self.root}"
            )
        try:
            self.main_ark = DirArk(self.root, main_hdr)
        except ArkError as exc:
            raise SourceError(f"Could not open Rock Band 3 main ARK: {exc}") from exc

        patch_hdr = self._find_hdr("patch_xbox.hdr")
        self.patch_ark: DirArk | None = None
        if patch_hdr is not None:
            try:
                self.patch_ark = DirArk(self.root, patch_hdr)
            except ArkError as exc:
                raise SourceError(f"Could not open Rock Band 3 patch ARK: {exc}") from exc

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

    def _find_hdr(self, filename: str) -> Path | None:
        gen = self.root / "gen"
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
    def is_deluxe(self) -> bool:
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
        if hasattr(self.main_ark, "close"):
            self.main_ark.close()
        if self.patch_ark is not None and hasattr(self.patch_ark, "close"):
            self.patch_ark.close()

    def __enter__(self) -> Rb3Source:
        return self

    def __exit__(self, *_exc) -> None:
        self.close()
