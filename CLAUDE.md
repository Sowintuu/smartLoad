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
- First sim session done (2026-10-25, results in `docs/TESTPLAN.md`):
  generic adapter verified with the Laminar A330 (loading, X-Plane 12
  native chocks/GPU, arrival/departure rules); ToLiss A319/A346 interface
  verified (SPEC 9.2, dumps in `docs/toliss/`).
- M4 done (ToLiss adapter, profiles, dataref probe, profile export), verified
  in the sim. M5 (doors, distribution modes, external changes, payload
  stations, CG, Expert view) and M5b (Expert extras) done and verified
  in the sim (A319, A346, A330). M6: CI workflow (Linux, Windows MSVC,
  macOS) and Windows port written but not yet run on GitHub; packaging
  and release open. User guide: `docs/USER_GUIDE.md`.
- UI: tabs (Load, Weights, Cabin & doors) + Options window (O-9 done).
  Open for v1.1: always on top under Wayland (O-10). Not yet tested in the sim:
  UI window against X-Plane (part 2), SimBrief, pause, engine start.
- Start from X-Plane (O-6) and one zip per OS done 2026-11-24 for 0.1.0
  (SPEC 5.1, 12.6): menu item/command `smartLoad/start_ui`, option
  `ui.auto_start`, `ui.command` (file only, never over the protocol),
  single-instance UI, `bye` + UI option `close_with_sim`; verified on
  Linux with the PyInstaller build and a Steam-like environment, sim
  check open (TESTPLAN 2.5–2.15).
- Small items O-11 (seat belt warning while fuelling), O-12 (chocks +
  parking brake release when loaded), O-13 (labels), O-14 (options offline,
  read-only), O-16 (status dots) done 2026-10-27 with unit/e2e tests; the
  new datarefs need a sim check (TESTPLAN part 7).
- M6 packaging/release done 2026-10-27. M9 (2026-11-28, SPEC 5.6, 16.3,
  `docs/RELEASING.md`): releases from branches – push to `stage` = beta
  `X.Y.ZbN` → pre-release + SkunkCrafts Updater channel Beta; push to
  `main` = release `X.Y.Z` → release + channels Release and Beta; depot on
  GitHub Pages built by `scripts/release/depot.py`; `prune_ui.py` shrinks
  the window; own profiles in `profiles/user/`. First release 0.2.0. Then
  O-20 (check with the real updater), O-17.
- M8 Better Pushback (SPEC 8.8, 2026-11-24, merged to `main` 2026-11-27): module
  `pushback`, only BP's commands/datarefs; smartLoad never moves the
  parking brake for the pushback (released only on the chocks at flight
  start / after loading). Unit/e2e tests; sim check open (TESTPLAN part 9).
  2026-11-28: late plan – truck called automatically with
  `connect_first`, route drawn once connected (status `waiting_route`,
  **Request**/**Plan**/**Cancel pushback**, option `pushback_planner`);
  sim check open (TESTPLAN 9.16–9.20).
- M7 jetways (SPEC 8.7, 2026-11-22, merged to `main` 2026-11-27): X-Plane 12
  jetways (`sim/ground_ops/jetway`, toggle, no status) and openSAM
  (commands + `opensam/jetway/status`); original Stairport SAM has no
  interface. Unit/e2e tests done, sim check open (O-18, TESTPLAN part 8).

## Working with the simulator

- X-Plane 12: `~/.local/share/Steam/steamapps/common/X-Plane 12`.
- Helpers in `scripts/sim/`: `xprestart.sh [ACF]` (quit, wait for port
  8086, start via Steam, load a flight at EDDH 06), `xp.py` (datarefs,
  commands, `flight`), `sl.py` (send plugin requests, print state lines).
- X-Plane Web API on `localhost:8086/api/v3`: read/write datarefs, run
  commands, `POST /flight` starts a flight (e.g. A330 at EDDH ramp "06",
  engines off). The plugin protocol is on port 52525 (only answers while a
  flight runs, not in the main menu).
- A new plugin build needs an X-Plane restart (`sim/operation/quit`, then
  start again); `install_linux.sh` unlinks the old `.xpl` first. Before
  starting, wait until no socket on port 8086 is left (`ss -tan`, TIME_WAIT
  ~60 s), otherwise X-Plane runs without Web API and shows an alert.

## Layout

| Path | Content |
|---|---|
| `plugin/src/` | C11 plugin. `main.c` + `sim_io_xplm.c` are the only XPLM files; everything else is pure logic, testable without X-Plane |
| `plugin/tests/` | C unit tests (own mini framework, `CHECK`), run via `ctest` |
| `plugin/tools/devhost.c` | Runs the plugin core with a mock simulator; stdin commands (`depart`, `arrive`, `gs 5`, `extpwr 0`, `cmd start`, `help`) |
| `plugin/third_party/cjson/` | vendored cJSON 1.7.18 (MIT) |
| `ui/smartload_ui/` | PySide6 app: `connection.py` (protocol client), `views/load.py` (Load tab), `views/details.py` (Weights tab), `views/expert.py` (Cabin & doors tab + Expert box), `views/options.py` (Options window), `single_instance.py`, `simbrief.py`, `loadsheet_text.py` |
| `ui/tests/` | pytest; end-to-end tests start `plugin/build/smartload_devhost` |
| `scripts/install_linux.sh` | build, test and install into X-Plane |
| `scripts/release/` | version check, release notes, update depot (`depot.py`), window pruning (`prune_ui.py`), tests in `tests/` |

Core modules (plugin/src): `app` (server, protocol dispatch, aircraft
setup), `turn` (state machine), `engine` (loading simulation), `ground`
(chocks/GPU/jetway rules, auto-deboard), `jetway` (jetway providers), `pushback` (Better Pushback),
`load` (layout, load, loadsheet, weights,
limits), `adapter_generic`, `adapter_toliss`, `profile` (aircraft
profiles, `profiles/*.json`), `doors` (door control), `probe`, `config` (`smartLoad.json`), `net`, `log`,
`rng`, `sim_io` (+ `_mock`, `_xplm`).
`ui_launch` starts the control window (no XPLM; called from `main.c`).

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
- Branches (decision 2026-11-28): work on feature branches; merge a working
  version with a new feature or fix into `stage` (allowed without asking)
  – **raise the version first** (beta `X.Y.ZbN`, CHANGELOG section), every
  push to `stage` publishes a pre-release. `main` only by pull request
  from `stage` for a new release `X.Y.Z` (the user merges). Procedure:
  `docs/RELEASING.md`.
- Commits: author address `19816667+Sowintuu@users.noreply.github.com`
  for the user (the private address was removed from the history).
