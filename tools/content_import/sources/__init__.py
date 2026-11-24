"""Source readers for Xbox 360 game copies (GoD, ISO, extracted disc/ARK)."""
from .copy import (
    Copy,
    CopyInfo,
    SourceError,
    TESTED_FINGERPRINTS,
    TITLE_IDS,
    discover_copies,
    open_copy,
    read_xex_title_id,
)
from .rb3 import Rb3Source

__all__ = [
    "Copy",
    "CopyInfo",
    "Rb3Source",
    "SourceError",
    "TESTED_FINGERPRINTS",
    "TITLE_IDS",
    "discover_copies",
    "open_copy",
    "read_xex_title_id",
]
