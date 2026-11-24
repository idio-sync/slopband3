"""Rock Band 2 content import specification."""
from .songs import RECIPES_VERSION as SONGS_RECIPE_VERSION, build_songs


def _build_songs(copy, out_root, **kwargs):
    return build_songs(copy, 2, out_root, **kwargs)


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
        ),
        builders={
            "songs": _build_songs,
        },
    )
