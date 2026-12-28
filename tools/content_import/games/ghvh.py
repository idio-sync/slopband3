"""Guitar Hero: Van Halen content import specification."""
from .gh_chars import GHVH_CHARACTERS_RECIPE_VERSION, build_ghm_family_characters


def _build_characters(copy, out_root, **kwargs):
    return build_ghm_family_characters(copy, "ghvh", out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="ghvh",
        display_name="Guitar Hero: Van Halen",
        title_id="4156083D",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="8 Guitar Hero: Van Halen characters (Eddie, Alex, David Lee Roth, and Wolfgang Van Halen in modern and vintage outfits) with portraits, hair physics, and baked lighting",
                recipe_version=GHVH_CHARACTERS_RECIPE_VERSION,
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
