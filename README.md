# smartLoad

Realistic real-time loading and unloading (passengers, bags, cargo, fuel) for
X-Plane 12, with SimBrief import and automatic chocks / ground power handling.
Priority aircraft: ToLiss A319 and A340-600; other aircraft via a generic
adapter and JSON profiles.

Status: **milestones M0–M5b done** and tested in X-Plane 12.4 (Linux) with
the Laminar A330 and the ToLiss A319 / A340-600: real-time loading of
passengers, bags, cargo and fuel, SimBrief import, weight limits and CG,
airline-style loadsheet, doors, chocks/GPU (X-Plane 12 ground services or
ToLiss), automatic deboarding, detection of changes made with other tools,
aircraft profiles, Simple / Standard / Expert view. Windows and macOS
builds come from the CI (M6, not yet tested in X-Plane).

- **Users:** [docs/USER_GUIDE.md](docs/USER_GUIDE.md)
- **Specification and milestones:** [docs/SPEC.md](docs/SPEC.md)
- **Test results in the sim:** [docs/TESTPLAN.md](docs/TESTPLAN.md)

## Repository layout

| Path | Content |
|---|---|
| `docs/` | Specification, user guide, test plan and results, ToLiss dataref dumps |
| `plugin/` | X-Plane plugin (C11, CMake) |
| `ui/` | Control window (Python, PySide6) – see [ui/README.md](ui/README.md) |
| `profiles/` | Aircraft profiles (JSON) |
| `scripts/` | Install helper; `scripts/sim/` helpers for testing with a running X-Plane (Web API) |
| `.github/workflows/` | CI (Linux build + tests, Windows and macOS builds) and release |

## Download

Releases are on the GitHub **Releases** page: one zip per system (Linux,
Windows, macOS) with the plugin and the control window – unpack it into
`X-Plane 12/Resources/plugins/` and start the window from X-Plane
(Plugins → smartLoad → Start control window). The control window is also
available as Python wheel. Once installed, the
[SkunkCrafts Updater](https://updater.skunkcrafts.com/) keeps smartLoad up
to date (channels **Release** and **Beta**). Betas (`X.Y.ZbN`) are test
versions. How a release is made: [docs/RELEASING.md](docs/RELEASING.md).

## Quick start from source (Linux)

```sh
scripts/install_linux.sh "/path/to/X-Plane 12"   # build, test, install
cd ui && python3 -m venv .venv && . .venv/bin/activate && pip install -e .
smartload-ui                                      # start X-Plane first
```

Then read the [user guide](docs/USER_GUIDE.md).

## Building the plugin (Linux)

Requirements: CMake ≥ 3.20, GCC or Clang, internet access for the first
configure (downloads the X-Plane SDK 4.1.1).

```sh
cmake -S plugin -B plugin/build
cmake --build plugin/build
ctest --test-dir plugin/build --output-on-failure
cmake --install plugin/build --prefix "<X-Plane 12>/Resources/plugins"
```

The plugin ends up in `<X-Plane 12>/Resources/plugins/smartLoad/lin_x64/`.

Options:

- `-DXPSDK_DIR=/path/to/SDK` – use an already downloaded X-Plane SDK
  (the folder that contains `CHeaders/`).
- `-DSMARTLOAD_BUILD_PLUGIN=OFF` – build only the core, the tests and the
  dev host (no SDK needed).

On first start the plugin creates `smartLoad.json` (settings) and writes
`smartLoad.log` in its folder. Messages also appear in X-Plane's `Log.txt`
with the prefix `smartLoad:`.

## Development without X-Plane

`plugin/build/smartload_devhost` runs the plugin core with a simulated
A319-like aircraft parked at a gate and listens on the normal port (52525).
Start it, then start the UI. Type commands into the dev host terminal to
change the simulated aircraft:

| Command | Effect |
|---|---|
| `depart` | engines running, beacon on, parking brake released |
| `arrive` | on ground, stopped, parking brake set, engines and beacon off |
| `gs <kt>` | ground speed (loading pauses while moving) |
| `engines 0\|1`, `brake 0\|1`, `beacon 0\|1`, `ground 0\|1`, `belts 0\|1` | single inputs (`belts` = seat belt signs) |
| `pause 0\|1` | simulator pause |
| `fuel <kg>` | fuel of every tank (fuel burn) |
| `extpwr 0\|1` | EXT PWR switch in the cockpit (generic aircraft: `gpu_on`) |
| `brakepress 0\|1` | brake accumulator empty / full |
| `reload` | set the aircraft up again (e.g. after adding a profile) |
| `cmd <name>` | run an X-Plane command, e.g. `cmd chocks_toggle`, `cmd start` |
| `status`, `help` | show values / commands |

Option `--dir FOLDER` gives the dev host a plugin folder (settings,
`profiles/`, `exports/`), e.g. to try a profile.

`ui/tools/fake_plugin.py` is a pure-Python stand-in for the handshake only.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). Bundled: cJSON (MIT),
see `plugin/third_party/cjson/LICENSE`.
