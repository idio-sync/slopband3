"""Guitar Hero: Warriors of Rock content import specification."""
from .gh_chars import GHWOR_CHARACTERS_RECIPE_VERSION, build_gh5_family_characters


def _build_characters(copy, out_root, **kwargs):
    return build_gh5_family_characters(copy, "ghwor", out_root, **kwargs)


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="ghwor",
        display_name="Guitar Hero: Warriors of Rock",
        title_id="41560883",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="22 Guitar Hero: Warriors of Rock characters (warriors, street outfits, Demigod, Minotaur, and Arthas) with portraits and baked lighting",
                recipe_version=GHWOR_CHARACTERS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=130,
                estimated_seconds=200,
                output_subdir="game",
            ),
        ),
        builders={
            "characters": _build_characters,
        },
    )
