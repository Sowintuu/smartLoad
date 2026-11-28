#!/usr/bin/env python3
"""Print the GitHub release text for a version from CHANGELOG.md.

    python scripts/release/release_notes.py 0.1.0 > notes.md
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# (file, what) of the release; {v} = version
FILES = (
    ("smartLoad-{v}-linux-x64.zip",
     "Linux: plugin and control window. Unpack it into "
     "`X-Plane 12/Resources/plugins/` (you get `plugins/smartLoad/`)."),
    ("smartLoad-{v}-windows-x64.zip",
     "Windows: plugin and control window, unpack the same way."),
    ("smartLoad-{v}-macos.zip",
     "macOS: plugin (universal) and control window for Apple silicon, "
     "unpack the same way."),
    ("smartload_ui-{v}-py3-none-any.whl",
     "Control window as Python package (any system with Python 3.10+, "
     "e.g. Intel Macs): `pip install smartload_ui-{v}-py3-none-any.whl`, "
     "then `smartload-ui`."),
    ("SHA256SUMS.txt", "Checksums."),
)

UPDATER = """\
Installed once, smartLoad can be kept up to date with the [SkunkCrafts
Updater](https://updater.skunkcrafts.com/) (channel **Release**, or
**Beta** for the test versions); on macOS it updates the plugin, the
control window comes with the zip. See the user guide.
"""

UNSIGNED = """\
The apps are not signed: Windows shows "Windows protected your PC" (More
info → Run anyway); on macOS open the app with right-click → Open the
first time. See the user guide (`docs/USER_GUIDE.md`, also in the plugin
zip) for the first steps.
"""


def downloads(version):
    rows = [f"| `{name.format(v=version)}` | {what.format(v=version)} |"
            for name, what in FILES]
    return ("## Downloads\n\n| File | What |\n|---|---|\n"
            + "\n".join(rows) + "\n\n" + UNSIGNED + "\n" + UPDATER)


PRERELEASE = """\
> **Beta for testing** (branch stage). It may contain errors and change
> behaviour before the next release.

"""


def changelog_section(version):
    text = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
    pattern = re.compile(
        rf"^## \[{re.escape(version)}\][^\n]*\n(.*?)(?=^## \[|\Z)",
        re.MULTILINE | re.DOTALL)
    match = pattern.search(text)
    return match.group(1).strip() if match else None


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    version = argv[1]
    section = changelog_section(version)
    if section is None:
        print(f"error: no section '## [{version}]' in CHANGELOG.md",
              file=sys.stderr)
        return 1
    print((PRERELEASE if "b" in version else "") + section + "\n\n"
          + downloads(version))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
