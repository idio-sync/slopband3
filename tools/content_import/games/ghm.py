"""Guitar Hero: Metallica content import specification."""
from .gh_chars import GHM_CHARACTERS_RECIPE_VERSION, build_ghm_family_characters


def _build_characters(copy, out_root, **kwargs):
    return build_ghm_family_characters(copy, "ghm", out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="ghm",
        display_name="Guitar Hero: Metallica",
        title_id="41560830",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="16 Guitar Hero: Metallica characters (Metallica modern, Classic, and Zombie, Lemmy, King Diamond, and Zach Harmon) with portraits, hair physics, and baked lighting",
                recipe_version=GHM_CHARACTERS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=95,
                estimated_seconds=160,
                output_subdir="game",
            ),
        ),
        builders={
            "characters": _build_characters,
        },
    )
