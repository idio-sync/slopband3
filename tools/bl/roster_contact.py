"""Build a contact sheet of Band3's captured geometry under neutral lighting."""
from pathlib import Path
import sys

from PIL import Image, ImageDraw, ImageFont, ImageOps

from build_roster import CAST


def main(root):
    tile_w, tile_h = 300, 350
    sheet = Image.new("RGB", (tile_w * 4, tile_h * 3), "#171921")
    font = ImageFont.truetype(r"C:\Windows\Fonts\segoeui.ttf", 17)
    draw = ImageDraw.Draw(sheet)
    for i, character in enumerate(CAST):
        candidates = sorted(root.rglob(f"blfinal_{character.id}_{character.prefab}_front_neutral.png"))
        if not candidates:
            candidates = sorted(root.rglob(f"blqa_{character.id}_{character.prefab}_front_neutral.png"))
        if not candidates and character.id == "lars":
            candidates = sorted(root.rglob("bl_revised_a_01_prefab_bl_lars_front_neutral.png"))
        x, y = i % 4 * tile_w, i // 4 * tile_h
        if candidates:
            preview = ImageOps.fit(Image.open(candidates[-1]).convert("RGB"), (280, 298))
            sheet.paste(preview, (x + 10, y + 10))
        draw.text((x + 10, y + 320), character.name, font=font, fill="#ffffff")
    sheet.save(root / "roster_review.png")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
