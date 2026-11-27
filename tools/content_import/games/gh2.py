"""Guitar Hero II content import specification."""
from .gh_chars import GH2_CHARACTERS_RECIPE_VERSION, build_gh2_characters


def make_spec(ContentTypeSpec, GameSpec):
    return GameSpec(
        id="gh2",
        display_name="Guitar Hero II",
        title_id="415607E7",
        content_types=(
            ContentTypeSpec(
                id="characters",
                label="Characters",
                description="19 Guitar Hero II characters with portraits, hair/cloth physics, and baked lighting",
                recipe_version=GH2_CHARACTERS_RECIPE_VERSION,
                depends_on=(),
                requires_rb3=True,
                estimated_mb=65,
                estimated_seconds=180,
                output_subdir="game",
            ),
        ),
        builders={
            "characters": build_gh2_characters,
        },
    )
