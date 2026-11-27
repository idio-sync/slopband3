"""Guitar Hero World Tour content import specification."""
from .gh_chars import GHWT_CHARACTERS_RECIPE_VERSION, build_ghwt_characters


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="ghwt",
        display_name="Guitar Hero World Tour",
        title_id="4156081A",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="28 Guitar Hero World Tour characters (10 guest rockers and 18 story characters) with portraits, hair/cloth physics, and baked lighting",
                recipe_version=GHWT_CHARACTERS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=150,
                estimated_seconds=240,
                output_subdir="game",
            ),
        ),
        builders={
            "characters": build_ghwt_characters,
        },
    )
