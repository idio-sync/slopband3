"""Rock Band 1 content import specification."""
from .songs import RECIPES_VERSION as SONGS_RECIPE_VERSION, build_songs


def _build_songs(copy, out_root, **kwargs):
    return build_songs(copy, 1, out_root, **kwargs)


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
        ),
        builders={
            "songs": _build_songs,
        },
    )
