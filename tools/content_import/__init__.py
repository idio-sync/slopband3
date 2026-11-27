"""Self-contained Xbox 360 content importer package for band3.

This package uses only the Python standard library for Phase 1-4 (RB1/RB2 disc
songs) and is packaged directly into <band3>/content_import/ so band3 can run
`python -I -m content_import ...` with no external dependencies.
"""

PROTOCOL_PREFIX = "@@IMPORT "
SCHEMA_VERSION = 1

__all__ = ["PROTOCOL_PREFIX", "SCHEMA_VERSION"]
