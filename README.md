# smartLoad

Realistic real-time loading and unloading (passengers, bags, cargo, fuel) for
X-Plane 12, with SimBrief import and automatic chocks / ground power handling.
Priority aircraft: ToLiss A319 and A340-600; other aircraft via a generic
adapter and JSON profiles.

Status: **milestone M0** (skeleton: plugin loads, TCP connection, control
window). See [docs/SPEC.md](docs/SPEC.md) for the full specification.

## Repository layout

| Path | Content |
|---|---|
| `docs/` | Specification |
| `plugin/` | X-Plane plugin (C11, CMake) |
| `ui/` | Control window (Python, PySide6) – see [ui/README.md](ui/README.md) |
| `profiles/` | Aircraft profiles (JSON) |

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
aircraft and listens on the normal port (52525). Start it and connect the
UI to it. `ui/tools/fake_plugin.py` is a pure-Python stand-in.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). Bundled: cJSON (MIT),
see `plugin/third_party/cjson/LICENSE`.
