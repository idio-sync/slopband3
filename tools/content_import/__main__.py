"""CLI entrypoint for `python -I -m content_import`."""
import sys

from .runner import main

if __name__ == "__main__":
    sys.exit(main())
