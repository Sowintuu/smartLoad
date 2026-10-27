# Releasing smartLoad

Versions follow semantic versioning (`X.Y.Z`): fixes raise Z, new features
Y. Versions below 1.0 are pre-releases for testing; 1.0 comes only after
everything is good and tested by the author.

The version lives in two places, kept equal by
`scripts/release/check_version.py` (run in every CI build):

- `VERSION` – plugin (read by `plugin/CMakeLists.txt`) and release workflow
- `ui/smartload_ui/__init__.py` (`__version__`) – control window and wheel

## Steps

1. Update `VERSION` and `__version__` (e.g. `0.1.1`).
2. In `CHANGELOG.md`, write the changes under `## [0.1.1] – <date>` (the
   release text is taken from this section; `release_notes.py` fails if it
   is missing).
3. Commit, push to `main`, wait for a green CI.
4. Optional dry run: GitHub → Actions → **Release** → **Run workflow**.
   It builds everything and keeps the files as the artifact
   `release-preview-<version>`, without a release.
5. Tag and push:
   ```sh
   git tag -a v0.1.1 -m "smartLoad 0.1.1"
   git push origin v0.1.1
   ```
6. The **Release** workflow runs the full CI, builds the control window
   (Linux, Windows, macOS Apple silicon, wheel), puts the three plugin
   builds into one zip and creates a **draft** release (marked
   *pre-release* below 1.0).
7. Download the files from the draft, test them (`docs/TESTPLAN.md`),
   then press **Publish release** on GitHub. If something is wrong: delete
   the draft and the tag (`git push --delete origin v0.1.1`), fix, repeat.

## Release files

| File | Content |
|---|---|
| `smartLoad-X.Y.Z-plugin.zip` | `smartLoad/` with `lin_x64/`, `win_x64/`, `mac_x64/` (universal), `profiles/`, README, user guide, changelog, license |
| `smartLoad-UI-X.Y.Z-linux-x64.tar.gz` | control window, PyInstaller folder build |
| `smartLoad-UI-X.Y.Z-windows-x64.zip` | control window, `smartLoad-UI.exe` |
| `smartLoad-UI-X.Y.Z-macos-arm64.zip` | `smartLoad-UI.app` (Apple silicon only; Intel Macs: wheel) |
| `smartload_ui-X.Y.Z-py3-none-any.whl`, `smartload_ui-X.Y.Z.tar.gz` | control window as Python package |
| `SHA256SUMS.txt` | checksums |

The apps are not signed or notarised (Windows SmartScreen and macOS
Gatekeeper warn on the first start). PyInstaller is pinned in
`release.yml`; the Linux app needs a glibc at least as new as the runner's
(Ubuntu 24.04) and the usual desktop libraries Qt uses (`libEGL`, `libGL`,
`libxkbcommon`, `libfontconfig`, `libdbus`), present on normal desktops.
