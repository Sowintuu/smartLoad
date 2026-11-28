# smartLoad – Specification

| Item | Value |
|---|---|
| Document version | 0.5 (draft) |
| Status | For review |
| Target simulator | X-Plane 12 (XPLM SDK 4.x) |
| First platform | Linux x86_64; Windows and macOS later |
| License | GPL-3.0-or-later (planned) |

---

## 1. Purpose and scope

smartLoad loads and unloads an X-Plane 12 aircraft **in real time**, the way it
happens at a real airport:

- passengers board and deboard,
- fuel is pumped into the tanks (and defuelled if required),
- bags and cargo are loaded into and unloaded from the holds.

The user enters a loadsheet (passengers, cargo, fuel) by hand or imports it
from **SimBrief**. smartLoad then changes the aircraft weights step by step
over a realistic period of time.

In addition, smartLoad handles **chocks**, **ground power (GPU)** and the
**jetway** (X-Plane 12 jetways, openSAM) automatically on arrival and
departure, where the aircraft and the scenery support it.

Priority aircraft are the **ToLiss A319** and **ToLiss A340-600**. All other
ToLiss aircraft should work through the same adapter. Every other aircraft is
supported through a generic adapter that uses the standard X-Plane datarefs,
and through optional aircraft profiles.

### 1.1 In scope (v1)

- Native X-Plane plugin written in C.
- Separate control window (Python + PySide6) that talks to the plugin over a
  local TCP connection.
- Real-time loading engine for passengers, bags, cargo and fuel.
- Selectable time factor (1×, 2×, 5×, 10×, instant).
- Three interface detail levels (Simple / Standard / Expert).
- SimBrief import by Pilot ID (username as an alternative).
- Automatic arrival / departure handling (chocks, GPU, jetway,
  deboarding).
- ToLiss adapter and generic adapter, plus JSON aircraft profiles.
- Units: kg (default) or lbs, switchable in the UI.

### 1.2 Out of scope (v1)

- 3D visuals (passengers, fuel truck, loaders).
- Sounds and cabin announcements.
- Integration with the original Stairport SAM plugin (no documented
  command or dataref for docking, 8.7) or AutoGate. X-Plane 12's own
  ground services (chocks, GPU, jetways), openSAM and Better Pushback are
  used (8.6, 8.7, 8.8).
- Payment/economy simulation, passenger satisfaction etc.

These are kept in mind so that the architecture does not block them later
(see section 14).

---

## 2. Terminology

| Term | Meaning |
|---|---|
| Plugin | The native C plugin (`smartLoad.xpl`) running inside X-Plane. |
| Client / UI | The Python/PySide6 control window. |
| Loadsheet | The target load: passengers, bags, cargo, fuel, standard weights. |
| Operation | One loading process: boarding, deboarding, fuelling, defuelling, cargo loading, cargo unloading. |
| Adapter | Plugin module that knows how to read and write the weights of a specific aircraft family (ToLiss, generic). |
| Profile | JSON file describing an aircraft (doors, cabin zones, holds, tanks, ground-service datarefs, rates). |
| Turnaround | The time on the ground between arrival and the next departure. |
| OEW / DOW | Operating empty weight / dry operating weight. |
| ZFW, TOW, LW | Zero-fuel, take-off and landing weight. |
| ULD | Unit load device (container/pallet), e.g. LD3. |

---

## 3. Use cases

### UC-1 Prepare and load a flight (main use case)
1. The user is parked at the gate, the aircraft is loaded in X-Plane.
2. The user opens the control window. It connects to the plugin automatically
   and shows the detected aircraft and adapter.
3. The user enters a SimBrief Pilot ID and presses **Fetch**, or types in the
   values by hand. The SimBrief values only pre-fill the form; every field
   stays editable.
4. The user presses **Start**. Depending on the settings, fuelling and cargo
   loading start first and boarding follows, or everything runs in parallel.
5. The UI shows progress (pax on board, kg in each hold, fuel per tank,
   estimated time remaining). The loading continues even if the UI is closed.
6. When everything is complete, the plugin reports **Loading complete** and
   the UI shows a final loadsheet (ZFW, TOW, CG where available).

### UC-2 Departure
1. Loading is complete (or the user pressed **Ready for departure**).
2. The user switches EXT PWR off in the overhead → the GPU is disconnected.
3. The user sets the parking brake → the chocks are removed (rules in
   section 8.3).
4. Alternatively the user switches the beacon on, or presses
   **Remove chocks** / **Disconnect GPU** in the UI → chocks and GPU are
   removed.

### UC-3 Arrival
1. The aircraft stops at the gate: on ground, ground speed ≈ 0, parking brake
   set, all engines off, beacon off.
2. After a short debounce time, the chocks are placed and the GPU is
   connected.
3. If automatic deboarding is enabled, deboarding and unloading start after a
   configurable delay (default 60 s). Otherwise the user presses **Deboard**.

### UC-4 Turnaround
After deboarding, the user can prepare the next flight right away (UC-1). Fuel
remaining from the previous flight is taken into account: fuelling only adds
the difference, or defuels if the remaining fuel is above the target.

### UC-5 Instant load
The user selects time factor **instant** (or the "Load now" button). All
targets are applied at once, as in a classic weight & balance dialog.

### UC-6 Change during loading
The user changes the loadsheet while an operation is running (e.g. two
passengers fewer, more fuel). The plugin adapts the running operations to the
new targets. If needed, passengers leave the aircraft again or fuel is
defuelled.

---

## 4. Architecture

```
┌───────────────────────── X-Plane 12 ─────────────────────────┐
│  smartLoad.xpl (C)                                            │
│  ┌──────────┐  ┌──────────────┐  ┌─────────────────────────┐ │
│  │ net      │◄►│ core         │◄►│ adapters                │ │
│  │ (TCP,    │  │ state machine│  │  - toliss               │ │
│  │  NDJSON) │  │ load engine  │  │  - generic (XP datarefs)│ │
│  └──────────┘  │ ground svc   │  └───────────┬─────────────┘ │
│                └──────┬───────┘              │               │
│                       │              ┌───────▼───────┐       │
│                  profiles, config    │ sim_io (XPLM) │       │
│                                      └───────────────┘       │
└───────────────────────────────▲──────────────────────────────┘
                                │ TCP 127.0.0.1:52525, JSON lines
┌───────────────────────────────┴──────────────────────────────┐
│  smartLoad UI (Python 3.10+, PySide6)                         │
│  connection · SimBrief client · views (Simple/Std/Expert)     │
└──────────────────────────────────────────────────────────────┘
                                │ HTTPS
                          SimBrief API
```

### 4.1 Design principles

- **The plugin is authoritative.** All loading logic, timing and state live in
  the plugin. The UI only sends commands and displays state. Loading therefore
  continues when the UI is closed or crashes, and several UIs can be connected
  at once.
- **The UI does all internet access.** SimBrief is fetched in Python, so the
  plugin needs no HTTP/TLS library. The UI sends the resulting loadsheet to the
  plugin.
- **The simulator is the first source of truth.** Everything that can be read
  from X-Plane (tank count and capacities, empty and maximum weights, aircraft
  identity, payload stations, engine state, …) is read from the sim. Profiles
  only add what the sim cannot provide, or override values.
- **Testable core.** The loading engine and the state machine are plain C
  without XPLM calls. All sim access goes through the `sim_io` interface, so
  the core can be unit-tested on any machine with a mock implementation.
- **Fail safe.** If a dataref is missing or behaves unexpectedly, smartLoad
  logs it, disables the affected feature and keeps the rest working. It never
  crashes X-Plane.

### 4.2 Technology

| Part | Choice |
|---|---|
| Plugin language | C11 |
| Build | CMake ≥ 3.20, GCC/Clang on Linux; MSVC/MinGW and Clang on Windows/macOS later |
| X-Plane SDK | XPLM 4.x (XPLM400 / XPLM410 APIs), vendored in `plugin/third_party/XPSDK` |
| JSON (C) | cJSON (MIT), vendored |
| Networking (C) | BSD sockets, non-blocking, polled from the flight loop; thin wrapper for Winsock later |
| UI language | Python ≥ 3.10, PEP 8 |
| UI toolkit | PySide6 (Qt 6) |
| HTTP (UI) | `urllib.request` from the standard library (no extra dependency) or `httpx`; decided at implementation |
| Settings (UI) | JSON in the per-user config directory (`~/.config/smartLoad/` on Linux) |
| Packaging (UI) | `pyproject.toml`, installable via `pip`; standalone builds (PyInstaller) later |
| Tests | C: small unit test runner (no framework dependency) + CTest; Python: pytest |

---

## 5. Plugin

### 5.1 Installation layout

```
X-Plane 12/Resources/plugins/smartLoad/
├── lin_x64/smartLoad.xpl        (Linux zip)
├── win_x64/smartLoad.xpl        (Windows zip)
├── mac_x64/smartLoad.xpl        (macOS zip, universal binary)
├── ui/                          (control window for this OS, 12.6)
│   ├── smartLoad-UI + _internal/      (Linux)
│   ├── smartLoad-UI.exe + _internal/  (Windows)
│   └── smartLoad-UI.app               (macOS, Apple silicon)
├── profiles/                    (shipped aircraft profiles, *.json)
│   └── user/                    (the user's own profiles, 10.1; never updated)
├── exports/                     (profile exports, 9.4)
├── README.md, USER_GUIDE.md, CHANGELOG.md, LICENSE
├── skunkcrafts_updater.cfg      (SkunkCrafts Updater configuration, 5.6)
├── skunkcrafts/                 (the updater's own files, once it ran)
├── smartLoad.json               (plugin configuration, created on first start)
├── smartLoad.log                (own log file, overwritten on each start)
└── smartLoad-UI.log             (output of the control window started by
                                  the plugin; Linux/macOS)
```

Decision 2026-11-24 (user): **one zip per OS** with plugin and control
window, unpacked as a whole into `Resources/plugins/`; the control window
sits in `ui/` (not in `<os>_x64/`, where its libraries could be mixed up
with the plugin's). X-Plane only loads `*.xpl` files, so `ui/` is ignored.
The wheel stays for Intel Macs, other Python setups and a window on
another computer. Updating by zip: delete the old `smartLoad` folder first and
keep `smartLoad.json` and `profiles/user/` (stale files of an older window version otherwise
remain in `ui/_internal`); the SkunkCrafts Updater deletes them itself
(5.6).

Profiles can also be placed in the aircraft folder as
`<aircraft folder>/smartLoad.json` or in `profiles/user/`. These have
priority over shipped profiles (10.1).

### 5.2 Modules

| Module | Responsibility |
|---|---|
| `main.c` | `XPluginStart/Stop/Enable/Disable/ReceiveMessage`, flight-loop registration, menu, commands. |
| `sim_io` | Interface (struct of function pointers) for all sim access: find/read/write datarefs, run commands, sim time, pause state. XPLM implementation (`sim_io_xplm`) + mock implementation (`sim_io_mock`) for tests and the dev host. |
| `app` | Owns server, adapter and turnaround; sets up the aircraft and a fresh turnaround on `XPLM_MSG_PLANE_LOADED` and `XPLM_MSG_AIRPORT_LOADED` (every new flight, also with the same aircraft), 3 s after the sim runs again, because X-Plane places the aircraft and applies the flight's payload and fuel only after these messages; protocol dispatch (JSON ↔ internal structs). |
| `adapter` | Adapter interface; `adapter_generic` (standard X-Plane datarefs), later `adapter_toliss`. |
| `profile` | (M4) Loads, validates and merges JSON profiles; fills gaps with sim values and defaults. |
| `load` | Layout (zones, holds, tanks), load state, loadsheet, distribution of a loadsheet. |
| `engine` | Time-based simulation of all operations (section 7). |
| `turn` | Turnaround state machine incl. departure/arrival detection (sections 6, 8.2). |
| `phase` | Flight-phase inputs (on ground, ground speed, engines, brake, beacon). |
| `ground` | (M3) Chocks, GPU and jetway rules (section 8). |
| `jetway` | (M7) Jetway providers: X-Plane 12 toggle or openSAM commands and status (8.7). |
| `pushback` | (M8) Better Pushback: detection, status, truck call, disconnect (8.8). |
| `net` | TCP server, framing, client management. |
| `config` | Plugin settings (port, LAN access, loading options). |
| `log` | Logging to `Log.txt` (prefix `smartLoad:`) and `smartLoad.log`, with levels. |
| `rng` | Small seeded PRNG (xorshift64*) for realistic variation. |

### 5.3 Flight loop

- One flight-loop callback, running at **10 Hz** (every 0.1 s).
- Every tick: poll network (non-blocking accept/read/write), read sim state,
  advance the engine by `dt × time_factor`, write changed weights through the
  adapter, run ground-service logic.
- Push a state message to connected clients at **2 Hz** (configurable), and
  immediately on events.
- **Sim time vs. pause:** the engine advances with sim time. When X-Plane is
  paused, loading pauses as well (option: continue during pause, default off).
- Each tick must do little work: no blocking calls, no file I/O except at
  load/save time.

### 5.4 Menu and commands

Menu **Plugins → smartLoad** (M3): one item per command below (the menu
shows key bindings), a separator, **Reset smartLoad (read aircraft and
profile again)** – resets the turnaround and sets the aircraft up as at a
flight start (empties it when parked); X-Plane itself is not reloaded –, **Run dataref
probe (smartLoad.log)** and **Export aircraft profile** (9.4, M4). The
first item is **Start control window** (command `smartLoad/start_ui`,
12.6), followed by a separator.

Commands report problems (e.g. "Start loading: No loadsheet set") as a
warning event (`COMMAND_FAILED`) in the UI and the log.

X-Plane commands (bindable to keys/joystick buttons):

| Command | Action |
|---|---|
| `smartLoad/start_ui` | Start the control window (12.6); not a turnaround command, so not in the protocol's `command` list |
| `smartLoad/start` | Start loading the current loadsheet |
| `smartLoad/pause_toggle` | Pause/resume all operations |
| `smartLoad/deboard` | Start deboarding/unloading |
| `smartLoad/instant` | Finish all running operations instantly |
| `smartLoad/chocks_toggle` | Place/remove chocks |
| `smartLoad/gpu_toggle` | Connect/disconnect GPU |
| `smartLoad/jetway_toggle` | Dock/undock the jetway (8.7) |
| `smartLoad/pushback_request` | Request the pushback again after a cancel or failure (8.8) |
| `smartLoad/pushback_plan` | Open the Better Pushback planner while the connected truck waits for the route (8.8) |
| `smartLoad/pushback_cancel` | No pushback for this flight / cancel the running pushback (8.8) |
| `smartLoad/ready_for_departure` | Enable the departure rules before loading is complete |

### 5.5 Plugin datarefs (published by smartLoad)

So that other plugins, scripts (FlyWithLua) or cockpit displays can use the
state, smartLoad publishes read-only datarefs:

| Dataref | Type | Meaning |
|---|---|---|
| `smartLoad/state` | int | Overall state: 0 IDLE, 1 PLANNED, 2 LOADING, 3 PAUSED, 4 LOADED, 5 DEPARTED, 6 ARRIVED, 7 UNLOADING |
| `smartLoad/pax_on_board` | int | Passengers on board |
| `smartLoad/pax_target` | int | Target passengers |
| `smartLoad/cargo_kg` | float | Bags + cargo on board |
| `smartLoad/fuel_target_kg` | float | Target block fuel |
| `smartLoad/progress` | float | Mean progress of the requested operations 0…1 (1 in LOADED) |
| `smartLoad/chocks` | int | 0/1 |
| `smartLoad/gpu` | int | 0/1 |
| `smartLoad/jetway` | int | 0/1 (1 = docked or docking) |

The datarefs are announced to DataRefEditor and DataRefTool when present.

### 5.6 Updates (SkunkCrafts Updater)

Decisions 2026-11-27/28 (user): updates through the
[SkunkCrafts Updater](https://updater.skunkcrafts.com/) (developer guide
`PUBLISHING.md` there), plugin **and** control window, with a beta
channel from the start; the user's data is never overwritten.

- **Depots** (static files on GitHub Pages,
  `https://sowintuu.github.io/smartLoad/updater/`, repository variable
  `DEPOT_BASE_URL` overrides it): one per OS (the OS zips differ, the
  updater cannot pick files per OS) and channel: `<os>/main` (channel
  **Release**, from the latest release) and `<os>/beta` (channel **Beta**,
  from the latest release or pre-release; after a release it holds the
  release too, so that testers get it). `os` = `linux`, `windows`,
  `macos`. Built by `scripts/release/depot.py` in the release workflow
  (16.3), the whole site each time.
- **Configuration** `skunkcrafts_updater.cfg`, in every OS zip and in both
  depots of that OS, always the same apart from `version`: `name`,
  `module` = the **main** depot (never the beta URL, the guide's
  "classic mistake": the client copies `module` from the depot), `version`,
  `locked|false`, `zone|custom`, `main_name|Release` and the public channel
  `channel.Beta|<beta depot>` (client 4.2: every user sees Release / Beta
  in the drop-down and stays on Release until choosing Beta). Versions are
  compared as text (equality only).
- **Lists:** whitelist `path|crc32` (zlib, unsigned decimal), sizeslist
  `path|bytes`, blacklist = files of the depot online so far (and its
  blacklist) that are gone (compared without case; a file only renamed in
  case is the same file on Windows/macOS), `changelog.txt` from
  `CHANGELOG.md` (newest first, entries `- <group>: <text>`; Release
  leaves out the betas). No lock needed: a Pages deployment switches over
  at once.
- **Never in a depot** (so never overwritten or deleted, the client only
  deletes blacklisted files): `smartLoad.json`, `*.log`, `exports/`,
  `profiles/user/`, `skunkcrafts/` (the client's own), dot files. Shipped
  profiles in `profiles/` are updated (fixes arrive); own profiles belong
  in `profiles/user/` or the aircraft folder (10.1). The options in
  `smartLoad.json` survive anyway: the plugin reads its defaults and only
  takes the values found in the file.
- **macOS:** the depot leaves out `ui/` (the app bundle needs symlinks, a
  depot cannot express them); the macOS window comes with the zip.
- **Linux symlinks:** PyInstaller puts symlinks to the Qt/ICU libraries
  into `ui/_internal/`; the zip and the depot would hold each as a second
  copy. `scripts/release/prune_ui.py` removes them (the libraries find
  each other through their RPATH; tested by starting the window) and the
  Qt parts the window does not use (Quick/QML, PDF, virtual keyboard,
  translations, Windows `opengl32sw.dll`): Linux depot 172 MB instead of
  297 MB, Linux zip 63 MB instead of 110 MB (measured 2026-11-28). The
  workflow fails above 950 MB for the whole site (Pages limit 1 GB) and
  warns above 800 MB.
- **While X-Plane runs** the client asks "Update anyway" (Windows: a
  plugin in use is renamed `.skuold`, removed later) or "When X-Plane
  closes". Close the control window before updating on Windows (its
  `.exe`/DLLs are in use). A lost execute bit of the window is set again
  by the plugin before starting it (12.6).


---

## 6. State machine

### 6.1 Overall turnaround state

```
            ┌────────────────────────────────────────────────┐
            ▼                                                │
 ┌──────┐ loadsheet ┌─────────┐ start ┌─────────┐ all done ┌──────────┐
 │ IDLE │──────────►│ PLANNED │──────►│ LOADING │─────────►│ LOADED   │
 └──────┘           └─────────┘       └─────────┘          └────┬─────┘
    ▲                                   │  ▲ pause/resume       │ engines
    │                                   ▼  │                    │ running or
    │                                 ┌────┴──┐                 │ moving
    │                                 │PAUSED │                 ▼
    │                                 └───────┘           ┌──────────┐
    │  deboard done                                       │ DEPARTED │
 ┌──┴─────────┐ auto/button ┌─────────┐   arrival rule    └────┬─────┘
 │ UNLOADING  │◄────────────│ ARRIVED │◄───────────────────────┘
 └────────────┘             └─────────┘
```

| State | Description |
|---|---|
| `IDLE` | No loadsheet, nothing running. Current load reflects whatever is in the aircraft. |
| `PLANNED` | A loadsheet is set but not started. |
| `LOADING` | At least one load operation is running. |
| `PAUSED` | Operations paused by the user. (A sim pause or a safety rule blocks operations without changing the state.) |
| `LOADED` | All targets reached. Final loadsheet available. Departure rules active. |
| `DEPARTED` | Aircraft has engines running and/or has moved. No loading allowed. |
| `ARRIVED` | Arrival rule satisfied (section 8.2). Chocks/GPU placed. |
| `UNLOADING` | Deboarding and cargo unloading running. Goes to `IDLE` when empty. |

Notes:
- The user can start loading from `IDLE` directly (loadsheet + start in one
  step), and can always abort, which returns to `PLANNED` with the current
  partial load kept in the aircraft.
- If X-Plane starts the session with the aircraft on the ground and engines
  off ("cold & dark" or "at gate"), the state is `IDLE`. If it starts in the
  air or with engines running, the state is `DEPARTED`.
- **Aircraft load:** when an aircraft is loaded on the ground with engines
  off, its payload is set to 0 (empty cabin and holds) and its fuel is kept
  (option `empty_payload_on_load`, default on). In the air or with engines
  running, the existing payload is kept and counted as freight, because pax
  and cargo cannot be told apart.
- A loadsheet set in `DEPARTED` or `UNLOADING` is stored and applied after
  the arrival or when unloading is complete (state `PLANNED` then).
- Fuel burn during flight is not touched by smartLoad; while no fuel
  operation is running, smartLoad takes the fuel per tank from the sim.

### 6.2 Operations

Each operation (passengers, cargo, fuel) has its own small state:
`idle → waiting → setup → running → done`. *waiting* = not its turn yet
(sequence, 7.1); *setup* = doors opening / loaders positioning / fuel truck
connecting. In addition, an operation can be **blocked** with a reason
("aircraft moving", "engines running", "waiting for door"); it continues
automatically when the reason is gone.

---

## 7. Loading engine

### 7.1 Sequencing

Default sequence (realistic airline practice):

1. **Fuelling** and **cargo/bag loading** start together.
2. **Boarding** starts after a configurable delay (default: when fuelling is
   done, or `boarding_start_offset` minutes after start).
3. Last bags arrive with the last passengers (bags of late passengers are
   loaded at the end).

Options:
- *Fuelling with passengers on board* allowed (default: on, as many airlines
  do it with fire brigade notification). If off, boarding waits for fuelling.
- *Everything in parallel* (fastest).
- *Manual*: each operation is started with its own button (Expert view).

Deboarding: passengers deboard and cargo/bags are unloaded in parallel.
Defuelling only happens if the user asks for it or if the new target is below
the current fuel (UC-4/UC-6).

### 7.2 Passengers

Model:
- The cabin is divided into **zones** (from the profile, e.g. A319: 3 zones;
  A346: business + economy zones). Without a profile: one zone covering the
  whole cabin.
- Passengers are distributed over the zones according to a distribution mode:
  *even* (by seats, default), *front first*, *rear first* (fill zones in
  order), *random* (by seats ± 25 % per zone, seeded per loadsheet) or
  *manual* per zone (Expert, `pax_zones`). Never above a zone's seats.
- Boarding uses one or more **doors** (7.9; default: the profile's default
  doors). Each door has a flow rate in pax/min. Defaults: boarding 12–18
  pax/min per door, deboarding 18–25 pax/min per door.
- Flow is not constant: the engine uses a seeded random process (bursts and
  gaps, Poisson-like arrivals) with a slow start (priority boarding), steady
  main flow and a tail of late passengers.
- If the aircraft provides a door-open dataref (profile), boarding through a
  door only runs while that door is open; otherwise the operation shows
  `blocked: waiting for door`.
- Each boarded passenger adds `pax_weight` to the zone's weight.

Expert options:
- No-shows (random 0–x % of booked pax do not show up; default off).
- Per-zone counts, per-door rates, boarding through 2 doors (stairs).
- Seed for reproducible behaviour.

### 7.3 Bags and cargo

- **Bags:** `bag_count` (SimBrief) or `bags_per_pax` × pax (default 1.0) ×
  `bag_weight`. Bags follow the passengers (changed 2026-10-26 after user
  feedback – cargo always ended together with boarding): per flight either
  all bags are checked in early (40 %) or 80–97 % are; the late bags
  reach the aircraft 1–4 min after the last passenger. So the holds close
  sometimes before, sometimes a few minutes after boarding.
- **Freight/cargo:** additional mass in kg.
- **Holds** (profile): e.g. A319 FWD, AFT, BULK; A346 FWD, AFT, BULK. Each
  hold has max weight, arm (optional), and loading type *bulk* or *ULD*.
- Distribution: cargo is split over holds according to profile ratios
  (default by max weight), respecting limits. Manual per-hold values in Expert.
- Loading rates (defaults, profile can override):
  - bulk/belt loader: ~ 15–25 pieces/min (≈ 250–400 kg/min),
  - ULD: one ULD every 2–4 min (≈ 500 kg/min average).
- Unloading uses the same rates (slightly faster by default).
- M5b: profile `holds[].type` `bulk` (300 kg/min) or `uld` (500 kg/min)
  or `rate_kg_min` gives a hold its own loader; such holds work in
  parallel, each at most at its own rate; the others share one loader at
  the option rate. The ETA is the slowest hold. Shipped: A319 bulk, A346
  ULD.
- Unloading runs in parallel with deboarding by default (bags first, then
  freight); option `unload_parallel` off (UI: "Unload the holds while
  passengers deboard"): the holds wait for the last passenger (decision
  2026-10-25).

### 7.4 Fuel

- Target is **block fuel** (ramp fuel). Taxi fuel is part of block fuel as
  usual.
- **Rate:** default 600 kg/min (truck); profile/option for hydrant
  (~1200 kg/min) and for slow/fast. Ramp-up at start and ramp-down near the
  target.
- **Density:** read from the sim if available, otherwise 0.8 kg/l
  (configurable); shown in litres in Expert view.
- **Tank sequence:**
  - ToLiss: smartLoad writes the increasing total fuel target and lets the
    ToLiss fuel system distribute it (preferred, see 9.2). If not possible,
    use the profile sequence.
  - Generic: sequence from the profile. Without a profile: fill all tanks
    proportionally to capacity, but center/aux tanks only after the wing
    tanks are full (detected by tank capacity ratios and positions where
    possible).
- Tank capacities come from the sim (`acf_m_fuel_tot × acf_tank_rat[i]`).
- Defuelling: reverse sequence.
- **Overfill** (option `fuel_overfill`, default on): like a real fueler,
  smartLoad ends slightly *above* the ordered fuel, never below it. The
  fueler meters litres, and density, meter rounding and gauge accuracy mean
  the result is never exact; ending above the order is accepted, ending
  below it is not. The extra is random between 20 % and 100 % of
  (0.5 % of the uplift + 20 kg), at most 250 kg, distributed like normal
  fuel and never above the tank capacity. No overfill when defuelling.
  (Actual tolerances are operator-specific; these values are an estimate.)

### 7.5 Time factor

- 1×, 2×, 5×, 10×, **instant**. Changeable at any time.
- Instant completes all operations in the next tick, except operations
  blocked by a safety rule. **Finish now** does the same once.
- The time factor scales the engine only, not X-Plane.

### 7.6 Limits and safety rules

The engine checks, before start and continuously:

| Check | Source | Reaction |
|---|---|---|
| Fuel ≤ tank capacity | sim | Clamp, warning |
| ZFW ≤ MZFW | profile, loadsheet (SimBrief `max_zfw`) | Warning; option "block" |
| TOW ≤ MTOW | sim `acf_m_max`, profile, loadsheet (`max_tow`) | Warning; option "block" |
| LAW ≤ MLW | profile, loadsheet (`max_ldw`) | Warning; option "block" |
| Pax ≤ seats | profile / ToLiss limit: clamp. Loadsheet (`max_passengers`): warning | Clamp or warning |
| Hold weight ≤ hold max | profile | Redistribute or clamp, warning |
| Aircraft not moving (GS < 1 kt) | sim | Pause all operations, warning |
| On ground | sim | No loading in the air (rejected) |
| Engines | sim | Option: pause fuelling while engines run (default on) |

All warnings are sent to the UI as events and logged.

**Seat belt signs while fuelling (O-11):** fuelling with passengers on board
needs the seat belt signs off (passengers must be able to leave quickly).
While fuel is moving (setup or running), passengers are on board and the
signs are on, smartLoad sends the warning `FUEL_SEAT_BELTS` once ("switch
the seat belt signs off") and the state has `ops.fuel.warning = "seat belt
signs on"`; the UI shows "Seat belt signs on!" in orange in the fuel row.
Fuelling continues. Unknown sign state (dataref missing) = no warning.

If a limit is known from both the aircraft and the loadsheet, the smaller
value applies. TOW = ramp weight − taxi fuel, LAW = TOW − trip fuel (taxi and
trip fuel come from the loadsheet; without them TOW = ramp weight and no LAW
check). With the option `block_above_limits` (default off) `start` is refused
with `limit_exceeded` while the planned (target) load exceeds a limit.

### 7.7 External changes

If the weights are changed by something else while smartLoad is in control
(e.g. the user uses the ToLiss ISCS or the X-Plane Weight & Balance dialog),
smartLoad detects the difference (beyond a tolerance), pauses its operations,
takes the new values as "current load" and informs the UI. It never fights
another tool.

Implementation (M5):
- Each adapter compares what the aircraft shows with what it last wrote
  (at setup: what the aircraft showed). Generic: `m_fixed` ± 1 kg, and the
  fuel total ± 10 kg only while smartLoad fuels (engines and APU burn
  fuel). ToLiss: `NoPax`, `FwdCargo`, `AftCargo` at any time (catches ISCS
  edits before "Apply"), `m_fixed` and fuel 2 s after smartLoad's last
  apply (they follow `SetWeightAndCG`).
- New load: ToLiss knows pax and cargo; generic only a total – pax and
  bags stay, the rest is freight; below pax + bags all counts as freight.
- Running operations pause (state `PAUSED`, warning event
  `EXTERNAL_CHANGE` "Load changed outside smartLoad (+x kg): loading
  paused, new load taken over"); otherwise info event. A pending ToLiss
  apply is dropped. "Resume" continues from the new load. If the new load
  equals smartLoad's (e.g. ISCS "Apply" of values already taken over),
  nothing is reported.

### 7.8 Default timing

Values implemented in M1 (all simulated time, i.e. divided by the time
factor in real time). Rates are drawn per run within the given range;
setup times vary by ±30 %.

| Item | Default |
|---|---|
| Boarding start (realistic sequence) | when fuelling is done, at the latest 10 min after start (`boarding_delay_min`) |
| Setup | doors 30 s, cargo loaders 60 s, fuel truck 90 s |
| Boarding | 12–18 pax/min per door, random arrivals (Poisson); first 10 % at 60 % speed, last 5 % at 40 % |
| Deboarding | 18–25 pax/min per door |
| Freight | 300 kg/min, ±20 % changing every minute |
| Bags | 20 per minute; 85 % can be loaded before boarding, the rest follows the boarding progress. Unloading: bags first, then freight |
| Fuel | 600 kg/min (`fuel_rate_kg_min`), 30 s ramp-up, slowing to 30 % in the last 15 s of flow |

Example (A319, 150 pax, 120 bags, 1 t freight, 7.8 t fuel): fuel and cargo
start at once, boarding at 10 min, everything done after about 22 min.

---

### 7.9 Doors (M5)

Layout doors come from the profile (`doors[]`: `id`, `type` pax/cargo,
`index` = the adapter's door number, optional `boarding_rate` /
`deboarding_rate` in pax/min, `default`); holds name their cargo door
(`holds[].door`). The ToLiss adapter without profile knows L1 and the two
cargo doors. ToLiss door numbers: pax L1, R1, L2, R2, L3, … (verified on
the A319), cargo FWD, AFT; modes 0 close, 1 auto, 2 open.

- **Choice:** the loadsheet's `doors` (pax door names), else the doors with
  `default` (A319: L1, A346: L1 + L2), else the first pax door.
- **Speed:** boarding/deboarding speed is the sum over the open doors in
  use (door rate / default mean rate, 1 without a rate).
- **Control** (decision 2026-10-25, "take over all doors"): when an
  aircraft with controllable doors loads parked, smartLoad closes all
  doors (ToLiss: no AUTO mode any more). A door opens while an operation
  that needs it is pending (pax op: the doors in use; cargo op: the doors of
  the holds whose load changes, all cargo doors if a hold has none) and
  closes 1–3 min (pax) / 0.5–2 min (cargo) after it is no longer needed, in
  simulated time. All doors close when the aircraft departs.
- **Gating:** an operation in setup or running waits ("blocked: waiting
  for door") while all of its doors are not open (still opening, or closed
  by the user: smartLoad does not reopen it). Doors without a known
  state do not block.
- Generic aircraft: doors only from a profile, using
  `sim/cockpit2/switches/door_open[index]` and
  `sim/flightmodel2/misc/door_open_ratio[index]` (verified with the
  Laminar A330: 0 L1, 1 R1, 2 L2, 3 R2, 4 L3, 5 R3, 6/7 L4/R4 presumed,
  8 forward cargo, 9 aft cargo, 10 bulk, 11 cockpit door).

## 8. Ground services: chocks, GPU, jetway and pushback

### 8.1 Phase detection inputs

| Input | Generic source (to verify) |
|---|---|
| On ground | `sim/flightmodel/failures/onground_any` |
| Ground speed | `sim/flightmodel/position/groundspeed` (m/s) |
| Parking brake | `sim/flightmodel/controls/parkbrake` (> 0.5 = set; `sim/cockpit2/controls/parking_brake_ratio` is marked replaced in X-Plane 12.4) |
| Parking brake holds | set, and for hydraulic parking brakes (`sim/aircraft/gear/acf_park_brake_trap` > 0) `sim/cockpit2/hydraulics/indicators/brake_accumulator_pressure_ratio` ≥ 0.5 (cold & dark Laminar A330: 0, with hydraulics: 1) |
| Engines running | `sim/flightmodel/engine/ENGN_running[]` |
| Beacon | `sim/cockpit2/switches/beacon_on` |

Aircraft adapters can override each input (e.g. ToLiss parking brake
dataref).

### 8.2 Arrival rule

All of the following must be true for **10 s** (debounce, configurable):

- on ground,
- ground speed < 0.5 kt,
- parking brake set,
- all engines off,
- beacon off.

Then:
1. Chocks placed (after a random 10–30 s, "ground crew arrives").
2. GPU connected (after a further 20–60 s).
3. State `ARRIVED`. If auto-deboard is enabled, deboarding starts after the
   configured delay (default 60 s) if there is payload on board; otherwise
   the UI shows **Deboard**. A loadsheet stored for the next flight
   (state `PLANNED` right after arrival) is kept and planned again after
   deboarding.

Each action can be disabled individually. Ground crew delays are simulated
time (divided by the time factor; instant = at once) and stop while
X-Plane is paused.

If the aircraft departs (engines running or moving) while chocks or GPU are
still in place, they are removed at once with a warning (`GROUND_REMOVED`).

### 8.3 Departure rules

GPU and chocks rules are active in state `LOADED` or after **Ready for
departure** (button in the Standard view, command). The beacon rule is
always active on the ground.

- **GPU removal:** when the aircraft's EXT PWR switch is switched **off**
  (ToLiss: EXT PWR pushbutton; generic: `sim/cockpit/electrical/gpu_on`,
  the EXT PWR contactor, only read) → GPU disconnected after 5–15 s.
- **Chocks removal:** when the parking brake is **set** (transition from
  released to set) while chocks are on → chocks removed after 10–30 s.
  On a real Airbus the parking brake is often released once the chocks are in
  place, and set again before pushback. This rule matches that procedure.
- **Beacon on:** when the beacon is switched **on**, chocks *and* GPU are
  removed (if still in place), after 5–15 s. This covers the case where the
  parking brake was never released and EXT PWR was not switched off.
  Configurable, default on.
- **Buttons:** for the same case, the UI always shows **Remove chocks** and
  **Disconnect GPU** buttons while they are in place (Simple view and
  above). The same actions are available as menu entries and commands
  (`smartLoad/chocks_toggle`, `smartLoad/gpu_toggle`).
- **Brake must hold:** automatic chocks removal (brake and beacon rule)
  waits while the parking brake does not hold the aircraft (8.1, e.g. cold
  & dark with an empty brake accumulator – the first sim session showed the
  A330 rolling off the gate). The state shows `chocks_wait_brake`, the
  warning event `CHOCKS_WAIT_BRAKE` is sent once, and the UI shows "Chocks
  stay: parking brake does not hold". The chocks come off as soon as the
  brake holds. Manual removal does not wait.
- Chocks are never removed while the aircraft is in `ARRIVED`/`UNLOADING`
  within the arrival debounce, to avoid placing and removing them at once.

### 8.3a Loading complete: chocks and parking brake (O-12)

Option `loaded_chocks_release_brake` (default on), as in the Airbus
procedure: when loading is complete (`LOADED`), chocks are placed if they are
not in place (crew delay 10–30 s), and once they are in place smartLoad
releases the parking brake (ToLiss: command
`toliss_airbus/park_brake_release` "Park Brake Lever to OFF", fallback
`AirbusFBW/ParkBrake` = 0; generic: `sim/flightmodel/controls/parkbrake` =
0; adapter call
`release_parking_brake`). Event `BRAKE_RELEASED` "Chocks in place, parking
brake released". The aircraft then rests on the chocks; setting the parking
brake again before pushback removes them (8.3). Nothing happens if the brake
is already released, the state leaves `LOADED`, the chocks are being removed
(e.g. beacon on) or the aircraft is not on the ground.

### 8.4 Manual control

Chocks and GPU can always be toggled manually (UI, menu, commands). A manual
action overrides the automatic rules until the next phase change.

### 8.5 Session start

Option (default on): if the session starts on the ground with engines off,
place chocks and connect the GPU immediately (and dock the jetway, 8.7).
With the chocks in place smartLoad then releases the parking brake, as after
loading (8.3a, event `BRAKE_RELEASED`; added 2026-11-24, user: "starting the
sim → chocks in place, parking brake released"). The pilot sets it again
before pushback, which removes the chocks (8.3).

### 8.6 Generic aircraft

Generic aircraft use X-Plane 12's own ground services (verified in the
first sim session, O-3):

- **Chocks:** commands `sim/flight_controls/install_chocks` /
  `remove_chocks`. They are visible and hold the wheels. smartLoad reads
  `sim/flightmodel2/gear/is_chocked[]` back (any gear chocked = on), so
  chocks placed or removed in X-Plane's own menu are taken over; reading
  starts 2 s after smartLoad's own change.
- **GPU:** command `sim/ground_ops/toggle_gpu_request`. A GPU cart drives
  to the aircraft and supplies power after about a minute
  (`sim/cockpit2/electrical/GPU_generator_volts` > 0); then the aircraft
  shows EXT PWR AVAIL and the pilot switches EXT PWR on. As the command is
  a toggle and no dataref shows the request, smartLoad sends it only when
  its own GPU state changes; disconnecting also sends away a cart that
  was called from X-Plane's menu (voltage present). smartLoad never writes
  `sim/cockpit/electrical/gpu_on`: it is the aircraft's EXT PWR contactor,
  which aircraft like the Laminar A330 drive themselves.

If the commands are missing, chocks / GPU exist only in smartLoad (UI,
`smartLoad/chocks`, `smartLoad/gpu`). Profiles (M4) can name
aircraft-specific datarefs. The `aircraft` message tells the UI whether
chocks / GPU are visible in the aircraft (`capabilities.chocks_visible`,
`capabilities.gpu_visible`).

### 8.7 Jetway

Added 2026-11-22 (branch `feature/jetways`). The jetway belongs to the
scenery, not to the aircraft, so it is handled by its own module (`jetway`)
next to the adapters.

**Providers** (looked up at every aircraft setup, because other plugins
create their commands when they start):

| Provider | Control | Status |
|---|---|---|
| openSAM (preferred when found) | commands `openSAM/dock_jwy`, `openSAM/undock_jwy`; openSAM operates SAM and X-Plane 12 jetways | `opensam/jetway/status`: 0 no jetway at the stand, 1 available, 2 docked, −1 moving or cannot dock |
| X-Plane 12 | toggle command `sim/ground_ops/jetway` (docks to the dock ports of the .acf) | none: `sim/graphics/animation/jetways/*` are only valid while X-Plane draws the jetway objects. smartLoad keeps its own state and sends the toggle only when it changes (like the GPU, 8.6); the motion is assumed to take 45 s (to verify) |
| none | – | – |

The original Stairport SAM plugin has no documented command or dataref for
docking (in its auto mode it docks by itself), so it is not supported;
openSAM replaces it.

**Automatic rules** (real procedure: the jetway docks once the engines are
off and the beacon is off; the cabin crew opens the door once the canopy is
down; boarding complete → doors closed → jetway retracted → beacon on →
pushback):

- **Session start** at a gate (option `session_start_ground_services`):
  the jetway docks at once.
- **Arrival** (option `arrival_jetway`, default on): the jetway docks
  30–90 s (ground crew time) after the arrival rule (8.2).
- **Deboarding waits for the jetway:** automatic deboarding (8.2) waits
  while the jetway is requested or docking (`deboard_wait_jetway`). A
  jetway that cannot dock ends the wait (openSAM: no jetway at the stand
  after 20 s → `JETWAY_NONE`; not docked after 120 s → `JETWAY_FAILED`,
  undock sent). **Deboard** (button, command) always starts at once.
- **Passengers do not cross a moving jetway:** while the jetway moves,
  pax doors that are not open yet stay closed, and the pax operation is
  blocked ("waiting for jetway"). Not with the instant time factor.
- **Departure** (option `departure_jetway`, default on): when the
  departure rules are armed (`LOADED` or **Ready for departure**), boarding
  is not pending and all pax doors are closed (wanted closed and open ratio
  ≤ 0.05; aircraft without door control: boarding done is enough), the
  jetway retracts after 60–120 s. Once per state; a manual change
  overrides the rule until the next state change (8.4).
- **Beacon on** (option `remove_on_beacon`): retracted with chocks and GPU.
- **Departed** (engines running / moving): retracted at once with the
  warning `GROUND_REMOVED`.
- **External changes** (openSAM): a jetway docked or retracted from
  openSAM's own menu is taken over while no smartLoad request is under way.
- A new flight starts with the jetway retracted; setting up the aircraft
  again in the same flight (menu, adapter override) keeps it docked.

Manual: button **Dock jetway / Undock jetway** (Load tab), menu item and
command `smartLoad/jetway_toggle`, request `ground {jetway: bool}` (error
`no_jetway` without a provider).

### 8.8 Pushback with Better Pushback (O-15)

Spec 2026-11-24 (branch `feature/better-pushback`, based on
`feature/jetways`), decisions of the user in 8.8.9. Changed 2026-11-28
(decisions Q8–Q11): the truck is called automatically and connects without
a route (BP's late plan); the route is drawn once the truck is connected,
so it follows the ATC clearance.

smartLoad controls Better Pushback (BP, plugin by Saso Kiselkov,
signature `skiselkov.BetterPushback`) through its X-Plane commands and
datarefs only (no code, licence: O-15). The interface below was read from
the BP source (`skiselkov/BetterPushbackC`, master, last change 2024-04);
it is **to verify in the sim** (TESTPLAN).

#### 8.8.1 Better Pushback interface

| Name | Kind | Meaning |
|---|---|---|
| `BetterPushback/start_planner` | command | Open the BP planner (camera view; the pilot draws the route with the mouse in the sim and closes the planner). When opened, BP loads the route last used at this position. **Refused while a pushback runs** ("Can't start planner: pushback already in progress"), also in the late plan. Not used since 2026-11-28. |
| `BetterPushback/start` | command | Start the operation: the tug is created and drives up. Without a planned route BP opens the planner itself and starts once it is closed with a route. Refused (spoken message only) if the aircraft is not compatible, not stopped on the ground, gear not down, or engines running. **In the late plan** (truck called with `connect_first`, no route yet) it opens the planner instead; with a route it does nothing. |
| `BetterPushback/stop` | command | Stop: before connecting the tug disappears; while pushing the aircraft is stopped and BP continues with disconnecting. |
| `BetterPushback/disconnect` | command | "OK to disconnect": BP waits for it after the pushback (it otherwise shows its own Disconnect/Reconnect buttons, unless BP's option "disconnect when done" is set). Ignored by BP in every other step. |
| `BetterPushback/connect_first` | command | "Late plan": start without a route. The tug drives up, connects as usual (parking brake) and then waits with the nose wheel lifted until a route exists **and** the planner is closed; the planner can be opened (with `start`) and closed without a route as often as needed. Once the route is fixed it cannot be changed (only `stop`). Same refusals as `start`. Used for every truck call (decision Q8). |
| `bp/started` | int, r | 1 from `start` until the tug has driven away. |
| `bp/connected` | int, r | 1 from the tug's final approach to the nose wheel until it has moved away after disconnecting. |
| `bp/op_complete` | int | 1 when the route is finished or `stop` was given (BP writes it; smartLoad only reads). |
| `bp/plan_complete` | int | 1 once the route of the late plan is fixed (route drawn, planner closed); 0 again when the operation ends. Stays 0 for a pushback started with `start`. |
| `bp/anim/lift` | float, r | Tug lift animation 0…1 (lift up = 1). Only exists after BP has created its first tug. |
| `bp/anim/clear_signal` | float, r | Driver shows the pin / hand signal: −1 left, 1 right, 0 none. Only exists after BP has created its first tug. |

BP's internal step (`PB_STEP_*`, 22 steps) is **not** published. The
smartLoad status is derived from the datarefs above, the parking brake and
the ground speed.

BP's own conditions that matter here: the tug at the nose waits until the
**parking brake is set**, then connects at once; after connecting it waits
until the **parking brake is released**, then starts pushing; after the
route it holds the aircraft on the toe brakes and waits until the
**parking brake is set** by the pilot, then asks for "OK to disconnect".

#### 8.8.2 Detection and option

Better Pushback is *available* when the plugin with the signature
`skiselkov.BetterPushback` is found and enabled, and the commands
`BetterPushback/start` and `BetterPushback/connect_first` and the datarefs
`bp/started`, `bp/connected` and `bp/plan_complete` exist (the late plan
needs the last two; BP versions without them count as not available). smartLoad checks
this every 5 s (BP may be loaded or enabled after smartLoad). The `bp/anim/*`
datarefs are looked up again until found. Otherwise the UI shows
**"Better Pushback not available"** and nothing else of this section
applies.

Option `auto.pushback` (default on, Options → Ground services,
"Departure: control Better Pushback"): off = status `off`, no automatic
steps and no buttons; BP works as without smartLoad.

#### 8.8.3 Status

| Status (`pushback.status`) | UI text | Detected by |
|---|---|---|
| `unavailable` | Better Pushback not available | 8.8.2 |
| `off` | Better Pushback control off | option off |
| `not_requested` | No pushback for this flight – Request pushback to call the truck | **Cancel pushback** pressed before the truck was called, or the last pushback was cancelled, `bp/started` = 0 |
| `waiting` | Waiting for: loading, chocks, GPU, jetway, … | requested (default), `bp/started` = 0, a condition of 8.8.4 step 1 missing (list of the missing ones) |
| `driving_up` | Truck driving up | `bp/started` = 1, `bp/connected` = 0, `bp/op_complete` = 0 |
| `waiting_brake` | Truck waiting for parking brake | as `driving_up` and parking brake not set (inferred: BP does not say whether the tug has arrived) |
| `connecting` | Connecting | `bp/connected` = 1, `bp/anim/lift` < 1, `bp/op_complete` = 0 |
| `waiting_route` | Connected – Plan pushback once cleared by ATC | called by smartLoad, `bp/connected` = 1, `bp/anim/lift` = 1, `bp/plan_complete` = 0, `bp/op_complete` = 0 (whatever the parking brake does: BP waits for the route) |
| `connected` | Connected – release the parking brake to start the pushback | `bp/connected` = 1, `bp/anim/lift` = 1, `bp/op_complete` = 0, route fixed (`bp/plan_complete` = 1, or a pushback started in BP), parking brake set |
| `pushing` | Pushback in progress | `bp/connected` = 1, `bp/anim/lift` = 1, `bp/op_complete` = 0, parking brake released |
| `stopped` | Pushback finished – set parking brake | `bp/connected` = 1, `bp/op_complete` = 1, parking brake not set |
| `disconnecting` | Disconnecting | `bp/connected` = 1, `bp/op_complete` = 1, parking brake set |
| `disconnected` | Disconnected | `bp/started` = 1, `bp/connected` = 0, `bp/op_complete` = 1, `bp/anim/clear_signal` = 0 |
| `released` | Released – pin shown (left/right) | `bp/anim/clear_signal` ≠ 0; kept after `bp/started` goes 0 until the next flight |
| `failed` | Better Pushback did not start / stopped – see the X-Plane message | `start` sent but `bp/started` still 0 after 10 s, or `bp/started` went 0 before `released` |

**Not (or only indirectly) detectable:**

- **Planning:** BP does not publish whether the planner is open or a
  route is drawn but not yet confirmed; only `bp/plan_complete` (route
  fixed, late plan only). For a pushback started in BP the route is
  assumed to exist.
- **Truck at the nose / waiting for the parking brake:** not published;
  `waiting_brake` is inferred from smartLoad's own parking brake reading.
- **Connecting vs. connected** uses the tug animation dataref
  `bp/anim/lift`, which is meant for the 3D model, not as an interface. It
  can change with a BP update (to verify in the sim).
- **Why BP refused to start:** BP only speaks the reason.
- **Reconnect** (BP's Reconnect button) is shown as `connecting` again; not
  offered by smartLoad.

#### 8.8.4 Sequence

Changed 2026-11-28: before, **Plan pushback** opened the planner before
the truck was called and BP fixed the route with the call, so a different
ATC clearance needed a stop and a new truck. Now the route is drawn only
when the truck is connected (BP's late plan, 8.8.1).

1. **Call the truck** (automatic, decision Q9): the pushback is
   *requested* by default on every flight. When requested and all of
   these are true, smartLoad sends `BetterPushback/connect_first` once
   (`PUSHBACK_DRIVING_UP`); `waiting_for` codes in brackets:
   - turnaround state `LOADED`, i.e. all loading complete (`loading`),
   - chocks removed and GPU disconnected, not pending (`chocks`, `gpu`),
   - jetway retraction started (`jetway`, 8.8.5),
   - on ground and ground speed < 0.5 kt (`stopped`),
   - parking brake set (`parking_brake`).
2. **Driving up and connecting** are done by BP without further input,
   because the parking brake is set. With the nose wheel lifted BP waits
   for the route: status `waiting_route` (`PUSHBACK_WAITING_ROUTE`).
3. **Plan the route** once cleared by ATC: **Plan pushback** (button,
   command `smartLoad/pushback_plan`, only in `waiting_route`) sends
   `BetterPushback/start`, which opens the planner in the late plan
   (`PUSHBACK_PLANNER`). The pilot draws the route and closes the planner;
   closed without a route, it can be opened again. With the option
   `auto.pushback_planner` (default off, decision Q10) smartLoad opens the
   planner once by itself on entering `waiting_route`. Planning before the
   truck is connected is not offered (decision Q11): the route would be
   fixed with the call again. When `bp/plan_complete` = 1 the route is
   fixed: `connected` (`PUSHBACK_CONNECTED` "Route set: release the
   parking brake …").
4. **Start of the push:** in `connected` the **pilot releases the parking
   brake** (BP's only trigger for pushing); BP starts pushing
   (`PUSHBACK_STARTED`). smartLoad has no Start button and does not move
   the brake (decision 2026-11-24). Released earlier, in `waiting_route`,
   nothing happens (BP still waits for the route).
5. **End of the route:** BP stops the aircraft on the toe brakes; status
   `stopped` (`PUSHBACK_STOPPED`). The pilot sets the parking brake;
   smartLoad does not.
6. **Disconnect:** while `bp/connected` = 1, `bp/op_complete` = 1 and the
   parking brake is set, smartLoad sends `BetterPushback/disconnect` every
   2 s (BP ignores it until it is ready), so BP's Disconnect/Reconnect
   buttons close at once (`PUSHBACK_DISCONNECTING`).
7. **Released:** `bp/anim/clear_signal` ≠ 0 → `PUSHBACK_COMPLETE`
   "Released, pin shown (left/right)". The truck drives away by itself.

**Cancel pushback** (button, command `smartLoad/pushback_cancel`): before
the truck is called it clears "requested", i.e. no truck for this flight
(e.g. a power-out stand, status `not_requested`); afterwards it sends
`BetterPushback/stop` (`PUSHBACK_CANCELLED`); before connecting the truck
disappears, connected (also in `waiting_route`) BP stops, disconnects and
the pushback ends with steps 5–7. A cancelled pushback is not called again.

**Request pushback** (button, command `smartLoad/pushback_request`):
requests the pushback again after a cancel or a failure (`failed`), or for
a second pushback after `released` (`PUSHBACK_REQUESTED`); the truck is
called as in step 1.

**Pushbacks started directly in BP** (its menu or commands): smartLoad
shows the status only; it neither releases the brake nor sends
`disconnect` (decision Q6), and shows no `waiting_route` (BP does not tell
whether such a pushback was started with a route). The rules of 8.8.6
apply all the same.

"Requested" is set again, and the status reset, on a new flight and on
arrival.

#### 8.8.5 Jetway

Driving up and connecting **cannot be controlled separately**: once
called, the truck connects as soon as the parking brake is set, which it is
at the gate. Holding the truck at the nose would need a released parking
brake with the chocks removed, which is not acceptable. Therefore
**calling the truck waits for the jetway to start retracting** (8.7):

- the condition is met when smartLoad's jetway request is "retracted"
  (`ground.jetway` = false) and the jetway is moving or retracted
  (`jetway_status` `moving`/`retracted`), i.e. the departure rule of 8.7
  (or the pilot, **Undock jetway**, openSAM menu) has started the
  retraction;
- no jetway at the stand (`jetway_status` `none`) or no jetway provider
  (`unknown`): the condition is skipped.

With the option `departure_jetway` off, a docked jetway keeps the truck
waiting until the pilot undocks it.

#### 8.8.6 Interaction with other rules

- **Departure:** the aircraft moving during the pushback makes the
  turnaround `DEPARTED` (6.1) as today.
- **O-12 / 8.3a (release brake when loaded)** and the chocks rule (8.3) are
  not changed: the brake is released on the chocks when loaded and set
  again before pushback, which removes the chocks.
- **Arrival rule (8.2):** suppressed while `bp/started` = 1 and, after a
  pushback, until the engines have run (decision Q3), so that a pushback
  with the beacon and engines off does not place chocks, dock the jetway
  or start deboarding.
- **Chocks:** placing chocks (button, command, request, automatic rules)
  is refused while `bp/started` = 1 (decision Q4); the request answers with
  the error `pushback_active`.

#### 8.8.7 Protocol and commands

- Request (11.3): `pushback` `{action: "request" | "plan" | "cancel"}`.
  Errors: `pushback_unavailable` (not available or option off),
  `not_on_ground` (plan), `invalid_state` (request while requested or the
  truck is called, plan outside `waiting_route`, cancel with nothing
  requested).
- State (11.4): object `pushback`:
  `{"available": true, "status": "waiting", "requested": true,
  "planned": false, "waiting_for": ["loading", "chocks", "gpu",
  "jetway"], "own": true, "clear_side": null, "enabled": true}`.
  `requested` = the truck is called when ready (8.8.4); `planned` = the
  route of smartLoad's truck is fixed (`bp/plan_complete`); `own` = the
  pushback was called by smartLoad (false for one started in BP);
  `clear_side` is `"left"`/`"right"` once released, else `null`.
  Since 2026-11-28 the status `not_planned` is replaced by
  `not_requested`, and `waiting_route` is new.
- Events: `PUSHBACK_REQUESTED`, `PUSHBACK_DRIVING_UP`,
  `PUSHBACK_WAITING_ROUTE`, `PUSHBACK_PLANNER`, `PUSHBACK_CONNECTED`,
  `PUSHBACK_STARTED`, `PUSHBACK_STOPPED`, `PUSHBACK_DISCONNECTING`,
  `PUSHBACK_COMPLETE`, `PUSHBACK_CANCELLED`, `PUSHBACK_FAILED` (warning).
- X-Plane commands (5.4): `smartLoad/pushback_request`,
  `smartLoad/pushback_plan`, `smartLoad/pushback_cancel`.
- Options (13): `auto.pushback` (bool, default true),
  `auto.pushback_planner` (bool, default false).

#### 8.8.8 UI

New group **Pushback** in the Load tab below **Ground services**, on every
detail level: status dot (grey = not requested / off, orange = waiting /
moving / connecting / waiting for the route / disconnecting, green =
connected / released, red = failed), status text (8.8.3; "(started in
Better Pushback)" for one not called by smartLoad), and the buttons
**Request pushback** (enabled in `not_requested`, `released`, `failed`),
**Plan pushback** (enabled in `waiting_route`) and **Cancel pushback**
(enabled otherwise). Without BP, or with the option off, only the text.
Options in Options → Ground services: "Departure: control Better
Pushback" and "Departure: open the pushback planner when the truck is
connected".

Implementation: module `pushback` (status, truck call, disconnect; sim
access through `sim_io`, which got `plugin_enabled(signature)`), the app
computes the conditions (`waiting_for`), holds the arrival rule
(`turn.hold_arrival`) and blocks chocks (`ground.no_chocks`). Dev host:
`bp add|start|connect|lift|route|done|away|pin|gone|off`. Tests: `test_pushback`,
`test_app` (flow), `test_ground` (flight start brake, no chocks), UI
`test_pushback`.

#### 8.8.9 Decisions (user, 2026-11-24)

- Q1 "Boarding completed" = all loading complete (`LOADED`).
- Q2 Jetway: use the jetway module (8.7, `feature/jetways`).
- Q3 Arrival rule after a pushback re-armed once the engines have run.
- Q4 No chocks while the truck is called / connected.
- Q5 `connect_first` not used. *Replaced by Q8 (2026-11-28).*
- Q6 Pushbacks started in BP: status only.
- Q7 Option to switch the integration off: yes (`auto.pushback`).
- smartLoad never moves the parking brake where the pilot is meant to do
  it: neither for the push (no Start pushback button) nor after it. It is
  only released on the chocks at flight start and after loading (8.5,
  8.3a).

Decisions (user, 2026-11-28), after the first use: the route could not be
changed once the truck was called (a BP limitation, 8.8.1), but ATC may
give another pushback direction:

- Q8 The truck is always called with `connect_first`; the route is drawn
  once it is connected (the only way, no option).
- Q9 The truck is called automatically when ready; **Cancel pushback**
  before the call means no truck for this flight, **Request pushback**
  undoes it.
- Q10 The planner opens with **Plan pushback**; option
  `auto.pushback_planner` (default off) opens it by itself.
- Q11 No planning before the truck is connected (the route would be fixed
  with the call).
- New actions/commands `request` / `smartLoad/pushback_request`; `plan`
  only opens the planner in `waiting_route`.

---

## 9. Aircraft adapters

### 9.1 Adapter interface

`plugin/src/adapter.h` (summary):

```c
struct sl_adapter {
    const char *name;
    int  (*init)(sl_adapter *ad, sl_layout *layout);      /* 0 = ok */
    void (*read_phase)(sl_adapter *ad, sl_phase *phase);
    void (*read_load)(sl_adapter *ad, const sl_layout *l,
                      double *fuel_kg, double *payload_kg);
    int  (*read_payload)(sl_adapter *ad, const sl_layout *l,
                         sl_load *load);          /* optional: pax/cargo */
    void (*write_load)(sl_adapter *ad, const sl_layout *l,
                       const sl_load *load, double pax_kg, double bag_kg,
                       int final);                /* final: show it now */
    void (*update)(sl_adapter *ad, double dt);    /* optional, every tick */
    int  (*set_chocks)(sl_adapter *ad, int on);   /* -1 = unsupported */
    int  (*set_gpu)(sl_adapter *ad, int on);
    int  (*chocks_state)(sl_adapter *ad);         /* -1 = unknown */
    int  (*ext_pwr_switch)(sl_adapter *ad);       /* -1 = unknown */
    int has_chocks, has_gpu;
};
```

Choice: the profile's `adapter` field, else the ToLiss adapter if the
author is "Gliding Kiwi"/"GlidingKiwi"/"ToLiss" or the path contains
"ToLiss", else the generic adapter. Dataref existence is not used:
X-Plane keeps the datarefs of an aircraft flown earlier in the session
(and smartLoad ignores such orphaned datarefs, `XPLMIsDataRefGood`).

### 9.2 ToLiss adapter

Detection: aircraft author/description contains "ToLiss", or ToLiss-specific
datarefs exist (e.g. `AirbusFBW/...`).

Priority models: **A319**, **A340-600**. Other ToLiss models (A320neo, A321,
A330-900 etc.) use the same adapter with their own profiles; they cannot be
tested by the author and are marked "untested".

ToLiss manages its own weight & balance. Writing the standard X-Plane payload
and fuel datarefs directly is overwritten by the ToLiss systems. The adapter
therefore drives ToLiss's own loading interface (the values the ISCS / loading
dialogs use) step by step.

Verified in the first sim session (2026-10-25, A319 V1.11 and A346 V1.5,
cold & dark at a gate; full dumps in `docs/toliss/`). "w" = writable from a
plugin; writes followed by `AirbusFBW/SetWeightAndCG` were checked on the
A346.

| Purpose | Dataref / command | Remarks |
|---|---|---|
| Passenger count | `AirbusFBW/NoPax` (float, w) | ✅ applied by `SetWeightAndCG` |
| Passenger distribution (fwd/aft) | `AirbusFBW/PaxDistrib` (float, w) | 0–1 |
| Forward cargo (kg) | `AirbusFBW/FwdCargo` (float, w) | ✅ |
| Aft cargo (kg) | `AirbusFBW/AftCargo` (float, w) | ✅ (A319/A346: bulk is part of aft) |
| Fuel on board target | `AirbusFBW/WriteFOB` (float, w) | ✅ applied at once by `SetWeightAndCG`; gradual fuelling = repeated small steps (to tune) |
| Apply weights | command `AirbusFBW/SetWeightAndCG` | ✅ writes `m_fixed`, `m_stations[]`, `m_fuel[]`, CG |
| Result | `sim/flightmodel/weight/m_stations[]` | ToLiss uses XP12 payload stations: cabin fwd/aft = pax × 100 kg × distribution, then fwd and aft cargo |
| CG | `AirbusFBW/CGLocationPercent`, `AirbusFBW/FMSCGLocation` (r) | %MAC, follows `SetWeightAndCG` (A346 36.4 → 27.0 %) |
| ZFW / ZFWCG (FMS INIT) | `toliss_airbus/init/ZFW`, `toliss_airbus/init/ZFWCG` (float, w) | 0 / −1 when not entered |
| Fuel per tank | `toliss_airbus/fuelTankContent_kgs[]`, `sim/flightmodel/weight/m_fuel[]` | |
| Chocks | `AirbusFBW/Chocks` (int, w) | ToLiss's own chocks (X-Plane `is_chocked` stays 0); 1 at a cold & dark start |
| GPU available | `AirbusFBW/EnableExternalPower`, `…PowerB` (int, w) | 0 cuts external power at once |
| EXT PWR pushbutton | `AirbusFBW/ElecOHPArray[3]` (A346 B: `[15]`); commands `toliss_airbus/eleccommands/ExtPowOn/Off/Toggle` (A346: also `ExtPowAOn`, `ExtPowBOn`, …) | `ExtPowOn` right after enabling the GPU did not latch – check the AVAIL delay |
| Parking brake | `AirbusFBW/ParkBrake` (int, w); `sim/flightmodel/controls/parkbrake` follows | A319 accumulator 0.85 at a cold & dark start, `acf_park_brake_trap` 0 |
| Doors | `AirbusFBW/PaxDoorArray[]`, `AirbusFBW/CargoDoorArray[]` (r), modes `…DoorModeArray[]` (w), commands `toliss_airbus/door_commands/*` | for M5 door logic |

At a cold & dark start ToLiss keeps the last loading (A319: 97 pax,
`m_fixed` 11504 kg; A346: 94 pax, cargo 4718 kg), i.e. the aircraft does not
start empty.

Adapter behaviour (verified in the sim with A319 and A346):

- **Loading:** the adapter writes `NoPax`, `PaxDistrib`, `FwdCargo`,
  `AftCargo` and `WriteFOB` and runs `SetWeightAndCG`, at most every 2 s
  during loading (profile `toliss.apply_interval_s`); when no operation
  runs any more, the final load is applied at once. ToLiss distributes the
  fuel over the tanks by its own schedule.
- **Exact mass:** ToLiss counts 100 kg per passenger incl. luggage. The
  holds get bags + freight + pax × (pax weight − 100), spread like the
  hold load and never below 0, so the aircraft weighs what smartLoad's
  loadsheet says (verified: `m_fixed` matches to 0.5 kg). The CG is
  slightly off by the moved correction.
- **Zones:** two cabin zones (forward, aft); `PaxDistrib` = aft share
  (0 = all forward: CG 12 %, 1 = all aft: 46 % on the A319). Holds: hold 1
  → `FwdCargo`, all others → `AftCargo`.
- **DOW:** ToLiss keeps crew and catering in `m_fixed`; DOW =
  `acf_m_empty` + (`m_fixed` − pax × 100 − cargo) at setup (A319: 40820 kg,
  A346: 185500 kg, as in the manuals).
- **Aircraft load:** with `empty_payload_on_load` the ToLiss is emptied
  through its interface; otherwise its pax and cargo are taken over (pax
  and cargo known separately). In flight nothing is written.
- **Ground:** chocks = `AirbusFBW/Chocks`; GPU = `EnableExternalPower` (+ B);
  EXT PWR switch = `ElecOHPArray[3]` (profile `toliss.ext_pwr_index`).
  The departure rule works as on the real aircraft: EXT PWR off → GPU
  removed → EXT PWR cannot be switched on again until a GPU is connected.

### 9.3 Generic adapter

Uses standard X-Plane 12 datarefs (to verify for each in testing):

| Purpose | Dataref |
|---|---|
| Fuel per tank (kg) | `sim/flightmodel/weight/m_fuel[]` |
| Total fuel capacity | `sim/aircraft/weight/acf_m_fuel_tot` |
| Tank ratios | `sim/aircraft/overflow/acf_tank_rat[]` |
| Payload total (kg) | `sim/flightmodel/weight/m_fixed` |
| Payload stations (XP12) | `sim/flightmodel/weight/m_stations[]` (if available) |
| Empty / max weight | `sim/aircraft/weight/acf_m_empty`, `acf_m_max` |
| Total weight | `sim/flightmodel/weight/m_total` |
| Aircraft identity | `sim/aircraft/view/acf_ICAO`, `acf_author`, `acf_descrip`, `XPLMGetNthAircraftModel` |
| GPU | command `sim/ground_ops/toggle_gpu_request`, `sim/cockpit2/electrical/GPU_generator_volts` (8.6) |
| EXT PWR switch | `sim/cockpit/electrical/gpu_on` (read only) |
| Chocks | commands `sim/flight_controls/install_chocks`, `remove_chocks`; `sim/flightmodel2/gear/is_chocked[]` (8.6) |

Tank names and sequence without a profile come from the tank positions
(`sim/aircraft/overflow/acf_tank_X`): tanks within 0.5 m of the centre line
are centre tanks and are filled after the wing tanks.

Payload handling (verified with the Laminar A330, M5):
- X-Plane keeps `m_fixed` as the sum of the payload stations
  (`sim/flightmodel/weight/m_stations[9]`, limits `acf_m_station_max`,
  positions `acf_stations_ref_z`; no station names). Writing `m_fixed`
  makes X-Plane spread the difference over the stations itself, so the
  CG moves even without a mapping ("guess" = X-Plane's own distribution).
- If the profile gives a `station` (0-8) for every zone and hold, smartLoad
  writes the stations directly: pax × pax weight per zone, bags + freight
  per hold. This gives the exact CG.
- Otherwise all payload goes to `m_fixed`.

Chocks/GPU/EXT PWR: only if the profile provides datarefs/commands, or XP12
default mechanisms work for that aircraft.

### 9.4 Dataref probe (diagnostics)

A built-in diagnostics function (menu, and buttons in the UI options
under "Diagnostics") that:
- checks every dataref/command the active adapter uses (ToLiss: also the
  generic ones it builds on): exists? type? writable? current value (arrays:
  first 16 elements)?
- writes one line per item to `smartLoad.log` and sends `probe_result` to
  the UI (the UI logs a summary and every missing name),
- **Export aircraft profile** writes a profile skeleton of the current
  aircraft to `Resources/plugins/smartLoad/exports/<acf name>.json`: match
  (`acf_file` regex, ICAO), adapter, DOW/MTOW and the current layout (zones
  only if seats are known, with stations; doors; holds with cargo door,
  station and loader rate; tank names and sequence). It is a valid
  profile; it is not used until moved to `profiles/` or the aircraft folder
  (as `smartLoad.json`) and completed (MZFW, MLW, seats, hold limits).

Verified in the sim: ToLiss A319 31 items, 0 missing.

This is the main tool for the test session and for creating new profiles.

---

## 10. Aircraft profiles

### 10.1 Location and priority

1. `<aircraft folder>/smartLoad.json`
2. `Resources/plugins/smartLoad/profiles/user/*.json` (the user's own
   profiles; best match; never part of an update, 5.6)
3. `Resources/plugins/smartLoad/profiles/*.json` (shipped; best match)
4. No profile: generic adapter with sim values and defaults only.

A user profile wins as soon as it matches at all, even if a shipped one
matches more criteria (decision 2026-11-28: the user's own data first).

Values from a profile override sim values; missing values are taken from the
sim, then from defaults.

### 10.2 Matching

```json
"match": {
  "acf_file": "a319.*\\.acf",
  "icao": ["A319"],
  "author": "ToLiss"
}
```

All given criteria must match (case-insensitive; `acf_file` is a regular
expression on the `.acf` file name). The profile with the most matching
criteria wins.

### 10.3 Schema (draft)

```json
{
  "schema_version": 1,
  "id": "toliss-a319",
  "name": "ToLiss A319",
  "status": "tested | untested",
  "match": { "icao": ["A319"], "author": "ToLiss" },
  "adapter": "toliss",

  "weights": {
    "mzfw_kg": 62500,
    "mtow_kg": 75500,
    "mlw_kg": 62500,
    "pax_weight_kg": 84,
    "bag_weight_kg": 15
  },

  "mac": { "lemac_m": 0.0, "length_m": 0.0 },

  "cabin": {
    "zones": [
      { "id": "OA", "name": "Rows 1-7",   "seats": 42, "arm_m": 0.0, "station": null },
      { "id": "OB", "name": "Rows 8-15",  "seats": 48, "arm_m": 0.0, "station": null },
      { "id": "OC", "name": "Rows 16-25", "seats": 54, "arm_m": 0.0, "station": null }
    ]
  },

  "doors": [
    { "id": "L1", "type": "pax",   "open_dataref": null, "boarding_rate": 15, "deboarding_rate": 22, "default": true },
    { "id": "L2", "type": "pax",   "open_dataref": null, "boarding_rate": 12, "deboarding_rate": 20, "default": false },
    { "id": "FWD_CARGO", "type": "cargo", "open_dataref": null },
    { "id": "AFT_CARGO", "type": "cargo", "open_dataref": null }
  ],

  "holds": [
    { "id": "FWD",  "max_kg": 2268, "type": "bulk", "door": "FWD_CARGO", "arm_m": 0.0 },
    { "id": "AFT",  "max_kg": 3021, "type": "bulk", "door": "AFT_CARGO", "arm_m": 0.0 },
    { "id": "BULK", "max_kg": 1497, "type": "bulk", "door": "AFT_CARGO", "arm_m": 0.0 }
  ],

  "fuel": {
    "rate_kg_min": 600,
    "density_kg_l": 0.8,
    "tanks": [
      { "index": 0, "name": "Left wing" },
      { "index": 1, "name": "Center" },
      { "index": 2, "name": "Right wing" }
    ],
    "sequence": [[0, 2], [1]]
  },

  "ground": {
    "chocks":  { "dataref": null, "on": 1, "off": 0 },
    "gpu":     { "dataref": null, "command_on": null, "command_off": null },
    "ext_pwr_switch": { "dataref": null, "index": null, "on_value": 1 },
    "parking_brake":  { "dataref": null, "set_threshold": 0.9 }
  }
}
```

Numbers in this example are placeholders, not checked aircraft data. The
shipped A319 and A346 profiles are filled in from ToLiss documentation and
sim values during implementation/testing.

Implemented fields (M4): `schema_version` (1), `id`, `name`, `status`,
`adapter`, `source` (free text, where the values come from), `match`,
`weights` (incl. `variants`: `{name, min_sim_mtow_kg, mzfw_kg, mtow_kg,
mlw_kg}`; the variant with the highest `min_sim_mtow_kg` not above the MTOW
the sim reports wins, e.g. A346 regular/HGW), `cabin.zones` (`name` or `id`,
`seats`), `holds` (`name` or `id`, `max_kg`), `fuel` (`rate_kg_min` replaces
the option for this aircraft, `tanks`, `sequence`), `toliss`
(`apply_interval_s`, `ext_pwr_index`). `doors`, `mac` and `ground` are
accepted and ignored until M5. Profile pax/bag weights replace the option
defaults. The shipped profiles are in `profiles/` (installed to
`Resources/plugins/smartLoad/profiles/`). `match.acf_file` supports `.`,
`*`, `^`, `$` and `\` escapes (case-insensitive, search).

`fuel.sequence` is a list of steps; tanks in one step are filled together,
proportional to capacity. `station` references an XP12 payload station
(generic adapter).

The plugin validates profiles at load time and logs every error with file and
field name. An invalid profile is ignored (fallback to the next match).

---

## 11. Communication protocol

### 11.1 Transport

- TCP, plugin is the server, default **127.0.0.1:52525** (configurable).
- Option "allow LAN access" (bind 0.0.0.0, default **off**). No
  authentication in v1, therefore off by default.
- Framing: **newline-delimited JSON** (one UTF-8 JSON object per line,
  max 64 KiB per message).
- Up to 4 clients at the same time.
- The UI reconnects automatically every 2 s if the connection is lost.

### 11.2 Envelope

```json
{ "type": "set_loadsheet", "id": 17, "payload": { ... } }
```

- `type`: message type.
- `id`: optional request id chosen by the client; the plugin echoes it in the
  reply (`ack` / `error`) for this request.
- `payload`: message-specific object.

All masses are in **kg**, all times in **seconds**, all rates per minute as
named. Unit conversion is done only in the UI.

### 11.3 Client → plugin

| Type | Payload | Purpose |
|---|---|---|
| `hello` | `{client, version, protocol: 1}` | First message; plugin replies `welcome`. |
| `get_state` | – | Request a full `state` message. |
| `get_aircraft` | – | Request `aircraft` (identity, adapter, profile, capabilities, limits). |
| `set_loadsheet` | loadsheet (11.5) | Set or change the target. |
| `start` | `{ops: ["pax","cargo","fuel"] \| "all"}` | Start operations (default all). During loading it adds operations that have not run yet ("Start fuelling" while boarding); finished ones are not restarted. |
| `set_adapter` | `{adapter: auto\|generic\|toliss}` | Adapter override for the current aircraft (Expert): only in `IDLE` (it sets the aircraft up again, which resets the turnaround); the payload is kept; kept for new flights with the same aircraft, forgotten when another aircraft loads. |
| `pause` / `resume` | – | Pause/resume all operations. |
| `abort` | – | Stop operations, keep current load. |
| `deboard` | – | Start deboarding + unloading (fuel stays). |
| `instant` | – | Finish operations now ("Finish now"). |
| `set_time_factor` | `{factor: 1\|2\|5\|10\|0}` | `0` = instant. |
| `get_options` | – | Request `options`. |
| `set_options` | same structure as `options` (only changed fields) | Sequencing, safety options, rates; saved in `smartLoad.json`. |
| `ground` | `{chocks?: bool, gpu?: bool, jetway?: bool}` | Manual chocks/GPU/jetway, at once. Placing needs the aircraft on the ground; the jetway needs a provider (8.7, else `no_jetway`). |
| `ready_for_departure` | – | Enable departure rules (not in `DEPARTED`/`UNLOADING`). |
| `pushback` | `{action: request\|plan\|cancel}` | Better Pushback control (8.8.7); errors `pushback_unavailable`, `not_on_ground`, `invalid_state`. |
| `probe` | – | Run dataref probe, reply `probe_result`. |
| `export_profile` | – | Write profile skeleton for current aircraft, reply `export_result` `{file}` (error `export_failed`). |

### 11.4 Plugin → client

| Type | Content |
|---|---|
| `welcome` | plugin version, protocol version, sim version |
| `ack` / `error` | reply to a request: `ack {request}`, `error {code, message}`, both with the request `id` |
| `options` | `{continue_when_paused, loading: {sequence, fuel_with_pax, unload_parallel, pause_fuel_engines_running, boarding_delay_min, fuel_rate_kg_min, empty_payload_on_load, default_pax_weight_kg, default_bag_weight_kg, bags_per_pax}}`; sent after `welcome` and after every change |
| `aircraft` | identity, adapter name, `profile` (`{id, name, status, file}` or null), limits incl. `mlw_kg`, capabilities (chocks, gpu, `jetway` bool and `jetway_provider` `native`/`opensam`/`none`, per-zone pax, per-hold cargo, …), limits, tanks, zones, holds, doors |
| `state` | overall state, operations (state, progress, ETA, blocked reason), current vs. target load per zone/hold/tank, weights of current and target load, effective limits, chocks, gpu, time factor, phase inputs (on ground, GS, park brake, engines, beacon) |
| `event` | `{level: info\|warning\|error, code, message, time}` e.g. `BOARDING_COMPLETE`, `FUEL_COMPLETE`, `LIMIT_MZFW`, `EXTERNAL_CHANGE`, `ARRIVED`, `CHOCKS_ON` |
| `probe_result` | `{adapter, missing, items: [{name, kind: dataref\|command, found, type, writable, value}]}` |
| `export_result` | `{file}`: the written profile skeleton |

After `hello` the plugin sends `welcome`, `options`, `aircraft` and `state`.
`options` also contains `ui: {auto_start}` (12.6). When the plugin stops
(X-Plane quits, smartLoad is disabled or reloaded) it sends
`bye {reason: "stopping"}` to all clients before closing the
connections; the UI closes itself if `close_with_sim` is set (12.6).
`state` is pushed at `state_push_hz` and right after every command.

`state` payload (M1):

```json
{
  "state": "LOADING", "paused": false, "time_factor": 1,
  "sim_paused": false, "sim_time": 1234.5, "clients": 1,
  "loadsheet": { "...": "as 11.5" }, "loadsheet_pending": false,
  "ops": {
    "pax":   { "status": "running", "direction": "load", "progress": 0.35,
               "eta_s": 420, "blocked": null, "warning": null },
    "cargo": { "...": "same" }, "fuel": { "...": "same" }
  },
  "eta_s": 610,
  "current": { "pax": 48, "pax_zones": [48], "bags": 90, "cargo_kg": 1000,
               "holds": [{ "bags": 90, "cargo_kg": 1000 }],
               "fuel_kg": 7800, "tanks": [3900, 0, 3900] },
  "target":  { "...": "same structure" },
  "weights": { "oew_kg": 40800, "payload_kg": 6382, "zfw_kg": 47182,
               "fuel_kg": 7800, "total_kg": 54982, "tow_kg": 54782,
               "law_kg": 51163 },
  "target_weights": { "...": "same for the target load" },
  "limits": { "mzfw_kg": 58500, "mtow_kg": 65119, "mlw_kg": 62500,
              "fuel_capacity_kg": 18700, "seats": 126,
              "exceeded": ["MZFW"] },
  "ground": { "chocks": true, "chocks_pending": null, "gpu": false,
              "gpu_pending": "on", "ext_pwr": false,
              "jetway": true, "jetway_pending": null,
              "jetway_status": "docked", "deboard_wait_jetway": false,
              "chocks_wait_brake": false,
              "departure_armed": false, "ready_for_departure": false,
              "deboard_in_s": 45 },
  "phase": { "on_ground": true, "groundspeed_kt": 0, "engines_running": false,
             "parking_brake": true, "brake_holds": true, "beacon": false }
}
```

`eta_s` is in real seconds at the current time factor (`null` if nothing is
running). Masses have 0.1 kg resolution. `total_kg` is the ramp weight;
`tow_kg` / `law_kg` are `null` without taxi / trip fuel. `limits` are the
effective limits (7.6); `exceeded` refers to the target load (`MZFW`,
`MTOW`, `MLW`, `SEATS`).

Event codes (M1): `LOADING_STARTED`, `LOADING_COMPLETE`, `LOADING_ABORTED`,
`UNLOADING_STARTED`, `UNLOADING_COMPLETE`, `UNLOADING_ABORTED`,
`BOARDING_COMPLETE`, `DEBOARDING_COMPLETE`, `CARGO_LOADED`,
`CARGO_UNLOADED`, `FUELLING_COMPLETE`, `DEFUELLING_COMPLETE`, `OP_BLOCKED`,
`DEPARTED`, `ARRIVED`, `LIMIT_SEATS`, `LIMIT_FUEL`, `LIMIT_HOLD`,
`LIMIT_MZFW`, `LIMIT_MTOW`, `LIMIT_MLW`, `CHOCKS_ON`, `CHOCKS_OFF`,
`CHOCKS_WAIT_BRAKE`,
`GPU_CONNECTED`, `GPU_DISCONNECTED`, `GROUND_REMOVED`,
`READY_FOR_DEPARTURE`, `COMMAND_FAILED`, `BRAKE_RELEASED` (8.3a),
`FUEL_SEAT_BELTS` (7.6), `JETWAY_DOCK`, `JETWAY_UNDOCK`, `JETWAY_NONE`,
`JETWAY_FAILED` (8.7), `PUSHBACK_*` (8.8.7).

`ops.*.warning` is a text for the crew while the operation continues
(today only `ops.fuel.warning = "seat belt signs on"`, 7.6), `null`
otherwise.

`ground.*_pending` is `"on"`/`"off"` while the ground crew is on its way;
`ext_pwr` is the cockpit switch (`null` = unknown); `deboard_in_s` counts
down to automatic deboarding (real seconds, `null` if not armed).
`jetway` is smartLoad's request (docked or docking), `jetway_status` what
the provider shows: `docked`, `moving`, `retracted`, `none` (no jetway at
the stand, openSAM) or `unknown` (no provider); `deboard_wait_jetway` is
true while automatic deboarding waits for the jetway (8.7).

Error codes: `bad_json`, `bad_message`, `hello_required`,
`protocol_unsupported`, `unknown_type`, `not_implemented`, `bad_value`,
`too_many_clients`, `aircraft_not_supported`, `no_loadsheet`,
`not_on_ground`, `aircraft_departed`, `busy_unloading`, `nothing_to_unload`,
`invalid_state`, `limit_exceeded`, `no_jetway`, `pushback_unavailable`,
`pushback_active`.

### 11.5 Loadsheet object

```json
{
  "source": "simbrief | manual",
  "pax": 138,
  "pax_weight_kg": 84,
  "bags": { "count": 125, "weight_kg": 15 },
  "cargo_kg": 1200,
  "block_fuel_kg": 7800,
  "fuel": { "taxi_kg": 200, "trip_kg": 2619 },
  "limits": { "mzfw_kg": 58500, "mtow_kg": 65119, "mlw_kg": 62500,
              "max_pax": 126 },
  "flight": { "callsign": "DLH2061", "airline": "DLH", "flight_number": "2061",
              "origin": "EDDH", "destination": "EDDM", "aircraft": "A319",
              "registration": "D-AXXX", "ofp_id": "..." },
  "plan": { "oew_kg": 40823, "zfw_kg": 51323, "tow_kg": 56628,
            "law_kg": 54009 }
}
```

Required: `pax` (0–999, whole number) and `block_fuel_kg` (0–500000).
Optional: `pax_weight_kg` (30–200, default from the options), `bags`
(`count` 0–2000 default `bags_per_pax` × pax, `weight_kg` 0–100 default from
the options), `cargo_kg` (freight without bags, 0–200000, default 0),
`source`, `fuel` (taxi + trip must not exceed block fuel), `limits` (used
as in 7.6), `flight` and `plan` (free objects up to 4 KiB, echoed back in the
state for display and the loadsheet).

M5 fields (optional): `distribution` (`even|front|rear|random|manual`),
`pax_zones` (pax per zone, must add up to `pax`; sets `manual`),
`hold_cargo_kg` (freight per hold, must add up to `cargo_kg` or sets it),
`doors` (pax door names to use), `door_rates` (`{"L1": 25}` boarding
pax/min per door for this flight; deboarding in the same ratio), `seed`
(0–999999: the same seed gives the same loading run). The loadsheet in the
state echoes them. `aircraft` also has `fuel_density_kg_l` (null =
unknown), `adapter_override`, door `boarding_rate`/`deboarding_rate` and
hold `rate_kg_min`.
`aircraft` lists `doors` (`{name, type, default}`), holds with `door` and
`station`, zones with `station`, and `capabilities.doors_controlled`;
`state` has `doors` (`[{name, open: 0..1|null, wanted}]`) and
`cg_mac_pct` (null if unknown).

### 11.6 Versioning

`protocol` is an integer. The plugin rejects clients with a higher major
protocol than it supports and tells the UI to update. New optional fields can
be added without changing the version; clients must ignore unknown fields.

---

## 12. Control window (UI)

### 12.1 General

- Small, always-on-top option, remembers size/position.
- Connection indicator (connected / connecting / plugin not found) and
  detected aircraft + adapter + profile status ("tested"/"untested"/"no
  profile").
- Works without connection: a loadsheet can be prepared and is sent as soon
  as the plugin is reachable.
- English UI texts in v1; strings kept translatable (Qt `tr()`).
- Numbers always in English format ("60,000 kg"), independent of the
  system locale, like the texts and the loadsheet.
- kg/lbs switch (kg default). All values are converted only for display.
- Event log (last events, warnings in colour).

### 12.2 Detail levels

The user selects the level in the menu; it can be changed at any time without
losing data.

**Layout (O-9, 2026-10-26):** header (connection, aircraft line), tabs
**Preparation** (SimBrief, loadsheet), **Load** (controls, Expert box,
ground services, progress – everything needed while operating on one
page), **Weights** (weights table with Plan/Target/Actual/Max, CG,
fuel in kg and litres, tanks, holds) and **Cabin & doors** (distribution,
pax per zone, freight per hold, doors), and the event log below (border
movable). Simple shows Preparation and Load, Standard adds Weights, Expert adds
Cabin & doors and the Expert box (single operations, seed) in the Load tab.
Settings that do not change every flight are in the **Options window**
(Settings → Options…, Ctrl+,) with the tabs Loading, Ground services
(labels say Flight start / Departure / Arrival), Other (sections SimBrief:
weights, bag split; Window: loadsheet, units, always on top) and
Diagnostics (adapter override, raw inputs, probe, export). The Plan column
shows a fetched SimBrief plan right away. The lists below say which level
shows a function; where it sits follows this layout.

**Simple**
- SimBrief Pilot ID + **Fetch**.
- Passengers, cargo (kg), block fuel (kg).
- **Start**, **Pause**, **Stop**, **Finish now**, **Deboard**, time factor
  selector.
- One progress bar per area (pax, cargo, fuel) and overall ETA.
- Chocks/GPU status with buttons **Place/Remove chocks** and
  **Connect/Disconnect GPU**; jetway status with **Dock/Undock jetway**
  (only when a provider exists, 8.7), each with a status dot.
- Pushback group (8.8.8): Better Pushback status with **Request
  pushback**, **Plan pushback**, **Cancel pushback**, or "Better Pushback
  not available".

**Standard** (adds, M2)
- Pax weight, bags (count, "auto" = bags per passenger), bag weight, taxi
  and trip fuel.
- Weights table: ZFW / TOW / LAW with columns Plan (SimBrief), Target,
  Actual, Max; values above a limit in red.
- Per-tank and per-hold progress.
- Loading options (sequence, fuel with pax on board, latest boarding start,
  fuel flow, pause fuelling with engines running, block above limits, empty
  aircraft when loaded, continue while paused, standard weights, bags per
  passenger) – stored in the plugin.
- Window options (SimBrief weights, bag split, show final loadsheet
  automatically) – stored in the UI settings.
- Ground services: **Ready for departure** button; options for every
  automatic rule and the deboarding delay. CG when available (M4/M5).

The **Loadsheet** button (and View → Loadsheet, Ctrl+L) is available on
every level once a loadsheet exists.

**Expert** (adds, M5)
- **Cabin:** distribution mode (Even, Front first, Rear first, Random,
  Manual) and per zone current/target pax; in Manual the pax per zone are
  entered and the total follows them.
- **Freight per hold:** "Set the freight per hold" with one field per hold
  (the cargo total follows); bags are always spread by smartLoad.
- **Doors:** a check box per pax door (default: the profile's default
  doors), the state of every door (open, opening, closing, closed,
  unknown); title says when the aircraft's doors are not controlled.
- The Standard weights box shows the CG (% MAC) when the aircraft provides
  it.

**Expert, M5b** (adds): Start boarding / Start cargo / Start fuelling
(single operations, also while others run), random seed, adapter override
(Automatic, Generic, ToLiss), fuel on board in kg and litres (profile
`fuel.density_kg_l`, default 0.80), raw phase inputs (on ground, GS,
engines, park brake + pressure, beacon), per-door boarding rate, the
loader of each hold (own bulk/ULD loader or shared). No-shows: not built
(decision 2026-10-25). Truck vs hydrant: not built. (Probe and profile
export are in the Options, M4.)

### 12.3 SimBrief

- API: `https://www.simbrief.com/api/xml.fetcher.php?userid=<id>&json=1`
  (or `username=<name>`, used when the entry is not all digits). Pilot ID is
  stored in the settings. Errors come as HTTP 400 with
  `fetch.status = "Error: ..."`.
- Fields used (verified against a real OFP, October 2026; all values are
  strings in the JSON):

| smartLoad | SimBrief JSON |
|---|---|
| Units | `params.units` (`kgs` / `lbs`) |
| Passengers | `weights.pax_count_actual` (fallback `weights.pax_count`) |
| Pax weight | `weights.pax_weight` |
| Bags | `weights.bag_count`, `weights.bag_weight` |
| Freight | `weights.freight_added` |
| Total cargo (check) | `weights.cargo` |
| Block / taxi / trip fuel | `fuel.plan_ramp`, `fuel.taxi`, `fuel.enroute_burn` |
| Planned weights | `weights.oew`, `weights.est_zfw`, `weights.est_tow`, `weights.est_ldw` |
| Limits | `weights.max_zfw`, `weights.max_tow` (regulated), `weights.max_ldw`, `aircraft.max_passengers` |
| Flight info | `atc.callsign`, `general.icao_airline`, `general.flight_number`, `origin.icao_code`, `destination.icao_code`, `aircraft.icao_code`, `aircraft.reg`, `params.request_id` |

- Values in lbs are converted to kg.
- Option "use SimBrief passenger/bag weights" (default on); otherwise the
  configured standard weights and bags per passenger are used.
- **Bag split** (option, default on): SimBrief often has `bag_count` 0 and a
  passenger weight that includes the bags (e.g. 100 kg). smartLoad then
  uses the standard passenger weight (84 kg) and `bags_per_pax` × pax bags
  carrying the rest (16 kg each), so the payload stays as planned but bags
  are loaded into the holds.
- The OFP values only fill the form; all fields stay editable.
- Warning if the SimBrief aircraft type does not match the loaded aircraft.
- Errors (no network, wrong ID, no OFP) are shown in the UI; nothing is sent
  to the plugin in that case.
- TLS (`smartload_ui/tls.py`, 2026-11-28): the system certificate store
  first (it holds locally added CAs). The PyInstaller build carries the
  build machine's OpenSSL, whose built-in paths (Ubuntu `/usr/lib/ssl`)
  are missing on e.g. Fedora or Arch, so no CA was loaded
  (`CERTIFICATE_VERIFY_FAILED`). If no system CA is found, the first
  existing common bundle (`/etc/ssl/certs/ca-certificates.crt`,
  `/etc/pki/tls/certs/ca-bundle.crt`, `/etc/ssl/ca-bundle.pem`, ...) is
  loaded, else `/etc/ssl/certs` plus the certifi bundle. certifi is only
  installed into the release build, not a runtime dependency.

### 12.4 UI settings

Stored in `~/.config/smartLoad/settings.json` (platform-specific directory on
Windows/macOS): plugin host/port, SimBrief ID, units, detail level, always
on top, window geometry, `use_simbrief_weights`, `split_simbrief_bags`,
`show_loadsheet_on_complete`, `close_with_sim` (12.6). Default weights live
in the plugin options.

Offline (O-14): the UI keeps the last `options` message in its settings
(`plugin_options`) and shows these values read-only with the note "Not
connected: last known values. Connect to X-Plane to change these options".
They become editable once the plugin sends its current options after
connecting. The Other tab is always enabled, Diagnostics only when
connected.

### 12.5 Loadsheet

Airline style (EDP/ACARS layout), monospace, copyable, in a separate
window. **PRELIMINARY** (planned load) before loading is complete,
**FINAL** (actual load) in `LOADED`/`DEPARTED`. Opens automatically on
`LOADING_COMPLETE` (option). Content: flight, route, registration, type,
date and time (UTC); load in compartments per hold; passengers per zone;
total traffic load; DOW; ZFW, take-off fuel, TOW, trip fuel, LAW with their
maximums; underload = min(MZFW + TOF, MTOW, MLW + trip) − TOW with the
limiting maximum marked `L`; pax/bag/freight counts, block and taxi fuel,
standard weights; a warning line if a limit is exceeded. Weights in kg or
lb as selected in the UI.

### 12.6 Start from X-Plane (O-6)

Decisions 2026-11-24 (user): the window can be started from X-Plane, by
hand and automatically; it is never started twice; when X-Plane quits it
stays open and shows "Not connected" by default, closing is an option.

- **By hand:** menu Plugins → smartLoad → Start control window, or the
  command `smartLoad/start_ui` (key/joystick). It always starts a
  program; if a window is already open, the new one raises it and exits.
- **Automatically:** option `ui.auto_start` (plugin, default off; Options
  → Other → "Start this window with each flight"). 5 s after a flight is
  loaded (`XPLM_MSG_PLANE_LOADED` / `AIRPORT_LOADED`; the first loop
  after loading counts at most 0.5 s), unless a window started by the
  plugin still runs or any client is connected – a window that is open
  gets 5 s to reconnect.
- **Program:** the bundled app `ui/smartLoad-UI[.exe]` or
  `ui/smartLoad-UI.app/Contents/MacOS/smartLoad-UI`, started with
  `--host 127.0.0.1 --port <plugin port>`. `ui.command` in
  `smartLoad.json` replaces it (for the wheel, e.g. Intel Macs or
  `~/venv/bin/smartload-ui`): run with `/bin/sh -c` (Linux/macOS) or as
  a command line (Windows), without extra arguments. `ui.command` is
  **only read from the file**: `set_options` ignores it and `options`
  does not contain it – with `allow_lan` a client could otherwise run any
  program on the sim computer.
- **Clean start (Linux/macOS):** `posix_spawn` in its own process group,
  default signals, stdin `/dev/null`, stdout/stderr appended to
  `smartLoad-UI.log` (emptied when no started window runs). No file
  descriptors are inherited (Linux: close action for every entry of
  `/proc/self/fd`; macOS: `POSIX_SPAWN_CLOEXEC_DEFAULT`), so the window
  never keeps port 52525 or X-Plane's Web API port open; our own sockets
  are close-on-exec as well. The environment is passed without
  `LD_PRELOAD`, `LD_LIBRARY_PATH`, `DYLD_*` library paths, `PYTHONHOME`,
  `PYTHONPATH`, `QT_PLUGIN_PATH`, `QT_QPA_PLATFORM_PLUGIN_PATH` (Steam
  runtime and overlay would break the bundled Qt). A lost execute bit
  (some unzip tools) is set again. **Windows:** `CreateProcessW` without
  handle inheritance (sockets not inheritable either), no console window.
- **Tracking:** up to 4 started processes (reaped with `waitpid`; if
  X-Plane ignores `SIGCHLD`, `kill(pid, 0)`); they keep running when the
  plugin stops. Errors (app missing, not executable, wrong CPU) go to
  `smartLoad.log` with the hint to set `ui.command`.
- **Single instance (UI):** a local socket `smartLoad-UI-<user>`
  (`QLocalServer`, user access only). A second start sends `raise` and
  exits with 0; the first restores, raises and activates its window
  (window managers may refuse to activate). Socket files left by a crash
  are removed.
- **Closing:** UI option `close_with_sim` (Options → Other → Window →
  "Close when X-Plane quits", default off): on `bye` the window saves its
  settings and closes; otherwise it logs "X-Plane stopped smartLoad" and
  keeps trying to reconnect.
- macOS: the apps are not signed; after unzipping a quarantined download
  Gatekeeper may block the start from X-Plane as well, see the user
  guide. smartLoad does not remove the quarantine flag by itself.

---

## 13. Configuration (plugin)

`Resources/plugins/smartLoad/smartLoad.json` (created with defaults):

```json
{
  "port": 52525,
  "allow_lan": false,
  "state_push_hz": 2,
  "log_level": "info",
  "continue_when_paused": false,
  "auto": {
    "arrival_chocks": true,
    "arrival_gpu": true,
    "auto_deboard": true,
    "deboard_delay_s": 60,
    "arrival_debounce_s": 10,
    "departure_gpu": true,
    "departure_chocks": true,
    "remove_on_beacon": true,
    "loaded_chocks_release_brake": true,
    "session_start_ground_services": true,
    "arrival_jetway": true,
    "departure_jetway": true,
    "pushback": true,
    "pushback_planner": false
  },
  "loading": {
    "sequence": "realistic",
    "fuel_with_pax": true,
    "unload_parallel": true,
    "pause_fuel_engines_running": true,
    "fuel_overfill": true,
    "block_above_limits": false,
    "boarding_delay_min": 10,
    "fuel_rate_kg_min": 600,
    "empty_payload_on_load": true,
    "default_pax_weight_kg": 84,
    "default_bag_weight_kg": 15,
    "bags_per_pax": 1.0
  },
  "ui": {
    "auto_start": false,
    "command": ""
  }
}
```

`ui` = start of the control window (12.6); `command` is only read from
this file.

`sequence`: `realistic` (7.1) or `parallel`. `auto` = ground services
(section 8). The UI changes both sections with `set_options`; `options`
contains `loading`, `auto` and `continue_when_paused`.

Options set from the UI (`set_options`) are saved here, so the plugin keeps
them across sessions even without the UI.

---

## 14. Future extensions (not v1, but keep possible)

- 3D objects (fuel truck, belt loaders, stairs, passengers) via XPLM instancing.
- Sounds / cabin announcements.
- Integration with the original Stairport SAM plugin
  if it ever gets a docking interface (8.7).
- Web UI served by the plugin (same protocol over WebSocket) for tablets.
- Saving/restoring state across sim restarts.
- Catering, water, lavatory service as additional turnaround operations.
- Translations (German first).

---

## 15. Repository layout

```
smartLoad/
├── docs/
│   └── SPEC.md
├── plugin/
│   ├── CMakeLists.txt
│   ├── src/              (C sources, one file per module from 5.2)
│   ├── tests/            (unit tests with mock sim_io)
│   └── third_party/
│       ├── XPSDK/
│       └── cjson/
├── ui/
│   ├── pyproject.toml
│   ├── smartload_ui/     (Python package)
│   └── tests/
├── profiles/             (shipped aircraft profiles, *.json)
├── LICENSE               (GPL-3.0)
└── README.md
```

---

## 16. Quality and testing

### 16.1 Without X-Plane (now, in CI)

- C unit tests for engine, state machine, ground rules, profile parsing and
  protocol, using the mock `sim_io` (simulated time, scripted phase inputs).
- Python tests for SimBrief parsing (with stored sample OFP JSON), unit
  conversion and protocol client.
- **Dev host** (`plugin/build/smartload_devhost`): the real plugin core with
  a mock simulator. Commands on stdin change the simulated aircraft
  (`depart`, `arrive`, `gs 5`, `engines 1`, `fuel 2000`, ...). The UI tests
  use it for end-to-end tests.
- A small **fake plugin server** in Python (`ui/tools/fake_plugin.py`)
  covering the handshake only (no C build needed).
- Build check: plugin compiles warning-free (`-Wall -Wextra -Wpedantic`),
  tests also run with AddressSanitizer/UBSan.
- Python: PEP 8 checked with flake8.

### 16.3 Continuous integration

`.github/workflows/ci.yml` (added 2026-10-25, job `linux`, ubuntu-24.04):
configure (SDK download, cached), build plugin + tests + dev host,
`ctest`; second build with ASan/UBSan; Python 3.12, Qt system libraries,
`pip install -e ui[dev]`, flake8 (UI and `scripts/sim`), pytest
(offscreen, end-to-end against the dev host); the installed
`smartLoad/` folder (lin_x64 + profiles) is uploaded as artifact.
Triggers: pull requests, manual, and the release workflow (every push to
`main` and `stage`). Also runs the release script tests
(`scripts/release/tests`).

Job `windows` (windows-2022, MSVC): builds `win_x64/smartLoad.xpl`
(links `XPLM_64.lib`, Winsock); the unit tests and the dev host use POSIX
and are not built on Windows yet. Job `macos` (macos-15; macos-14 was retired by GitHub in 2026-11): universal
`mac_x64/smartLoad.xpl` (x86_64 + arm64) and the C tests. Both upload the
plugin folder as artifact. The Windows/macOS code was written without a
local compiler (2026-10-25): the first CI run is its first build.

Every CI build also checks that `VERSION` and the UI's `__version__`
agree (`scripts/release/check_version.py`). CI can be called by other
workflows (`workflow_call`).

**Release** (`.github/workflows/release.yml`; 2026-10-27, M6; branches
and depot 2026-11-28): procedure in `docs/RELEASING.md`.

- **Branches** (decision 2026-11-28): `stage` = betas `X.Y.ZbN` (PEP 440,
  so the wheel takes them as they are; CMake uses the numbers only),
  every push → **pre-release** `vX.Y.ZbN` + depot channel Beta. `main` =
  releases `X.Y.Z`, only by pull request from `stage` (exception: the
  first one, 0.2.0) → **release** `vX.Y.Z` (latest) + depots Release and
  Beta. Published at once (no draft).
- **Version guard:** a release needs a version without tag. A tag on the
  same commit = already released (e.g. `main` merged back into `stage`),
  nothing happens; a tag on another commit fails ("raise VERSION");
  `check_version.py --branch` checks beta ↔ stage, release ↔ main.
  "[no release]" in the first line of the commit message: CI only.
- **Jobs:** full CI; control window as PyInstaller apps (Linux x64,
  Windows x64, macOS arm64; pruned, 5.6; Linux started offscreen as a
  check) and as wheel/sdist; one zip per OS (`smartLoad-V-linux-x64.zip`,
  `-windows-x64.zip`, `-macos.zip`) with the plugin for that OS, the app
  in `smartLoad/ui/` and `skunkcrafts_updater.cfg`; checksums; text from
  `CHANGELOG.md`; then the depot (5.6) on GitHub Pages (environment
  `github-pages`, which must allow the branches `main` and `stage`).
- **By hand:** builds everything without a release (artifact
  `release-preview-…`); with `rebuild_depot` it only republishes the
  depot from the existing releases.

### 16.2 Test session with X-Plane (later)

Summary (the detailed checklist is `docs/TESTPLAN.md`):
1. Plugin loads, appears in Plugin Admin, no errors in `Log.txt`.
2. UI connects, shows aircraft and adapter.
3. Dataref probe on ToLiss A319 and A346 → confirm/correct all candidates
   from 9.2, update profiles.
4. Generic aircraft (e.g. default Laminar A330, 737, Cessna) → fuel and
   payload change correctly, CG plausible.
5. Real-time boarding/fuelling/cargo with all time factors.
6. Arrival rule → chocks + GPU + auto-deboard.
7. Departure rules → GPU off via EXT PWR, chocks off via parking brake,
   both off via beacon and via UI buttons.
8. External change detection (ToLiss ISCS, XP W&B dialog).
9. UI closed during loading → loading continues; reconnect works.
10. Aircraft change / sim restart → no crash, clean state.

---

## 17. Milestones

| # | Content | Status |
|---|---|---|
| M0 | Repo skeleton, CMake build, plugin loads/unloads, logging, TCP server with `hello`/`welcome`, Python UI connects. Fake plugin server. | done |
| M1 | Generic adapter, loading engine (pax/cargo/fuel), state machine (incl. departure/arrival detection), time factor, Simple view. | done |
| M2 | SimBrief import, Standard view, final loadsheet, limits. | done |
| M3 | Ground services (chocks/GPU, auto-deboard), commands, published datarefs. | done |
| M4 | ToLiss adapter + A319/A346 profiles, profiles in general, dataref probe, profile export. | done (sim-verified 2026-10-25) |
| M5 | Expert view (zones, holds, doors), doors control, distribution modes, payload stations, CG, external change detection. | done (sim-verified on the ToLiss A319, 2026-10-25) |
| M5b | Expert extras: bulk/ULD rates, per-door rates, fuel density/litres, single operations, seed, adapter override, raw phase inputs (no-shows dropped). | done (unit/e2e tests) |
| T1 | **Test session with X-Plane** (Linux), fix datarefs and tuning. | done 2026-10-25 (TESTPLAN results) |
| M6 | Windows and macOS builds, CI, packaging, README/user guide, first public release (GPL). | CI green on Linux, Windows, macOS; release workflow and packaging done 2026-10-27 (0.1.0 not tagged yet); Windows/macOS builds not yet tested in X-Plane |
| M7 | Jetway control (8.7): X-Plane 12 jetways and openSAM, automatic rules, UI row and options. | written 2026-11-22, merged to `main` 2026-11-27 (unit/e2e tests), sim check open (O-18) |
| M9 | Updates with the SkunkCrafts Updater (5.6), release branches `stage`/`main`, user profiles in `profiles/user/`, smaller control window. | written 2026-11-28 (tests for the release scripts), first release 0.2.0; check with the real updater open (O-20) |
| M8 | Better Pushback control (8.8, O-15): status, plan/cancel, automatic truck call and disconnect, UI group, option; parking brake released at flight start (8.5). | written 2026-11-24, merged to `main` 2026-11-27 (unit/e2e tests), sim check open (O-19) |

---

## 18. Open points

| # | Topic | Note |
|---|---|---|
| O-1 | ToLiss datarefs/commands | Verified (9.2): loading datarefs are writable and applied by `SetWeightAndCG`. Open: step size / rate for gradual loading, EXT PWR latch timing. |
| O-2 | XP12 payload stations | Exact dataref names and writability to be verified. |
| O-3 | XP12 default chocks/GPU | Solved: XP12 ground services (8.6). Still to check: aircraft where the GPU cart cannot be called (`sim/cockpit2/electrical/GPU_can_be_called_for` = 0). |
| O-4 | Chocks removal rule | Parking brake transition + beacon rule (8.3) to be checked in practice. |
| O-5 | CG / %MAC | ToLiss: `AirbusFBW/CGLocationPercent`, sent as `cg_mac_pct` in the state (M5). Generic: open – needs LEMAC and MAC length in X-Plane coordinates (`acf_cgZ_original` + `cgz_ref_to_default`), which profile authors can hardly provide. |
| O-6 | Start of UI from plugin | Done 2026-11-24 (12.6): menu item, command `smartLoad/start_ui`, option "start with each flight", single instance, `bye` + option to close with X-Plane. **To verify in the sim** (Linux via Steam, Windows, macOS). |
| O-7 | UI packaging | Done 2026-10-27: PyInstaller apps (Linux, Windows, macOS arm64, unsigned) and wheel. 2026-11-24: one zip per OS with plugin and window (5.1). 2026-11-28: unused Qt parts and Linux library symlinks removed (5.6). Open: signing/notarising, Intel Mac app. |
| O-8 | Generic datarefs | All names in 8.1 and 9.3 (incl. `acf_tank_X`, `ENGN_running`) to be verified in T1. |
| O-9 | UI layout | Done 2026-10-26: tabs + Options window (12.2). |
| O-10 | Always on top under Wayland (v1.1) | KWin ignores Qt's stay-on-top hint for Wayland windows (tested 2026-10-26, KDE Plasma): the option has no effect there. Workarounds today: KDE "Keep Above Others" (Alt+F3) / window rule, or `QT_QPA_PLATFORM=xcb`. Works on X11, Windows, macOS (to verify). |
| O-11 | Fuelling with passengers on board | Done 2026-10-27 (7.6): warning, fuelling continues. ToLiss `AirbusFBW/SeatBeltSignsOn` (from the dump); generic `sim/cockpit2/switches/fasten_seat_belts` (fallback `sim/cockpit/switches/fasten_seat_belts`, AUTO counts as on) – **to verify in the sim**. |
| O-12 | Chocks and parking brake when loaded | Done 2026-10-27 (8.3a). ToLiss command `toliss_airbus/park_brake_release` and the generic parking brake write **to verify in the sim**. |
| O-13 | Ground service option labels | Done 2026-10-27: "Arrival: set chocks / GPU after engine shutdown". |
| O-14 | Options without a connection | Done 2026-10-27 (12.4): plugin options read-only with the last known values ("Connect to X-Plane to change these options"); Other tab always enabled; Diagnostics only when connected. |
| O-15 | Better Pushback integration (planned for v1.1) | Decision 2026-10-26: integration **without code** – through Better Pushback's X-Plane commands/datarefs only (check them when it is implemented); planned for v1.1 as it is the simpler way. Integrate pushback (e.g. start pushback after departure clearance / ready for departure). License: Better Pushback is CDDL 1.0, generally considered GPL-incompatible, so no code copying into the GPL plugin; integration through its X-Plane commands/datarefs avoids the question. Dual licensing (GPL + CDDL) would be a decision of the author. 2026-11-24: interface read from the BP source, spec 8.8 (M8), decisions 8.8.9. |
| O-16 | Status dots for chocks, GPU and doors | Done 2026-10-27: green = placed / connected / open, orange = being placed or removed / door moving, grey = not set (Load tab: chocks, GPU; Cabin & doors tab: each door). |
| O-17 | Boarding start from the SimBrief off-block time (user, 2026-10-26, v1.1) | Use the planned off-block time from the SimBrief OFP (`times/sched_out`) to suggest when to start boarding, based on the expected loading duration (pax, doors, rates, fuelling, sequence). Optional: start boarding automatically at that time so loading completes on time. Decided 2026-10-26: time reference is an option (real time / sim time, default real time); the reserve between loading complete and off-block is an option, default 10 min (real operations: boarding complete about STD −10 min, final loadsheet, doors closed about STD −5 min, then pushback). |
| O-19 | Better Pushback sim check (8.8) | To verify in the sim: plugin signature and datarefs as read from the source; `bp/anim/lift` = 1 when lifted and `bp/anim/clear_signal` ±1 with the pin; `bp/connected` timing; `BetterPushback/disconnect` closes BP's Disconnect/Reconnect buttons; planner from `start_planner` and the automatic planner when no route was drawn; ToLiss A319/A346 parking brake read by BP; parking brake release at flight start (ToLiss command right after loading the flight). |
| O-18 | Jetway sim check (8.7) | To verify in the sim: `sim/ground_ops/jetway` docks/retracts the stand's jetways as assumed, how long the motion takes (assumed 45 s), whether it needs a door open and what happens at stands without a jetway; X-Plane's own jetways at flight start (retracted?); openSAM status values during docking, timing of `opensam/jetway/status`, multi-door docking (L1 + L2) and the `JETWAY_NONE` / `JETWAY_FAILED` timeouts. |
| O-20 | SkunkCrafts Updater check (5.6) | To verify with the real client (4.2.x) on Linux and Windows: a fresh 0.2.0 install from the zip shows "up to date"; a changed file shows "repair"; channel drop-down Release / Beta; a beta update and the way back to Release; files removed in a new version deleted (blacklist); `smartLoad.json`, logs, `profiles/user/`, `exports/` untouched; update while X-Plane runs (Windows `.skuold`), control window starts after an update (execute bit on Linux). |
