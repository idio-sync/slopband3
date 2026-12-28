"""Band Hero content import specification."""
from .gh_chars import BH_CHARACTERS_RECIPE_VERSION, build_gh5_family_characters


def _build_characters(copy, out_root, **kwargs):
    return build_gh5_family_characters(copy, "bh", out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="bh",
        display_name="Band Hero",
        title_id="4156085C",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="17 Band Hero characters (Taylor Swift, Adam Levine, No Doubt, Electrika Steel, Quinton, Midori, and story outfits) with portraits, hair physics, and baked lighting",
                recipe_version=BH_CHARACTERS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=100,
                estimated_seconds=160,
                output_subdir="game",
            ),
        ),
        builders={
            "characters": _build_characters,
        },
    )
