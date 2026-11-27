"""Guitar Hero: Aerosmith content import specification."""
from .gh_chars import GHA_CHARACTERS_RECIPE_VERSION, build_gh3_family_characters


def _build_characters(copy, out_root, **kwargs):
    return build_gh3_family_characters(copy, "gha", out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="gha",
        display_name="Guitar Hero: Aerosmith",
        title_id="41560819",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="6 Guitar Hero: Aerosmith characters (Aerosmith and DMC) with portraits and baked lighting",
                recipe_version=GHA_CHARACTERS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=40,
                estimated_seconds=90,
                output_subdir="game",
            ),
        ),
        builders={
            "characters": _build_characters,
        },
    )
