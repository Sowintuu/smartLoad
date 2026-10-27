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
    ("smartLoad-{v}-plugin.zip",
     "The X-Plane plugin for Linux, Windows and macOS. Unpack it into "
     "`X-Plane 12/Resources/plugins/` (you get `plugins/smartLoad/`)."),
    ("smartLoad-UI-{v}-linux-x64.tar.gz",
     "Control window for Linux: unpack, run `smartLoad-UI/smartLoad-UI`."),
    ("smartLoad-UI-{v}-windows-x64.zip",
     "Control window for Windows: unpack, run "
     "`smartLoad-UI\\smartLoad-UI.exe`."),
    ("smartLoad-UI-{v}-macos-arm64.zip",
     "Control window for Macs with Apple silicon: unpack, open "
     "`smartLoad-UI.app`."),
    ("smartload_ui-{v}-py3-none-any.whl",
     "Control window as Python package (any system with Python 3.10+): "
     "`pip install smartload_ui-{v}-py3-none-any.whl`, then "
     "`smartload-ui`."),
    ("SHA256SUMS.txt", "Checksums."),
)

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
            + "\n".join(rows) + "\n\n" + UNSIGNED)


PRERELEASE = """\
> **Pre-release for testing.** Versions below 1.0 are not yet feature
> complete and may change behaviour between versions.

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
    major = int(version.split(".")[0])
    print((PRERELEASE if major < 1 else "") + section + "\n\n"
          + downloads(version))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
