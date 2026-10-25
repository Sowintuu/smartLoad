# smartLoad

Realistic real-time loading and unloading (passengers, bags, cargo, fuel) for
X-Plane 12, with SimBrief import and automatic chocks / ground power handling.
Priority aircraft: ToLiss A319 and A340-600; other aircraft via a generic
adapter and JSON profiles.

Status: **milestone M3** – real-time loading of passengers, bags, cargo and
fuel for any aircraft (generic adapter), SimBrief import, weight limits,
airline-style loadsheet, chocks/GPU and automatic deboarding, X-Plane
commands and datarefs, Simple and Standard view. Not yet tested inside
X-Plane. See [docs/SPEC.md](docs/SPEC.md) for the full
specification and the milestones.

## Repository layout

| Path | Content |
|---|---|
| `docs/` | Specification |
| `plugin/` | X-Plane plugin (C11, CMake) |
| `ui/` | Control window (Python, PySide6) – see [ui/README.md](ui/README.md) |
| `profiles/` | Aircraft profiles (JSON) |
| `scripts/` | Install helper |

## Quick start (Linux)

```sh
scripts/install_linux.sh "/path/to/X-Plane 12"   # build, test, install
cd ui && python3 -m venv .venv && . .venv/bin/activate && pip install -e .
smartload-ui                                      # start X-Plane first
```

Before the first flight read [docs/TESTPLAN.md](docs/TESTPLAN.md) – in
particular: do not load a ToLiss with smartLoad until the ToLiss adapter
(M4) exists.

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
| `engines 0\|1`, `brake 0\|1`, `beacon 0\|1`, `ground 0\|1` | single inputs |
| `pause 0\|1` | simulator pause |
| `fuel <kg>` | fuel of every tank (fuel burn) |
| `extpwr 0\|1` | EXT PWR switch in the cockpit (generic aircraft: `gpu_on`) |
| `cmd <name>` | run an X-Plane command, e.g. `cmd chocks_toggle`, `cmd start` |
| `status`, `help` | show values / commands |

`ui/tools/fake_plugin.py` is a pure-Python stand-in for the handshake only.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). Bundled: cJSON (MIT),
see `plugin/third_party/cjson/LICENSE`.
