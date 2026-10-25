# smartLoad – Test plan (X-Plane, Linux)

Status of the code: milestones M0–M3 (generic adapter only). Nothing has run
inside X-Plane yet. Go through the parts in order; each one builds on the
previous one. Note results directly in this file (✅ / ❌ + remark) or in an
issue.

## 0. Preparation

1. Build and install:
   ```sh
   scripts/install_linux.sh "/path/to/X-Plane 12"
   ```
2. Install the UI once:
   ```sh
   cd ui
   python3 -m venv .venv && . .venv/bin/activate
   pip install -e ".[dev]"
   ```
3. Recommended: install **DataRefTool** (X-Plane plugin) for checking
   datarefs.
4. Files to look at when something fails:
   - `X-Plane 12/Log.txt` – lines starting with `smartLoad:`
   - `X-Plane 12/Resources/plugins/smartLoad/smartLoad.log`
   - `X-Plane 12/Resources/plugins/smartLoad/smartLoad.json` (options)

> **Do not use the ToLiss yet for loading.** Until the ToLiss adapter (M4)
> exists, smartLoad treats it as a generic aircraft and writes the standard
> X-Plane weight datarefs, which ToLiss manages itself. Start with a Laminar
> aircraft (A330, 737, …). Part 6 checks the ToLiss read-only.

## 1. Plugin loads (Laminar aircraft, cold & dark at a gate)

| # | Check | Expected |
|---|---|---|
| 1.1 | Plugins → Plugin Admin | smartLoad 0.1.0 listed and enabled |
| 1.2 | `Log.txt` | `smartLoad: [INFO] version ... starting`, `net: listening on 127.0.0.1:52525`, no `[ERROR]` |
| 1.3 | `smartLoad.log` | aircraft line, `generic: OEW ..., MTOW ..., N tank(s)` and one line per tank with plausible names (Left/Center/Right) and capacities |
| 1.4 | `generic: ... not found` warnings | none, otherwise note the dataref names (→ O-8) |
| 1.5 | Plugins → smartLoad menu | 7 command items + Reload aircraft |
| 1.6 | Settings → Keyboard, search "smartLoad" | 7 commands bindable |
| 1.7 | DataRefTool, search `smartLoad/` | 8 datarefs, `smartLoad/state` = 0, `chocks` = 1, `gpu` = 1 |

## 2. Control window

| # | Check | Expected |
|---|---|---|
| 2.1 | `smartload-ui` | green dot, "Connected to smartLoad 0.1.0 (X-Plane <version>)" |
| 2.2 | Aircraft line | name and ICAO of the aircraft, "generic adapter" |
| 2.3 | Close/restart X-Plane while the UI runs | UI shows "Looking for the plugin", reconnects |
| 2.4 | Change aircraft | UI shows the new aircraft |

## 3. Loading (generic)

| # | Check | Expected |
|---|---|---|
| 3.1 | X-Plane weight & balance window before start | payload 0 (emptied at load), fuel unchanged |
| 3.2 | Enter pax/cargo/fuel, Speed 1×, **Start loading** | fuel and cargo start, boarding at the latest after 10 min |
| 3.3 | Weight & balance window during loading | payload and fuel rise step by step |
| 3.4 | Tank sequence | wing tanks first, center tank only when wings are full |
| 3.5 | Speed 10× / Instant / Finish now | faster / immediate |
| 3.6 | Pause / Resume / Stop | behave as labelled |
| 3.7 | X-Plane paused (P) | loading stops, UI shows "simulator paused" |
| 3.8 | Final fuel | slightly above the order (max. +250 kg) |
| 3.9 | Loadsheet window | opens when complete, values match the W&B window |
| 3.10 | SimBrief Fetch (Pilot ID) | form filled, flight shown, limits in Standard view |
| 3.11 | Engine running during fuelling | fuel pauses ("engines running") |
| 3.12 | Taxi a few metres during loading | everything pauses ("aircraft moving") |

## 4. Ground services and phases

| # | Check | Expected |
|---|---|---|
| 4.1 | After loading: EXT PWR / GPU switch off in the cockpit | GPU removed after 5–15 s (generic: `sim/cockpit/electrical/gpu_on`) |
| 4.2 | Parking brake release, set again | chocks removed after 10–30 s |
| 4.3 | Beacon on (fresh turnaround) | chocks and GPU removed after 5–15 s |
| 4.4 | Engine start | state DEPARTED |
| 4.5 | Fly a short circuit, park: brake set, engines off, beacon off | after 10 s ARRIVED, chocks 10–30 s later, GPU 20–60 s after that |
| 4.6 | 60 s after arrival | deboarding starts by itself, ends in IDLE with payload 0 |
| 4.7 | Buttons Remove chocks / Disconnect GPU | immediate |
| 4.8 | Key binding for `smartLoad/chocks_toggle` | toggles chocks |
| 4.9 | Does the aircraft show the GPU? | note: generic `gpu_on` effect visible / not visible |

## 5. Robustness

| # | Check | Expected |
|---|---|---|
| 5.1 | UI closed during loading | loading continues; UI reconnects and shows progress |
| 5.2 | Two UI windows at once | both update |
| 5.3 | Plugin Admin: disable / enable smartLoad | no crash, UI reconnects |
| 5.4 | Reload aircraft (menu) | clean state, payload emptied |
| 5.5 | Quit X-Plane | no crash, `smartLoad: [INFO] stopped` in Log.txt |

## 6. ToLiss A319 / A346 – read-only check (prepares M4)

Do **not** press Start with the ToLiss. Instead, in DataRefTool, search and
note name, type, writable and value for:

| Purpose | Candidate (spec 9.2) | Found name / remarks |
|---|---|---|
| Passenger count | `AirbusFBW/NoPax` | |
| Passenger distribution | `AirbusFBW/PaxDistrib` | |
| Forward / aft cargo | `AirbusFBW/FwdCargo`, `AirbusFBW/AftCargo` | |
| Fuel on board target | `AirbusFBW/WriteFOB` | |
| Apply weights | command `AirbusFBW/SetWeightAndCG` | |
| Chocks | `AirbusFBW/Chocks` | |
| GPU available | `AirbusFBW/EnableExternalPower` | |
| EXT PWR pushbutton | `AirbusFBW/ElecOHPArray[?]` | |
| ZFW / ZFWCG / GWCG | ? | |
| Parking brake | ? (ToLiss may not use the default dataref) | |

Also note what changes in which datarefs when you use the ToLiss loading
dialog (ISCS / MCDU INIT B / tablet) to set passengers, cargo and fuel, and
when you place chocks / connect the GPU there. An export of the
`AirbusFBW/` and `toliss_airbus/` datarefs (DataRefTool can export) is the
most useful input for M4.

## Results

### Session 1 – 2026-10-25, X-Plane 12.4.3, Laminar A330-300 at EDDH gate 06

Driven partly without the GUI: X-Plane's Web API (`localhost:8086/api/v3`,
`POST /flight` to start a flight, dataref and command endpoints) and the
smartLoad protocol.

| # | Result |
|---|---|
| 1.2 | ✅ starts, listens on 52525. The first setup at plugin enable sees no aircraft (OEW 0, 0 tanks) – harmless, the real setup follows. |
| 1.3 | ✅ A333, OEW 129400, MTOW 242000, 6 tanks (Left, Center, Right, Left 2, Right 2, Center 2; "Center 2" is probably the trim tank). |
| 1.4 | ❌→✅ `sim/cockpit2/controls/parking_brake_ratio` is marked "replaced" in 12.4; now `sim/flightmodel/controls/parkbrake`. |
| – | ❌→✅ Gate start ended in `ARRIVED` (state taken before X-Plane placed the aircraft), and a new flight with the same aircraft did not reset the turnaround (no `PLANE_LOADED`). Setup now runs 3 s after `PLANE_LOADED`/`AIRPORT_LOADED`; gate start → `IDLE`, payload 0, fuel kept. |
| – | The plugin does not answer while X-Plane is in the main menu (no flight loop); clients connect but get `welcome` only once a flight runs. |
| 3.2–3.4 | ✅ (via protocol, 10×) payload and fuel rise, X-Plane weights match, wing + outer tanks first, center tanks last. |
| 3.5 | ✅ Instant: 250 pax, 250 bags, 4000 kg cargo → `m_fixed` 28750; fuel 80079 for 80000 ordered (3.8 ✅). |
| 4.x | ❌ Generic GPU: the A330 resets `sim/cockpit/electrical/gpu_on` (it is its EXT PWR contactor). X-Plane 12 has native, visible ground services: `sim/flight_controls/install_chocks`/`remove_chocks` (→ `sim/flightmodel2/gear/is_chocked[]`, chocks visible) and `sim/ground_ops/toggle_gpu_request` (GPU cart drives up, `GPU_generator_volts` 115 after ~1 min, A330 "EXT A AVAIL"). Answers O-3. |
| 5.5 | ✅ quit: `smartLoad: [INFO] stopped`. |
