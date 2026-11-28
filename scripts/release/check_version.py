#!/usr/bin/env python3
"""Check that all version numbers agree (and fit the release branch).

    python scripts/release/check_version.py [--branch main|stage] [vVERSION]

Sources: VERSION (plugin, via CMake) and ui/smartload_ui/__init__.py
(control window). A version is X.Y.Z (release, branch main) or X.Y.ZbN
(beta, branch stage; PEP 440, so the wheel takes it as it is). With
--branch, the kind must fit the branch; with a tag, it must be
"v" + VERSION. Prints the version; exit code 1 on a mismatch.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VERSION_RE = re.compile(r"^\d+\.\d+\.\d+(b\d+)?$")


def read_versions(root=ROOT):
    version = (root / "VERSION").read_text(encoding="utf-8").strip()
    init = (root / "ui" / "smartload_ui" / "__init__.py").read_text(
        encoding="utf-8")
    match = re.search(r'^__version__ = "([^"]+)"', init, re.MULTILINE)
    return version, match.group(1) if match else None


def is_beta(version):
    return "b" in version


def check(version, ui_version, branch=None, tag=None):
    """Returns the list of errors (empty if all is fine)."""
    errors = []
    if not VERSION_RE.match(version):
        errors.append(f"VERSION '{version}' is neither X.Y.Z nor X.Y.ZbN")
    if ui_version != version:
        errors.append(f"ui/smartload_ui/__init__.py has '{ui_version}', "
                      f"VERSION has '{version}'")
    if branch == "main" and is_beta(version):
        errors.append(f"'{version}' is a beta: main only takes X.Y.Z")
    if branch == "stage" and not is_beta(version):
        errors.append(f"'{version}' is a release: stage only takes betas "
                      f"(X.Y.ZbN)")
    if tag is not None and tag != f"v{version}":
        errors.append(f"tag '{tag}' does not match VERSION "
                      f"(expected 'v{version}')")
    return errors


def main(argv):
    args = argv[1:]
    branch = None
    if len(args) >= 2 and args[0] == "--branch":
        branch = args[1]
        args = args[2:]
        if branch not in ("main", "stage"):
            print(f"error: unknown branch '{branch}'", file=sys.stderr)
            return 1
    tag = args[0] if args else None
    version, ui_version = read_versions()
    errors = check(version, ui_version, branch, tag)
    for error in errors:
        print(f"error: {error}", file=sys.stderr)
    if errors:
        return 1
    print(version)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
