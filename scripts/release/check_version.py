#!/usr/bin/env python3
"""Check that all version numbers agree (and match a release tag).

    python scripts/release/check_version.py [vX.Y.Z]

Sources: VERSION (plugin, via CMake) and ui/smartload_ui/__init__.py
(control window). With a tag, it must be "v" + VERSION. Prints the
version; exit code 1 on a mismatch.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VERSION_RE = re.compile(r"^\d+\.\d+\.\d+$")


def read_versions():
    version = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
    init = (ROOT / "ui" / "smartload_ui" / "__init__.py").read_text(
        encoding="utf-8")
    match = re.search(r'^__version__ = "([^"]+)"', init, re.MULTILINE)
    return version, match.group(1) if match else None


def main(argv):
    version, ui_version = read_versions()
    errors = []
    if not VERSION_RE.match(version):
        errors.append(f"VERSION '{version}' is not X.Y.Z")
    if ui_version != version:
        errors.append(f"ui/smartload_ui/__init__.py has '{ui_version}', "
                      f"VERSION has '{version}'")
    if len(argv) > 1 and argv[1] != f"v{version}":
        errors.append(f"tag '{argv[1]}' does not match VERSION "
                      f"(expected 'v{version}')")
    for error in errors:
        print(f"error: {error}", file=sys.stderr)
    if errors:
        return 1
    print(version)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
