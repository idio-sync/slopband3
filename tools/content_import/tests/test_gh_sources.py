"""Synthetic unit tests for GH2, GH3, and GH:A copy identification & discovery."""
from pathlib import Path
import struct
import tempfile
import unittest

from content_import.sources.copy import discover_copies, open_copy
from content_import.tests.fixtures import make_ark, make_xex2, make_xdvdfs, write_iso_copy


class GhSourcesTests(unittest.TestCase):
    def test_gh2_iso_and_extracted_disc(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            hdr, parts = make_ark(3, {"config/gen/gh2.dtb": b"\x00" * 16}, ark_base="main")
            disc_files = {
                "default.xex": make_xex2(0x415607E7),
                "gen/main.hdr": hdr,
            }
            for name, data in parts.items():
                disc_files[name if name.startswith("gen/") else f"gen/{name}"] = data
            iso = write_iso_copy(root / "gh2.iso", make_xdvdfs(disc_files))
            with open_copy(iso) as c:
                info = c.identify()
                self.assertEqual(info.game, "gh2")
                self.assertEqual(info.display_name, "Guitar Hero II")
                self.assertEqual(info.title_id, "415607E7")
                self.assertEqual(info.ark_version, 3)
                self.assertTrue(c.exists("config/gen/gh2.dtb"))

    def test_gh3_and_gha_extracted_discs_and_isos(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            # GH3 ISO
            write_iso_copy(
                root / "gh3.iso",
                make_xdvdfs(
                    {
                        "default.xex": make_xex2(0x415607F7),
                        "DATA/COMPRESSED/PAK/qb.pak.xen": b"gh3-qb-pak",
                        "DATA/COMPRESSED/PAK/qb.pab.xen": b"gh3-qb-pab",
                        "DATA/COMPRESSED/ZONES/global.pak.xen": b"gh3-global",
                        "DATA/COMPRESSED/PAK/axel_1.pak.xen": b"axel-data",
                    }
                ),
            )
            # GH:A extracted disc folder
            gha_dir = root / "gha_disc"
            for rel, data in {
                "default.xex": make_xex2(0x41560819),
                "DATA/COMPRESSED/PAK/qb.pak.xen": b"gha-qb-pak",
                "DATA/COMPRESSED/PAK/qb.pab.xen": b"gha-qb-pab",
                "DATA/COMPRESSED/ZONES/global.pak.xen": b"gha-global",
                "DATA/COMPRESSED/PAK/JoeP_1.pak.xen": b"joep-data",
            }.items():
                p = gha_dir / Path(*rel.split("/"))
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(data)

            found = discover_copies(root)
            by_game = {c.game: c for c in found}
            self.assertIn("gh3", by_game)
            self.assertIn("gha", by_game)
            self.assertEqual(by_game["gh3"].title_id, "415607F7")
            self.assertEqual(by_game["gha"].title_id, "41560819")
            self.assertNotEqual(by_game["gh3"].fingerprint, by_game["gha"].fingerprint)

            # Case-insensitive disc read on extracted GH:A disc
            with open_copy(gha_dir) as c:
                self.assertEqual(c.read_disc("data/compressed/pak/joep_1.pak.xen"), b"joep-data")

    def test_ghwt_iso_extracted_and_rejects_other_neversoft_titles(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            # GHWT ISO (Title ID 4156081A)
            write_iso_copy(
                root / "ghwt.iso",
                make_xdvdfs(
                    {
                        "default.xex": make_xex2(0x4156081A),
                        "DATA/COMPRESSED/PAK/qb.pak.xen": b"ghwt-qb-pak",
                        "DATA/COMPRESSED/PAK/qb.pab.xen": b"ghwt-qb-pab",
                        "DATA/COMPRESSED/ZONES/global.pak.xen": b"ghwt-global",
                        "DATA/COMPRESSED/PAK/global_model_tex.pak.xen": b"ghwt-gtex",
                        "DATA/COMPRESSED/MODELS/TALENT/ozzy.skin.xen": b"ozzy-skin",
                        "DATA/COMPRESSED/MODELS/TALENT/hayleywilliams.skin.xen": b"hayley-skin",
                    }
                ),
            )
            # Unsupported Neversoft title (e.g. GH: Smash Hits 41560842) must NOT match as GHWT
            write_iso_copy(
                root / "ghsh.iso",
                make_xdvdfs(
                    {
                        "default.xex": make_xex2(0x41560842),
                        "DATA/COMPRESSED/PAK/qb.pak.xen": b"ghsh-qb-pak",
                        "DATA/COMPRESSED/ZONES/global.pak.xen": b"ghsh-global",
                        "DATA/COMPRESSED/PAK/global_model_tex.pak.xen": b"ghsh-gtex",
                    }
                ),
            )
            # Extracted GHWT disc without default.xex (detected by unique talent skins)
            wt_dir = root / "ghwt_extracted"
            for rel, data in {
                "DATA/COMPRESSED/PAK/qb.pak.xen": b"ghwt-qb-pak-2",
                "DATA/COMPRESSED/ZONES/global.pak.xen": b"ghwt-global-2",
                "DATA/COMPRESSED/MODELS/TALENT/ozzy.skin.xen": b"ozzy-skin",
                "DATA/COMPRESSED/MODELS/TALENT/hayleywilliams.skin.xen": b"hayley-skin",
            }.items():
                p = wt_dir / Path(*rel.split("/"))
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(data)

            found = discover_copies(root)
            self.assertEqual(len(found), 2)
            self.assertTrue(all(c.game == "ghwt" for c in found))
            formats = {c.format: c for c in found}
            self.assertEqual(formats["iso"].title_id, "4156081A")
            self.assertEqual(formats["iso"].display_name, "Guitar Hero World Tour")
            self.assertIsNone(formats["extracted_disc"].title_id)

    def test_gh5_ghwor_bh_isos_extracted_and_slice_reads(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            pab_payload = b"HEADER__" + b"SLICE_TARGET_BYTES" + b"__TRAILER"
            for slug, tid, zone in (
                ("gh5", 0x41560840, "DATA/COMPRESSED/ZONES/z_carhenge.pak.xen"),
                ("ghwor", 0x41560883, "DATA/COMPRESSED/ZONES/z_barbarian.pak.xen"),
                ("bh", 0x4156085C, "DATA/COMPRESSED/ZONES/z_awardshow.pak.xen"),
            ):
                write_iso_copy(
                    root / f"{slug}.iso",
                    make_xdvdfs(
                        {
                            "default.xex": make_xex2(tid),
                            "DATA/COMPRESSED/PAK/qb.pak.xen": f"{slug}-qb".encode(),
                            "DATA/COMPRESSED/PAK/qb.pab.xen": f"{slug}-pab".encode(),
                            "DATA/COMPRESSED/ZONES/global.pak.xen": f"{slug}-global".encode(),
                            "DATA/PAK/ARCHIVE/cas_pieces.pak.xen": b"pak-hdr",
                            "DATA/PAK/ARCHIVE/cas_pieces.pab.xen": pab_payload,
                            zone: b"zone-data",
                        }
                    ),
                )
                ext_dir = root / f"{slug}_extracted"
                for rel, data in {
                    "DATA/COMPRESSED/PAK/qb.pak.xen": f"{slug}-qb-e".encode(),
                    "DATA/COMPRESSED/ZONES/global.pak.xen": f"{slug}-global-e".encode(),
                    "DATA/PAK/ARCHIVE/cas_pieces.pak.xen": b"pak-hdr",
                    "DATA/PAK/ARCHIVE/cas_pieces.pab.xen": pab_payload,
                    zone: b"zone-data",
                }.items():
                    p = ext_dir / Path(*rel.split("/"))
                    p.parent.mkdir(parents=True, exist_ok=True)
                    p.write_bytes(data)

            found = discover_copies(root)
            self.assertEqual(len(found), 6)
            iso_by_game = {c.game: c for c in found if c.format == "iso"}
            ext_by_game = {c.game: c for c in found if c.format == "extracted_disc"}
            self.assertEqual(set(iso_by_game), {"gh5", "ghwor", "bh"})
            self.assertEqual(set(ext_by_game), {"gh5", "ghwor", "bh"})
            self.assertEqual(iso_by_game["gh5"].title_id, "41560840")
            self.assertEqual(iso_by_game["ghwor"].title_id, "41560883")
            self.assertEqual(iso_by_game["bh"].title_id, "4156085C")

            # Verify read_disc_slice works identically on ISO and extracted disc
            for target in (root / "gh5.iso", root / "gh5_extracted"):
                with open_copy(target) as c:
                    self.assertEqual(
                        c.read_disc_slice("data/pak/archive/cas_pieces.pab.xen", 8, 18),
                        b"SLICE_TARGET_BYTES",
                    )

    def test_ghm_and_ghvh_isos_and_extracted_discs(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            for slug, tid, name, zone in (
                ("ghm", 0x41560830, "Guitar Hero: Metallica", "DATA/COMPRESSED/ZONES/z_mop.pak.xen"),
                ("ghvh", 0x4156083D, "Guitar Hero: Van Halen", "DATA/COMPRESSED/ZONES/z_frankenstrat.pak.xen"),
            ):
                write_iso_copy(
                    root / f"{slug}.iso",
                    make_xdvdfs(
                        {
                            "default.xex": make_xex2(tid),
                            "DATA/COMPRESSED/PAK/qb.pak.xen": f"{slug}-qb".encode(),
                            "DATA/COMPRESSED/PAK/qb.pab.xen": f"{slug}-pab".encode(),
                            "DATA/COMPRESSED/ZONES/global.pak.xen": f"{slug}-global".encode(),
                            "DATA/PAK/CAS/cas_full_parts.pak.xen": f"{slug}-cas".encode(),
                            zone: b"zone-data",
                        }
                    ),
                )
                ext_dir = root / f"{slug}_extracted"
                for rel, data in {
                    "DATA/COMPRESSED/PAK/qb.pak.xen": f"{slug}-qb-e".encode(),
                    "DATA/COMPRESSED/ZONES/global.pak.xen": f"{slug}-global-e".encode(),
                    "DATA/PAK/CAS/cas_full_parts.pak.xen": f"{slug}-cas-e".encode(),
                    zone: b"zone-data",
                }.items():
                    p = ext_dir / Path(*rel.split("/"))
                    p.parent.mkdir(parents=True, exist_ok=True)
                    p.write_bytes(data)

            found = discover_copies(root)
            self.assertEqual(len(found), 4)
            iso_by_game = {c.game: c for c in found if c.format == "iso"}
            ext_by_game = {c.game: c for c in found if c.format == "extracted_disc"}
            self.assertEqual(set(iso_by_game), {"ghm", "ghvh"})
            self.assertEqual(set(ext_by_game), {"ghm", "ghvh"})
            self.assertEqual(iso_by_game["ghm"].title_id, "41560830")
            self.assertEqual(iso_by_game["ghm"].display_name, "Guitar Hero: Metallica")
            self.assertEqual(iso_by_game["ghvh"].title_id, "4156083D")
            self.assertEqual(iso_by_game["ghvh"].display_name, "Guitar Hero: Van Halen")
            self.assertIsNone(ext_by_game["ghm"].title_id)
            self.assertIsNone(ext_by_game["ghvh"].title_id)


if __name__ == "__main__":
    unittest.main()
