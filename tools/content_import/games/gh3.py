"""Guitar Hero III content import specification."""
from .gh_chars import GH3_CHARACTERS_RECIPE_VERSION, build_gh3_family_characters


def _build_characters(copy, out_root, **kwargs):
    return build_gh3_family_characters(copy, "gh3", out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="gh3",
        display_name="Guitar Hero III",
        title_id="415607F7",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="23 Guitar Hero III characters with portraits, hair/wing physics, and baked lighting",
                recipe_version=GH3_CHARACTERS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=130,
                estimated_seconds=240,
                output_subdir="game",
            ),
        ),
        builders={
            "characters": _build_characters,
        },
    )
