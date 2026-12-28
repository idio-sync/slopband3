"""Guitar Hero 5 content import specification."""
from .gh_chars import GH5_CHARACTERS_RECIPE_VERSION, build_gh5_family_characters


def _build_characters(copy, out_root, **kwargs):
    return build_gh5_family_characters(copy, "gh5", out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="gh5",
        display_name="Guitar Hero 5",
        title_id="41560840",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="15 Guitar Hero 5 characters (guest stars and story rockers) with portraits, hair physics, and baked lighting",
                recipe_version=GH5_CHARACTERS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=90,
                estimated_seconds=150,
                output_subdir="game",
            ),
        ),
        builders={
            "characters": _build_characters,
        },
    )
