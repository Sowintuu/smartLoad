#!/usr/bin/env python3
"""Remove the Qt parts the control window never loads from a PyInstaller
build (release workflow, before packaging).

    python scripts/release/prune_ui.py DIST_DIR

The window uses QtCore, QtGui, QtWidgets and QtNetwork only. PyInstaller
also collects Qt Quick/QML, PDF and the virtual keyboard (pulled in by
Qt plugins) and the Qt translations (the window is in English). Nothing
that stays links against them (checked with readelf on Linux); on Linux
each library also exists twice in the zip and the update depot (symlinks
stored as files), so this saves about 50 MB per OS and channel. The
Windows software OpenGL fallback is not needed by a widgets window.

Linux: PyInstaller also puts symlinks to the Qt and ICU libraries into
_internal/. The zip and the update depot cannot keep symlinks, so every
one would be a second full copy (about 90 MB). They are not needed: the
PySide6 modules, Qt libraries and plugins find each other through their
RPATH ($ORIGIN/Qt/lib, $ORIGIN/../../lib), checked by starting the
window without them.

Not for the macOS app: changing the bundle breaks its (ad-hoc) signature,
and the macOS window is not in the update depot anyway.

Prints what was removed; exit code 1 if nothing matched (layout changed).
"""

import re
import shutil
import sys
from pathlib import Path

# Matched against the file or folder name.
PATTERNS = [re.compile(p, re.IGNORECASE) for p in (
    r"^(lib)?Qt6(Quick|Qml|Pdf|VirtualKeyboard)\w*\.(so\.6|dll|dylib)$",
    r"^(Qt)?(Quick|Qml|Pdf|VirtualKeyboard)\w*\.framework$",
    r"^(lib)?q?(pdf|qtvirtualkeyboardplugin)\.(so|dll|dylib)$",
    r"^opengl32sw\.dll$",
)]
TRANSLATIONS = "translations"


def remove_linux_links(dist):
    """Symlinks directly in _internal/ that point into the build."""
    internal = Path(dist) / "_internal"
    removed = []
    if not internal.is_dir():
        return removed
    root = Path(dist).resolve()
    for path in sorted(internal.iterdir()):
        if path.is_symlink() and root in path.resolve().parents:
            path.unlink()
            removed.append(path.relative_to(dist).as_posix())
    return removed


def prune(dist):
    removed = remove_linux_links(dist)
    for path in sorted(Path(dist).rglob("*"), reverse=True):
        if not (path.exists() or path.is_symlink()):
            continue
        name = path.name
        # Linux: PySide6/Qt/translations, Windows: PySide6/translations
        is_translations = (name == TRANSLATIONS and path.is_dir()
                           and path.parent.name in ("Qt", "PySide6"))
        if is_translations or any(p.match(name) for p in PATTERNS):
            if path.is_dir() and not path.is_symlink():
                shutil.rmtree(path)
            else:
                path.unlink()
            removed.append(path.relative_to(dist).as_posix())
    return removed


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    removed = prune(argv[1])
    for path in removed:
        print(f"removed {path}")
    if not removed:
        print("error: nothing to remove, check the patterns",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
