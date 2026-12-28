"""Where the Guitar Hero / Rock Band character tools (tools/gh2, gh3, ghwt, ghcheck) find their files.

Those tools work in one folder that holds your game copies, what extract.py pulls out of them
(extract/x_<game>) and their work folders (<game>-work, ghcheck, ...). Set the RB_IMPORTS
environment variable to that folder, e.g. on Windows:

    setx RB_IMPORTS D:\\rb-imports

Every default path these tools use is under it; their command-line options still override each one.
When RB_IMPORTS is unset, the defaults point at a placeholder folder named RB_IMPORTS-is-not-set,
so a tool that needs one fails with that name in its "not found" error.
"""

import os

ENV = "RB_IMPORTS"
UNSET = "RB_IMPORTS-is-not-set"


def root():
    """The rb-imports folder from the RB_IMPORTS environment variable, or the UNSET placeholder."""
    return os.environ.get(ENV, "").strip() or UNSET


def path(rel=""):
    """`rel` (backslash or slash separated, relative) under the rb-imports folder."""
    parts = [p for p in rel.replace("\\", "/").split("/") if p]
    return os.path.join(root(), *parts)
