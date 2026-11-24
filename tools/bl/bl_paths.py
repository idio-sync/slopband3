"""Paths shared by the Brütal Legend import and verification tools."""
import os
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
WORK = Path(os.environ.get("BAND3_BL_WORK", REPO / "out" / "brutal-legend-probe")).resolve()
STEAM_PACKS = Path(os.environ.get(
    "BAND3_BL_PACKS", "C:/Program Files (x86)/Steam/steamapps/common/BrutalLegend/Win/Packs"
)).resolve()
