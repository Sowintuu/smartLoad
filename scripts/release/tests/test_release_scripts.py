"""Tests for the release scripts (depot, version check, UI pruning).

Run from ui/: python -m pytest ../scripts/release/tests
"""

import os
import sys
import zlib
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_version  # noqa: E402
import depot  # noqa: E402
import prune_ui  # noqa: E402

BASE = "https://example.org/smartLoad/updater"

CHANGELOG = """\
# Changelog

## [Unreleased] – next

### Plugin
- Not yet.

## [0.3.0b2] – 2026-12-02

### Plugin
- Second beta, with a **bold** word and `code`
  on two lines.

## [0.3.0b1] – 2026-12-01

- First beta.

## [0.2.0] – 2026-11-28

### Control window
- Release.

## [0.1.0] – 2026-10-27

- First.
"""


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def read_list(path):
    return path.read_text(encoding="utf-8").splitlines()


@pytest.fixture
def plugin_folder(tmp_path):
    src = tmp_path / "smartLoad"
    write(src / "lin_x64" / "smartLoad.xpl", "xpl")
    write(src / "profiles" / "toliss_a319.json", "{}")
    write(src / "profiles" / "user" / "mine.json", "{}")
    write(src / "ui" / "smartLoad-UI", "app")
    write(src / "ui" / "_internal" / "lib.so", "lib")
    write(src / "exports" / "a.json", "{}")
    write(src / "skunkcrafts" / "crc_cache.txt", "cache")
    write(src / "smartLoad.json", "{}")
    write(src / "smartLoad.log", "log")
    write(src / "smartLoad-UI.log", "log")
    write(src / "skunkcrafts_updater.cfg", "name|old")
    write(src / ".hidden", "x")
    write(src / "README.md", "readme")
    return src


def test_cfg_points_at_main_with_beta_channel():
    cfg = depot.make_cfg("0.3.0b1", "windows", BASE + "/")
    lines = cfg.splitlines()
    assert "module|" + BASE + "/windows/main" in lines
    assert "channel.Beta|" + BASE + "/windows/beta" in lines
    assert "version|0.3.0b1" in lines
    assert "locked|false" in lines and "zone|custom" in lines
    assert cfg.endswith("\n") and "\r" not in cfg


def test_build_lists_and_exclusions(plugin_folder, tmp_path):
    out = tmp_path / "depot"
    summary = depot.build(plugin_folder, out, "linux", "beta", "0.3.0b2",
                          BASE, changelog_md=CHANGELOG)
    white = read_list(out / depot.WHITELIST)
    paths = [line.split("|")[0] for line in white]
    assert paths == ["README.md", "lin_x64/smartLoad.xpl",
                     "profiles/toliss_a319.json", "ui/_internal/lib.so",
                     "ui/smartLoad-UI"]
    assert summary["files"] == 5
    crc = zlib.crc32(b"xpl") & 0xFFFFFFFF
    assert f"lin_x64/smartLoad.xpl|{crc}" in white
    assert "lin_x64/smartLoad.xpl|3" in read_list(out / depot.SIZESLIST)
    assert (out / "lin_x64" / "smartLoad.xpl").read_text() == "xpl"
    assert not (out / "smartLoad.json").exists()
    assert not (out / "profiles" / "user").exists()
    assert read_list(out / depot.BLACKLIST) == []
    # The uploaded configuration is the production one (module = main).
    cfg = read_list(out / depot.CFG)
    assert "module|" + BASE + "/linux/main" in cfg
    assert "version|0.3.0b2" in cfg


def test_macos_depot_has_no_window(plugin_folder, tmp_path):
    out = tmp_path / "depot"
    depot.build(plugin_folder, out, "macos", "main", "0.2.0", BASE)
    paths = [line.split("|")[0] for line in read_list(out / depot.WHITELIST)]
    assert not any(p.startswith("ui/") for p in paths)
    assert "profiles/toliss_a319.json" in paths


def test_blacklist_from_previous_depot(plugin_folder, tmp_path):
    first = tmp_path / "first"
    write(plugin_folder / "ui" / "_internal" / "old.so", "old")
    write(plugin_folder / "ui" / "_internal" / "Case.so", "case")
    depot.build(plugin_folder, first, "linux", "main", "0.2.0", BASE)
    os.remove(plugin_folder / "ui" / "_internal" / "old.so")
    os.rename(plugin_folder / "ui" / "_internal" / "Case.so",
              plugin_folder / "ui" / "_internal" / "case.so")
    second = tmp_path / "second"
    summary = depot.build(plugin_folder, second, "linux", "main", "0.2.1",
                          BASE, previous=str(first))
    # Renamed in case only: the same file on Windows/macOS, not deleted.
    assert summary["deleted"] == ["ui/_internal/old.so"]
    # Entries stay while the file is gone, and go once it is back.
    third = tmp_path / "third"
    depot.build(plugin_folder, third, "linux", "main", "0.2.2", BASE,
                previous=str(second))
    assert read_list(third / depot.BLACKLIST) == ["ui/_internal/old.so"]
    write(plugin_folder / "ui" / "_internal" / "old.so", "new")
    fourth = tmp_path / "fourth"
    depot.build(plugin_folder, fourth, "linux", "main", "0.2.3", BASE,
                previous=str(third))
    assert read_list(fourth / depot.BLACKLIST) == []


def test_previous_missing_is_empty(tmp_path):
    assert depot.read_previous(str(tmp_path / "none"), depot.WHITELIST) == ""
    assert depot.read_previous(None, depot.WHITELIST) == ""


def test_changelog_beta_and_main():
    beta = depot.make_changelog(CHANGELOG, "0.3.0b2", "beta")
    assert beta.startswith(
        "0.3.0b2\n- Plugin: Second beta, with a bold word and code "
        "on two lines.\n\n0.3.0b1\n- First beta.\n\n0.2.0\n")
    assert "Unreleased" not in beta and "Not yet" not in beta
    main = depot.make_changelog(CHANGELOG, "0.2.0", "main")
    assert main == ("0.2.0\n- Control window: Release.\n\n"
                    "0.1.0\n- First.\n")
    with pytest.raises(ValueError):
        depot.make_changelog(CHANGELOG, "9.9.9", "main")


def test_main_changelog_leaves_out_betas():
    text = CHANGELOG.replace("## [0.3.0b2]", "## [0.3.0]\n\n- Final.\n\n"
                             "## [0.3.0b2]", 1)
    main = depot.make_changelog(text, "0.3.0", "main")
    assert main.startswith("0.3.0\n- Final.\n\n0.2.0\n")


def test_check_version_rules():
    assert check_version.check("0.2.0", "0.2.0", "main") == []
    assert check_version.check("0.3.0b1", "0.3.0b1", "stage") == []
    assert check_version.check("0.3.0b1", "0.3.0b1", "main")
    assert check_version.check("0.2.0", "0.2.0", "stage")
    assert check_version.check("0.2.0", "0.2.1")
    assert check_version.check("0.2", "0.2")
    assert check_version.check("0.3.0-beta.1", "0.3.0-beta.1")
    assert check_version.check("0.2.0", "0.2.0", tag="v0.2.0") == []
    assert check_version.check("0.2.0", "0.2.0", tag="v0.1.0")


def test_repository_versions_agree():
    version, ui_version = check_version.read_versions()
    assert check_version.check(version, ui_version) == []


def test_prune_ui(tmp_path):
    dist = tmp_path / "smartLoad-UI"
    lib = dist / "_internal" / "PySide6" / "Qt" / "lib"
    keep = ["libQt6Widgets.so.6", "libicudata.so.73"]
    drop = ["libQt6Quick.so.6", "libQt6QmlModels.so.6", "libQt6Pdf.so.6",
            "libQt6VirtualKeyboardQml.so.6"]
    for name in keep + drop:
        write(lib / name, "x")
    write(dist / "_internal" / "PySide6" / "Qt" / "translations" / "qt_de.qm",
          "x")
    write(dist / "_internal" / "PySide6" / "Qt" / "plugins" / "imageformats"
          / "libqpdf.so", "x")
    write(dist / "_internal" / "PySide6" / "Qt" / "plugins" / "imageformats"
          / "libqpng.so", "x")
    write(dist / "_internal" / "opengl32sw.dll", "x")
    (dist / "_internal" / "libQt6Widgets.so.6").symlink_to(
        Path("PySide6/Qt/lib/libQt6Widgets.so.6"))
    removed = prune_ui.prune(dist)
    assert "_internal/libQt6Widgets.so.6" in removed
    assert not (dist / "_internal" / "libQt6Widgets.so.6").is_symlink()
    for name in keep:
        assert (lib / name).is_file()
    for name in drop:
        assert not (lib / name).exists()
    qt = dist / "_internal" / "PySide6" / "Qt"
    assert not (qt / "translations").exists()
    assert not (qt / "plugins" / "imageformats" / "libqpdf.so").exists()
    assert (qt / "plugins" / "imageformats" / "libqpng.so").exists()
    assert not (dist / "_internal" / "opengl32sw.dll").exists()
    assert prune_ui.prune(dist) == []
