"""Unit tests for Rb3Source, movies builder, NumPy patchbake, and runner asset commands."""
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

_TOOLS_DIR = str(Path(__file__).resolve().parents[2])
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from content_import import PROTOCOL_PREFIX
from content_import.games import GAMES
from content_import.games.rb12_assets import build_movies
from content_import.runner import main as runner_main
from content_import.sources import Rb3Source, open_copy
from content_import.tests.fixtures import (
    make_ark,
    make_disc_files,
    make_xdvdfs,
    write_god_copy,
)


def _run_cli(argv: list[str]) -> tuple[int, list[dict]]:
    buf = io.StringIO()
    with patch("sys.stdout", buf):
        code = runner_main(argv)
    events = [
        json.loads(line[len(PROTOCOL_PREFIX):])
        for line in buf.getvalue().splitlines()
        if line.startswith(PROTOCOL_PREFIX)
    ]
    return code, events


class Rb3AndAssetsTest(unittest.TestCase):
    def test_rb3_source_plain_vs_deluxe_fingerprint_and_overlay(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            gen = root / "gen"
            gen.mkdir()
            main_hdr, main_parts = make_ark(
                6,
                {
                    "ui/customize/gen/assets.dtb": b"MAIN_ASSETS",
                    "world/venue/arena/arena_01/gen/arena_01.milo_xbox": b"ARENA01",
                },
            )
            (gen / "main_xbox.hdr").write_bytes(main_hdr)
            for fname, part in main_parts.items():
                (gen / fname).write_bytes(part)

            with Rb3Source(root) as plain:
                self.assertFalse(plain.is_deluxe)
                self.assertEqual(plain.read("ui/customize/gen/assets.dtb"), b"MAIN_ASSETS")
                plain_fp = plain.fingerprint
                self.assertEqual(len(plain_fp), 64)

            # Add Deluxe patch_xbox.hdr overriding assets.dtb and adding a Deluxe font
            patch_hdr, patch_parts = make_ark(
                6,
                {
                    "ui/customize/gen/assets.dtb": b"DX_ASSETS",
                    "ui/resource/fonts/gen/dx_font.milo_xbox": b"DXFONT",
                },
                ark_base="patch_xbox",
            )
            (gen / "patch_xbox.hdr").write_bytes(patch_hdr)
            for fname, part in patch_parts.items():
                (gen / fname).write_bytes(part)

            with Rb3Source(root) as dx:
                self.assertTrue(dx.is_deluxe)
                self.assertNotEqual(dx.fingerprint, plain_fp)
                self.assertEqual(dx.read("ui/customize/gen/assets.dtb"), b"DX_ASSETS")
                self.assertEqual(dx.read_main("ui/customize/gen/assets.dtb"), b"MAIN_ASSETS")
                self.assertTrue(dx.exists("ui/resource/fonts/gen/dx_font.milo_xbox"))

            code, events = _run_cli(["rb3-info", "--rb3", str(root)])
            self.assertEqual(code, 0)
            self.assertEqual(events[0]["stage"], "rb3_info")
            self.assertTrue(events[0]["is_deluxe"])
            self.assertEqual(events[0]["rb3_fingerprint"], dx.fingerprint)

    def test_describe_lists_all_rb1_and_rb2_phase5_types(self):
        self.assertEqual([ct.id for ct in GAMES["rb1"].content_types], ["songs", "venues", "sounds", "movies"])
        self.assertEqual(
            [ct.id for ct in GAMES["rb2"].content_types],
            ["songs", "venues", "characters", "clothes", "sounds", "movies"],
        )
        self.assertEqual(GAMES["rb2"].content_type("characters").depends_on, ("clothes",))

    def test_build_movies_from_god_copy(self):
        disc_files, _ = make_disc_files("rb2", [("everlong", "Everlong", None)])
        disc_files["videos/rb2_cinematic.bik"] = b"BIKi_RB2_INTRO"
        disc_files["videos/rb2_endcredits.bik"] = b"BIKi_RB2_CREDITS"
        xdvdfs = make_xdvdfs(disc_files)
        with tempfile.TemporaryDirectory() as tmp:
            root = write_god_copy(Path(tmp) / "copy", 0x45410869, xdvdfs)
            out_dir = Path(tmp) / "out"
            with open_copy(root) as copy:
                res = build_movies(copy, 2, out_dir)
            self.assertEqual(res.items_built, ["rb2_cinematic.bik", "rb2_endcredits.bik"])
            self.assertEqual(res.items_failed, {})
            self.assertEqual(len(res.files), 2)
            intro = out_dir / "game" / "videos" / "rb2" / "rb2_cinematic.bik"
            self.assertEqual(intro.read_bytes(), b"BIKi_RB2_INTRO")
            self.assertEqual(
                res.files[0].sha256,
                hashlib.sha256(b"BIKi_RB2_INTRO").hexdigest(),
            )

    def test_patchbake_numpy_nearest_centroids_exact(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest("numpy not installed in test interpreter")
        rb12_dir = str(Path(__file__).resolve().parents[1] / "rb12")
        if rb12_dir not in sys.path:
            sys.path.insert(0, rb12_dir)
        import patchbake  # type: ignore

        rng = np.random.default_rng(42)
        cent = rng.uniform(-10.0, 10.0, size=(300, 3))
        pts = rng.uniform(-10.0, 10.0, size=(40, 3))
        got = patchbake._nearest_centroids(pts, cent, k=24, chunk_size=13)
        self.assertEqual(got.shape, (40, 24))
        for i in range(len(pts)):
            dists = ((cent - pts[i]) ** 2).sum(1)
            expected = np.argsort(dists, kind="stable")[:24]
            self.assertTrue(np.array_equal(got[i], expected))


if __name__ == "__main__":
    unittest.main()
