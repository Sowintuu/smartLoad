# smartLoad – notes for Claude Code

X-Plane 12 tool for realistic real-time loading (passengers, bags, cargo,
fuel), SimBrief import, chocks/GPU handling. Native C plugin + Python/PySide6
control window, talking over TCP (JSON lines). The full specification is
`docs/SPEC.md` – read the relevant section before changing behaviour, and
keep the spec up to date with every change (it documents decisions, defaults,
protocol, milestones and open points).

## Status

- Milestones M0–M3 done (see SPEC section 17): generic adapter, loading
  engine, turnaround state machine, SimBrief, limits, loadsheet, ground
  services, X-Plane commands/datarefs, Simple + Standard view.
- **Nothing has run inside X-Plane yet.** All X-Plane and ToLiss dataref
  names are unverified (SPEC 8.1, 9.2, 9.3, open points O-1…O-8).
  `docs/TESTPLAN.md` is the checklist for the first sessions with the sim.
- Next: test session (TESTPLAN parts 1–5 with a Laminar aircraft, part 6
  read-only on the ToLiss), then M4 (ToLiss adapter + A319/A346 profiles,
  dataref probe, profile export), M5, M6 (Windows/macOS, CI, release).

## Layout

| Path | Content |
|---|---|
| `plugin/src/` | C11 plugin. `main.c` + `sim_io_xplm.c` are the only XPLM files; everything else is pure logic, testable without X-Plane |
| `plugin/tests/` | C unit tests (own mini framework, `CHECK`), run via `ctest` |
| `plugin/tools/devhost.c` | Runs the plugin core with a mock simulator; stdin commands (`depart`, `arrive`, `gs 5`, `extpwr 0`, `cmd start`, `help`) |
| `plugin/third_party/cjson/` | vendored cJSON 1.7.18 (MIT) |
| `ui/smartload_ui/` | PySide6 app: `connection.py` (protocol client), `views/load.py`, `views/details.py`, `views/options.py`, `simbrief.py`, `loadsheet_text.py` |
| `ui/tests/` | pytest; end-to-end tests start `plugin/build/smartload_devhost` |
| `scripts/install_linux.sh` | build, test and install into X-Plane |

Core modules (plugin/src): `app` (server, protocol dispatch, aircraft
setup), `turn` (state machine), `engine` (loading simulation), `ground`
(chocks/GPU/auto-deboard), `load` (layout, load, loadsheet, weights,
limits), `adapter_generic`, `config` (`smartLoad.json`), `net`, `log`,
`rng`, `sim_io` (+ `_mock`, `_xplm`).

## Commands

```sh
# Plugin: configure (downloads X-Plane SDK 4.1.1 once), build, test
cmake -S plugin -B plugin/build
cmake --build plugin/build
ctest --test-dir plugin/build --output-on-failure

# Install into X-Plane
scripts/install_linux.sh "/path/to/X-Plane 12"

# UI
cd ui && python3 -m venv .venv && . .venv/bin/activate && pip install -e ".[dev]"
python -m flake8 smartload_ui tests tools
python -m pytest            # needs plugin/build/smartload_devhost for e2e tests
smartload-ui                # or: python -m smartload_ui
```

Sanitizer build (recommended before committing C changes):
`cmake -S plugin -B /tmp/sl-asan -DSMARTLOAD_BUILD_PLUGIN=OFF
-DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_FLAGS="-fsanitize=address,undefined"`.

## Conventions

- C: C11, `-Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes`, no
  warnings allowed. 4-space indent, braces on all blocks, `sl_` prefix,
  one module per file pair, comments explain *why*. Only `XPlugin*` symbols
  are exported (hidden visibility).
- Python: PEP 8 (flake8 clean), Python ≥ 3.10, no extra runtime
  dependencies besides PySide6.
- All masses in kg inside the plugin and protocol; the UI converts to lbs.
- Protocol changes: update `plugin/src/app.c`, the UI and SPEC section 11
  together; keep fields backwards compatible (clients ignore unknown fields).
- Tests for every behaviour change (C unit tests and/or UI e2e tests).
- Texts in the software are English.

## Working with the user

- The user asks in English or German; answer in the language of the question,
  but use the English names of buttons and commands.
- Clarify details (design choices, defaults) before writing code; ask when
  something is needed (e.g. network access, files from the sim).
- Commit and push to `main` (the user allowed working on `main`).
