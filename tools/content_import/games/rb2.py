"""Rock Band 2 content import specification."""
from .rb12_assets import (
    CHARACTERS_RECIPE_VERSION,
    CLOTHES_RECIPE_VERSION,
    MOVIES_RECIPE_VERSION,
    SOUNDS_RECIPE_VERSION,
    VENUES_RECIPE_VERSION,
    build_characters,
    build_clothes,
    build_movies,
    build_sounds,
    build_venues,
)
from .songs import RECIPES_VERSION as SONGS_RECIPE_VERSION, build_songs


def _build_songs(copy, out_root, **kwargs):
    return build_songs(copy, 2, out_root, **kwargs)


def _build_venues(copy, out_root, **kwargs):
    return build_venues(copy, 2, out_root, **kwargs)


def _build_clothes(copy, out_root, **kwargs):
    return build_clothes(copy, out_root, **kwargs)


def _build_characters(copy, out_root, **kwargs):
    return build_characters(copy, out_root, **kwargs)


def _build_sounds(copy, out_root, **kwargs):
    return build_sounds(copy, 2, out_root, **kwargs)


def _build_movies(copy, out_root, **kwargs):
    return build_movies(copy, 2, out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="rb2",
        display_name="Rock Band 2",
        title_id="45410869",
        content_types=(
            ContentTypeSpec(
                id="songs",
                label="Songs",
                description="Rock Band 2 disc songs (skips exports you already have)",
                recipe_version=SONGS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=False,
                estimated_mb=3500,
                estimated_seconds=180,
                output_subdir="songs",
            ),
            ContentTypeSpec(
                id="venues",
                label="Venues",
                description="56 Rock Band 2 venues (clubs, arenas, theaters), crowd audio, and band-name signs",
                recipe_version=VENUES_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=950,
                estimated_seconds=60,
                output_subdir="game",
            ),
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="99 classic Rock Band 1 & 2 characters (requires Clothes)",
                recipe_version=CHARACTERS_RECIPE_VERSION,
                depends_on=("clothes",),
                requires_rb3=True,
                estimated_mb=5,
                estimated_seconds=5,
                output_subdir="game",
            ),
            ContentTypeSpec(
                id="clothes",
                label="Clothes",
                description="241 classic tops, hair, hats, bandanas, and gloves",
                recipe_version=CLOTHES_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=180,
                estimated_seconds=90,
                output_subdir="game",
            ),
            ContentTypeSpec(
                id="sounds",
                label="In-game sounds",
                description="Classic misses, overdrive, and count-in sounds",
                recipe_version=SOUNDS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=5,
                estimated_seconds=5,
                output_subdir="game",
            ),
            ContentTypeSpec(
                id="movies",
                label="Intro & credits movies",
                description="Rock Band 2 intro cinematic and end credits movies",
                recipe_version=MOVIES_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=False,
                estimated_mb=220,
                estimated_seconds=5,
                output_subdir="game",
            ),
        ),
        builders={
            "songs": _build_songs,
            "venues": _build_venues,
            "clothes": _build_clothes,
            "characters": _build_characters,
            "sounds": _build_sounds,
            "movies": _build_movies,
        },
    )
