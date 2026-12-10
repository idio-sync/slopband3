"""Game and content-type registry for tools/content_import."""
from dataclasses import asdict, dataclass, field
from typing import Callable

from . import bh, gh2, gh3, gh5, gha, ghm, ghvh, ghwor, ghwt, rb1, rb2


@dataclass(frozen=True)
class ContentTypeSpec:
    id: str
    label: str
    description: str
    recipe_version: int
    depends_on: tuple[str, ...] = ()
    requires_rb3: bool = False
    estimated_mb: int = 0
    estimated_seconds: int = 0
    output_subdir: str = "game"  # "songs" or "game"

    def to_dict(self) -> dict:
        return asdict(self)


@dataclass(frozen=True)
class GameSpec:
    id: str
    display_name: str
    title_id: str
    content_types: tuple[ContentTypeSpec, ...]
    builders: dict[str, Callable] = field(default_factory=dict)

    def content_type(self, type_id: str) -> ContentTypeSpec:
        for ct in self.content_types:
            if ct.id == type_id:
                return ct
        raise KeyError(f"unknown content type {type_id!r} for game {self.id!r}")

    def to_dict(self) -> dict:
        return {
            "id": self.id,
            "display_name": self.display_name,
            "title_id": self.title_id,
            "content_types": [ct.to_dict() for ct in self.content_types],
        }


GAMES: dict[str, GameSpec] = {
    "rb1": rb1.make_spec(ContentTypeSpec, GameSpec),
    "rb2": rb2.make_spec(ContentTypeSpec, GameSpec),
    "gh2": gh2.make_spec(ContentTypeSpec, GameSpec),
    "gh3": gh3.make_spec(ContentTypeSpec, GameSpec),
    "gha": gha.make_spec(ContentTypeSpec, GameSpec),
    "ghwt": ghwt.make_spec(ContentTypeSpec, GameSpec),
    "ghm": ghm.make_spec(ContentTypeSpec, GameSpec),
    "ghvh": ghvh.make_spec(ContentTypeSpec, GameSpec),
    "gh5": gh5.make_spec(ContentTypeSpec, GameSpec),
    "ghwor": ghwor.make_spec(ContentTypeSpec, GameSpec),
    "bh": bh.make_spec(ContentTypeSpec, GameSpec),
}

__all__ = ["ContentTypeSpec", "GAMES", "GameSpec"]
