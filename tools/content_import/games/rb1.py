"""Rock Band 1 content import specification."""
from .rb12_assets import (
    MOVIES_RECIPE_VERSION,
    SOUNDS_RECIPE_VERSION,
    VENUES_RECIPE_VERSION,
    build_movies,
    build_sounds,
    build_venues,
)
from .songs import RECIPES_VERSION as SONGS_RECIPE_VERSION, build_songs


def _build_songs(copy, out_root, **kwargs):
    return build_songs(copy, 1, out_root, **kwargs)


def _build_venues(copy, out_root, **kwargs):
    return build_venues(copy, 1, out_root, **kwargs)


def _build_sounds(copy, out_root, **kwargs):
    return build_sounds(copy, 1, out_root, **kwargs)


def _build_movies(copy, out_root, **kwargs):
    return build_movies(copy, 1, out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="rb1",
        display_name="Rock Band",
        title_id="45410829",
        content_types=(
            ContentTypeSpec(
                id="songs",
                label="Songs",
                description="Rock Band 1 disc songs (skips exports you already have)",
                recipe_version=SONGS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=False,
                estimated_mb=2400,
                estimated_seconds=120,
                output_subdir="songs",
            ),
            ContentTypeSpec(
                id="venues",
                label="Venues",
                description="41 Rock Band 1 venues (clubs, arenas, theaters), crowd audio, and band-name signs",
                recipe_version=VENUES_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=650,
                estimated_seconds=45,
                output_subdir="game",
            ),
            ContentTypeSpec(
                id="sounds",
                label="In-game sounds",
                description="Classic misses, overdrive, and count-in sounds (supplied by Rock Band 2 when both are added)",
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
                description="Rock Band 1 intro cinematic and end credits movies",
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
            "sounds": _build_sounds,
            "movies": _build_movies,
        },
    )
