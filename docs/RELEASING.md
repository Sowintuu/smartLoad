# Releasing smartLoad

Releases are made by the **Release** workflow
(`.github/workflows/release.yml`) on every push to one of two branches:

| Branch | Version | Result | Update channel |
|---|---|---|---|
| `stage` | beta `X.Y.ZbN`, e.g. `0.3.0b1` | **pre-release** `vX.Y.ZbN` | Beta |
| `main` | release `X.Y.Z`, e.g. `0.3.0` | **release** `vX.Y.Z` (latest) | Release and Beta |

- Work happens on feature branches. A working version with a new feature
  or a fix is merged into `stage` → beta for testing.
- `main` only gets **pull requests** from `stage`, for a new release.
  After the merge, merge `main` back into `stage` (same commit, nothing is
  released again).
- Releases are published at once, there is no draft step: test on
  `stage` first.
- Versions follow semantic versioning: fixes raise Z, new features Y. A
  beta leads to the next release: after 0.2.0 come `0.3.0b1`, `0.3.0b2`, …,
  then `0.3.0` (or `0.2.1b1` … `0.2.1` for a fix only).

## The version

It lives in two places, kept equal by `scripts/release/check_version.py`
(run in every CI build):

- `VERSION` – plugin (read by `plugin/CMakeLists.txt`) and workflows
- `ui/smartload_ui/__init__.py` (`__version__`) – control window and wheel

**Every push to `stage` or `main` needs a new version** – the workflow
fails if the version is already released from another commit ("raise
VERSION"). Exceptions: a commit that is already released (e.g. `main`
merged back into `stage`) is skipped, and a commit whose first line
contains `[no release]` only runs the CI (e.g. a typo in the docs). On `stage` the
version must be a beta, on `main` a release.

## Steps

### A beta (stage)

1. On your branch: raise `VERSION` and `__version__` (e.g. `0.3.0b1`).
2. In `CHANGELOG.md`, write the changes under `## [0.3.0b1] – <date>`
   (release text and the updater's changelog are taken from it; the
   workflow fails if the section is missing).
3. Merge into `stage` and push. The workflow runs the full CI, builds
   everything, publishes the pre-release and updates the Beta depot.

### A release (main)

1. On `stage` (or a branch for the pull request): set `VERSION` and
   `__version__` to the release (e.g. `0.3.0`) and write
   `## [0.3.0] – <date>` in `CHANGELOG.md` (the changes since the last
   release; the beta sections may stay).
2. Open a pull request `stage` → `main` (CI runs on it), merge it.
3. The workflow publishes release `v0.3.0` and updates the Release and
   Beta depots.
4. Merge `main` back into `stage`.

### By hand

GitHub → Actions → **Release** → **Run workflow**:

- default: builds everything and keeps the files as artifact
  `release-preview-<version>` (no release, no depot) – a dry run;
- **rebuild_depot**: only republishes the update depot from the existing
  releases (e.g. after deleting a broken release).

If a release is broken: publish a fixed version. Deleting a release (and
its tag) and running **rebuild_depot** puts the depots back to the
previous one.

## Release files

| File | Content |
|---|---|
| `smartLoad-V-linux-x64.zip` | `smartLoad/` with `lin_x64/`, `ui/` (control window, PyInstaller folder build), `profiles/`, `skunkcrafts_updater.cfg`, README, user guide, changelog, license |
| `smartLoad-V-windows-x64.zip` | same with `win_x64/` and `ui/smartLoad-UI.exe` |
| `smartLoad-V-macos.zip` | same with `mac_x64/` (universal) and `ui/smartLoad-UI.app` (Apple silicon only; Intel Macs: wheel + `ui.command`) |
| `smartload_ui-V-py3-none-any.whl`, `smartload_ui-V.tar.gz` | control window as Python package |
| `SHA256SUMS.txt` | checksums |

The Linux and Windows zips store symlinks as files (not every unzip tool
restores symlinks); the macOS zip keeps them (`zip -y`), the app bundle
needs them. `scripts/release/prune_ui.py` removes unused Qt parts and the
Linux library symlinks first (SPEC 5.6).

The apps are not signed or notarised (Windows SmartScreen and macOS
Gatekeeper warn on the first start). PyInstaller is pinned in
`release.yml`; the Linux app needs a glibc at least as new as the runner's
(Ubuntu 24.04) and the usual desktop libraries Qt uses (`libEGL`, `libGL`,
`libxkbcommon`, `libfontconfig`, `libdbus`), present on normal desktops.

## Update depot (SkunkCrafts Updater)

After each release the workflow rebuilds the depot on GitHub Pages
(`https://sowintuu.github.io/smartLoad/updater/<os>/<main|beta>`,
SPEC 5.6): `main` from the latest release, `beta` from the latest
release or pre-release. Check after a release:

- `…/updater/linux/main/skunkcrafts_updater.cfg` shows the new version
  (plain text, not a web page);
- the SkunkCrafts Updater shows smartLoad as "new version" and updates.

One-time setup on GitHub (done once):

- the repository is public;
- Settings → Pages → Source: **GitHub Actions**;
- Settings → Environments → `github-pages` → Deployment branches: allow
  `main` **and** `stage`.

GitHub Pages sites may be up to 1 GB; the workflow warns above 800 MB and
fails above 950 MB (both channels of all OS, about 450 MB per channel
today if the Windows app is as large as the Linux one).
