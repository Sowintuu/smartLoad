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
   (Linux, Windows, macOS Apple silicon, wheel), puts plugin and window
   for each system into one zip and creates a **draft** release (marked
   *pre-release* below 1.0).
7. Download the files from the draft, test them (`docs/TESTPLAN.md`),
   then press **Publish release** on GitHub. If something is wrong: delete
   the draft and the tag (`git push --delete origin v0.1.1`), fix, repeat.

## Release files

| File | Content |
|---|---|
| `smartLoad-X.Y.Z-linux-x64.zip` | `smartLoad/` with `lin_x64/`, `ui/` (control window, PyInstaller folder build), `profiles/`, README, user guide, changelog, license |
| `smartLoad-X.Y.Z-windows-x64.zip` | same with `win_x64/` and `ui/smartLoad-UI.exe` |
| `smartLoad-X.Y.Z-macos.zip` | same with `mac_x64/` (universal) and `ui/smartLoad-UI.app` (Apple silicon only; Intel Macs: wheel + `ui.command`) |
| `smartload_ui-X.Y.Z-py3-none-any.whl`, `smartload_ui-X.Y.Z.tar.gz` | control window as Python package |
| `SHA256SUMS.txt` | checksums |

The Linux and Windows zips store symlinks as files (not every unzip tool
restores symlinks); the macOS zip keeps them (`zip -y`), the app bundle
needs them. Check after a release build: unzip the Linux zip with a
plain tool, start the window from X-Plane.

The apps are not signed or notarised (Windows SmartScreen and macOS
Gatekeeper warn on the first start). PyInstaller is pinned in
`release.yml`; the Linux app needs a glibc at least as new as the runner's
(Ubuntu 24.04) and the usual desktop libraries Qt uses (`libEGL`, `libGL`,
`libxkbcommon`, `libfontconfig`, `libdbus`), present on normal desktops.
