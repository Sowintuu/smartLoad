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

### Start from X-Plane and the OS zips (O-6, 2026-11-24, SPEC 12.6)

With a release build (or the `release-preview` artifact): X-Plane started
via Steam as usual.

| # | Check | Expected |
|---|---|---|
| 2.5 | Keep `smartLoad.json`, delete `plugins/smartLoad`, unpack `smartLoad-0.1.0-linux-x64.zip` into `plugins/` | `smartLoad/` with `lin_x64/`, `ui/`, `profiles/`, docs; plugin loads, no errors in `Log.txt` |
| 2.6 | Plugins → smartLoad → **Start control window** | first menu item; window opens and connects; `smartLoad.log`: `ui: control window started (by hand)`; `smartLoad-UI.log` without errors (Steam runtime!) |
| 2.7 | Same again, window open (also minimized) | no second window; the open one comes to the front (KDE Wayland may only highlight it in the task bar) |
| 2.8 | Settings → Keyboard: `smartLoad/start_ui` | "Start control window", works like the menu |
| 2.9 | Options → Other → "Start this window with each flight" on; close the window; load a new flight | window opens ~5 s after the flight is loaded; with the window open no second one |
| 2.10 | Quit X-Plane with the window open (option "Close when X-Plane quits" off) | window stays, log "X-Plane stopped smartLoad", "Looking for the plugin"; then `ss -tlnp \| grep -E '8086\|52525'` shows nothing (the window holds no X-Plane port); X-Plane starts again with Web API |
| 2.11 | Option "Close when X-Plane quits" on, quit X-Plane | window closes |
| 2.12 | X-Plane stopped: `"ui": {"command": "<repo>/ui/.venv/bin/smartload-ui"}` in `smartLoad.json`, start X-Plane, Start control window | the development window starts |
| 2.13 | Unpack the zip with a tool that loses file modes (e.g. `python3 -m zipfile -e`) | window starts anyway (`ui: made ... executable`) |
| 2.14 | Windows zip (if available) | as 2.5–2.11, SmartScreen asks once |
| 2.15 | macOS zip on Apple silicon (if available) | as 2.5–2.11; Gatekeeper: right-click → Open once or `xattr -dr com.apple.quarantine` (user guide) |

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

## 7. Small items O-11, O-12, O-14, O-16 (2026-10-27)

| # | Check | Expected |
|---|---|---|
| 7.1 | Dataref probe on a Laminar aircraft | `sim/cockpit2/switches/fasten_seat_belts` found (else note the right name, O-11) |
| 7.2 | Generic: seat belt switch OFF / AUTO / ON, value in DataRefTool | 0 / 1 / 2 (AUTO and ON count as "on") |
| 7.3 | ToLiss A319: pax on board, add fuel, seat belt signs ON | log "switch the seat belt signs off" once, fuel row "Seat belt signs on!", fuelling continues |
| 7.4 | Same, signs OFF | warning gone |
| 7.5 | ToLiss A319: loading complete, chocks in place | parking brake lever moves to OFF (command `toliss_airbus/park_brake_release`), log "parking brake released", aircraft does not roll |
| 7.6 | Laminar A330: same | X-Plane parking brake released, aircraft stays on the chocks |
| 7.7 | Set the parking brake again | chocks removed after 10–30 s |
| 7.8 | Quit X-Plane, open the window | Options show the last values greyed out with the note; Other tab usable |
| 7.9 | Dots | chocks/GPU/doors green when set, orange while moving, grey otherwise |

## 8. Jetways (M7, 2026-11-22, branch `feature/jetways`)

Without openSAM first, then with openSAM. Log lines `jetway: native` /
`jetway: opensam` show the provider.

| # | Check | Expected |
|---|---|---|
| 8.1 | Start at a gate with a jetway (e.g. EDDH), engines off | jetway docks at once (X-Plane: toggle sent once); label "Jetway docking..." then "Jetway docked" after ~45 s. Note the real duration |
| 8.2 | X-Plane at flight start | jetways retracted before smartLoad docks them? (else the toggle retracts them: note) |
| 8.3 | Load (boarding) while the jetway moves | pax "waiting for jetway", L1 stays closed until docked |
| 8.4 | Loading complete, doors closed | jetway retracts 1–2 min after the pax doors are closed |
| 8.5 | **Undock jetway** / **Dock jetway** buttons and `smartLoad/jetway_toggle` | jetway moves, label and dot follow |
| 8.6 | Does `sim/ground_ops/jetway` need an open door / work at a stand without a jetway? | note |
| 8.7 | Beacon on with jetway docked | retracted after 5–15 s |
| 8.8 | Arrival at a gate | jetway docks 30–90 s after the arrival rule; deboarding waits ("deboarding once the jetway is docked"), starts when docked |
| 8.9 | openSAM installed: same flight | provider opensam, `opensam/jetway/status` values during docking (DataRefTool), label follows openSAM |
| 8.10 | openSAM: dock/undock from openSAM's own menu | smartLoad takes it over (label, button) |
| 8.11 | openSAM: remote stand without a jetway | after 20 s "No jetway at this stand" in the log, deboarding starts |
| 8.12 | Wide-body with two jetways (A330/A346, L1 + L2) | both docked? which doors? |

## 9. Better Pushback (M8, 2026-11-24, branch `feature/better-pushback`)

Better Pushback installed. Log line `pushback: Better Pushback found`.
DataRefTool on `bp/started`, `bp/connected`, `bp/op_complete`,
`bp/plan_complete`, `bp/anim/lift`, `bp/anim/clear_signal`.

Changed 2026-11-28 (SPEC 8.8.4, late plan): the truck is called
automatically with `BetterPushback/connect_first` and the route is drawn
once it is connected. Rows 9.3, 9.5, 9.10 and 9.14 changed, 9.16–9.20
new.

| # | Check | Expected |
|---|---|---|
| 9.1 | Flight start at a gate (generic and ToLiss) | chocks in place, parking brake released (event "Chocks in place, parking brake released"; ToLiss lever OFF) |
| 9.2 | Without Better Pushback (disabled in the Plugin Admin) | Pushback group: "Better Pushback not available"; enabled again → found within 5 s |
| 9.3 | During boarding | Status "Waiting for: loading, chocks, GPU, jetway, parking brake"; **Plan pushback** and **Request pushback** disabled |
| 9.4 | Loading complete, EXT PWR off, brake set, jetway retracting | truck called only after all of them; status "Truck driving up". Note how long after the jetway starts retracting |
| 9.5 | Truck at the nose | connects at once (brake set); "Connecting" then "Connected – Plan pushback once cleared by ATC": check `bp/anim/lift` 0 → 1, `bp/plan_complete` 0; BP does not open its planner by itself |
| 9.6 | **Place chocks** while the truck is there | refused ("Not while the pushback truck is called") |
| 9.7 | Release the parking brake | BP pushes; "Pushback in progress"; smartLoad did not touch the brake |
| 9.8 | End of the route | "Pushback finished – set the parking brake"; smartLoad does not set it. Set it → "Disconnecting", BP's Disconnect/Reconnect buttons close by themselves |
| 9.9 | Pin | "Released – pin shown on the left/right" (side matches the driver); truck drives away, status stays "Released" |
| 9.10 | **Plan pushback** in "waiting for the route" | BP planner opens (via `BetterPushback/start`); close it without a route → still waiting, **Plan pushback** opens it again; draw a route and close → `bp/plan_complete` 1, "Connected – release the parking brake…" |
| 9.11 | **Cancel pushback** while driving up / while pushing | truck disappears / BP stops and disconnects as usual |
| 9.12 | Pushback started from BP's own menu | status shown "(started in Better Pushback)"; smartLoad sends no disconnect |
| 9.13 | After the pushback: engines off, beacon off, brake set for > 10 s | no arrival (no chocks, no jetway); after engine start and shutdown the arrival rule works again |
| 9.14 | BP refuses (e.g. engines running before the call) | "Better Pushback did not start or stopped" after 10 s; not called again; **Request pushback** calls it again |
| 9.15 | Option "Departure: control Better Pushback" off | status "Better Pushback control off (Options)", BP works on its own |
| 9.16 | Release the parking brake while waiting for the route | nothing moves, status stays "Connected – Plan pushback…" (BP waits for the route) |
| 9.17 | Option "open the pushback planner when the truck is connected" on | planner opens once by itself when the nose wheel is lifted |
| 9.18 | **Cancel pushback** before the call (e.g. during boarding) | "No pushback for this flight…"; no truck when ready; **Request pushback** → truck called |
| 9.19 | **Cancel pushback** while waiting for the route | BP stops, disconnects and drives away; not called again |
| 9.20 | Planner while waiting: aircraft not stationary, or the planner already open when **Plan pushback** is pressed | BP refuses (spoken message) / BP closes its planner; note what happens |

## 10. SkunkCrafts Updater (M9, 2026-11-28, SPEC 5.6, O-20)

SkunkCrafts Updater 4.2.x installed, X-Plane closed unless noted. Fresh
install of the 0.2.0 zip (Linux, then Windows).

| # | Check | Expected |
|---|---|---|
| 10.1 | Updater after unpacking the zip | smartLoad listed (Resources/plugins), version 0.2.0, "up to date" |
| 10.2 | Change a file in `profiles/` | "repair"; Update restores it |
| 10.3 | Own files: `smartLoad.json` changed, `profiles/user/x.json`, `exports/`, logs | never "repair", unchanged after any update |
| 10.4 | Channel drop-down | **Release** and **Beta**; Release selected |
| 10.5 | Choose Beta with a newer beta published | "new version"; update installs it; plugin and window show the beta version; changelog tab shows the beta |
| 10.6 | Back to Release | the next update installs the release again |
| 10.7 | A file removed in a new version (e.g. in `ui/_internal`) | deleted by the update |
| 10.8 | Update while X-Plane runs | updater asks (update now / when X-Plane closes); Windows: in-use plugin renamed `.skuold`, gone after a later check |
| 10.9 | Start the window after an update (Linux) | starts (plugin sets the execute bit again) |
| 10.10 | macOS | plugin updated, `ui/` untouched |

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
| 4.x | ❌→✅ Generic GPU: the A330 resets `sim/cockpit/electrical/gpu_on` (it is its EXT PWR contactor). Now X-Plane 12's own ground services (SPEC 8.6): chocks via `install_chocks`/`remove_chocks` (visible), GPU cart via `toggle_gpu_request` (115 V after ~1 min, A330 "EXT A AVAIL"). Answers O-3. |
| 1.6, 1.7 | ✅ 7 commands, 8 datarefs (seen through the Web API). |
| 4.1 | ✅ A330 EXT PWR on, then off → GPU disconnected 8 s later, cart leaves. |
| 4.2 | ✅ brake release + set → chocks removed. ⚠ Cold & dark A330: brake accumulator pressure 0, the parking brake does not hold and the aircraft rolls off the gate once the chocks are gone. Now the chocks wait until the brake holds (SPEC 8.3, accumulator ≥ 0.5; 1.0 with engines running) – verified: `CHOCKS_WAIT_BRAKE`, chocks stay. |
| 4.3 | ✅ beacon on → GPU off after 7 s, chocks off after 12 s. |
| 4.4 | ✅ (rolling, see 4.2) → `DEPARTED`; engine start not tested. |
| 4.5, 4.6 | ✅ chocks placed in X-Plane taken over, `ARRIVED` 10 s after stopping, GPU requested, auto-deboarding → `IDLE`, payload 0 (time factor was instant). |
| 4.8 | ✅ `smartLoad/chocks_toggle` places the chocks. |
| 5.5 | ✅ quit: `smartLoad: [INFO] stopped`. |
| 6 | ✅ A319 and A346 loaded at EDDH (smartLoad automatic ground services off). Datarefs/commands dumped to `docs/toliss/`; results in SPEC 9.2. On the A346, writing `NoPax`/`FwdCargo`/`AftCargo`/`WriteFOB` + `SetWeightAndCG` works (O-1). |
| 2.1, 2.2 | ✅ (UI rendered offscreen) "Connected to smartLoad 0.1.0 (X-Plane 12.4.3)" – the version was shown as "12431" before, fixed; aircraft line "Airbus long range widebody twin (A333) · generic adapter". |
| 2.4 | ✅ new flight with the Laminar 737-800: UI shows "Aircraft: Boeing 737-800 (B738)", turnaround reset to `IDLE` with chocks and GPU. |
| 3.7 | ✅ X-Plane paused: loading stops, `sim_paused` true; continues after unpausing. |

### Session 2 – 2026-10-25, M4 ToLiss adapter

| # | Result |
|---|---|
| A319 | ✅ profile + ToLiss adapter chosen; DOW 40820 kg (= manual); 97 pax emptied at load; 10× loading: `NoPax`/cargo/FOB rise every 2 s; final `m_fixed` 16144.6 kg = expected; deboard → 0; EXT PWR index 3 verified; EXT PWR off → GPU removed (`EnableExternalPower` 0). `PaxDistrib` = aft share (0 → CG 12 %, 1 → 46 %). |
| A346 | ✅ HGW variant from sim MTOW 381018 kg; DOW 185500 kg (= manual OWE); fuel 1500 kg/min from profile; instant: `m_fixed` 64558.5 kg = expected, CG 25.4 %. |
| – | ❌→✅ MLW warning without trip fuel (landing weight was taken as TOW); now unknown → no MLW check. |
| – | Note: restarting X-Plane while the old process still holds port 8086 leaves the Web API off; wait for the process to end. |
| probe | ✅ protocol `probe` on the A319: 31 items, 0 missing (int arrays read); `export_profile` → `exports/a319.json`, valid. Menu items not clicked (no GUI access). |
| – | Restart note: closed Web API connections keep port 8086 in TIME_WAIT for ~60 s; X-Plane started earlier shows a "port unavailable" alert and runs without Web API. |

### Session 3 – 2026-10-25, M5 doors

| # | Result |
|---|---|
| doors | ✅ ToLiss A319: at load all door modes CLOSE (AUTO taken over); 10× loading: L1 + FWD/AFT cargo open, cargo waits until the doors are open, boarding via L1; doors close 1–3 sim min after the work. Door index 1 = R1 (seen by the user). |
| ext. change | ✅ ToLiss A319, 10× boarding, `NoPax` set to 80 via the Web API (as the ISCS would): `EXTERNAL_CHANGE` "(+3120 kg): loading paused", NoPax stays 80, resume boards the rest. ❌→✅ the take-over also re-read the holds (bags lost); now only the changed values are taken over. |
| CG | ✅ `cg_mac_pct` follows boarding ("front first" moves it forward: 30.1 → 26.1 %). |
| deboard | ✅ L1 + cargo doors open, pax wait for the door, L1 closes after the last passenger. Note: holds are unloaded mostly after the passengers (engine sequencing). |

### Session 4 – 2026-10-25 night, M5/M5b

| # | Result |
|---|---|
| A346 doors | ✅ 8 pax doors taken over; L1 + L2 (index 0 and 2) open for boarding: 300 pax in ~11 sim min (one door: ~80). The A346 has a third cargo door mode (bulk door, index 2), now in the profile. |
| A346 ULD | ✅ two ULD loaders: ~1000 kg/min freight. |
| generic doors | ✅ Laminar A330 with a temporary test profile: `sim/cockpit2/switches/door_open[i]` / `door_open_ratio[i]` open/close as configured (which physical door each index is was not checked; index 11 is open at a gate start). |
| stations | ✅ A330, test profile: zones → stations 0-2 (front first 90/100/10 pax = 7560/8400/840 kg), holds → 3/4 (5500 kg each); `m_fixed` = sum, no false external-change alarm. |
| smoke | ✅ after the review fixes (2026-10-26): A319 10× load with seed, Finish now, instant deboard; `m_fixed` 15644.6 kg as expected; no errors. Fuel 6972 kg for 7000 ordered: the ToLiss APU burned ~28 kg during the ~15 sim min of loading (fuel follows the sim when no fuelling runs). |

### Session 5 – 2026-10-26, with the user (UI, SimBrief, visual)

| # | Result |
|---|---|
| CI | ✅ all three jobs (Linux, Windows MSVC, macOS) green on the first run, ~2 min. |
| 2 | ✅ control window against the sim: connection, aircraft line with profile, Simple/Standard/Expert content as expected. Feedback: layout not intuitive → O-9. |
| 3.10 | ✅ SimBrief fetch (DLH2061 EDDH-EDDM, A319): form filled, bag split 84 + 16 kg; Plan column only after Start (→ O-9). |
| 4 | ✅ ToLiss A319 (a319_StdDef.acf, profile matched): weights/limits (SimBrief MTOW 65,119 wins), L1 and cargo doors open visibly, ISCS change during boarding → paused (+1428 kg), resume loads to plan. |
| 5 | ✅ Plugins → smartLoad: 7 commands + Reload/Probe/Export; probe 39 items 0 missing; export `a319_stddef.json` (❌→✅ without doors/stations/hold rates – export predated M5, fixed); chocks toggle off/on; reload works (renamed "Reset smartLoad (read aircraft and profile again)" – the old name suggested an X-Plane reload). ❌→✅ View → Always on top hid the window; on KDE Wayland it does not keep the window on top (O-10). |
| 6 | ✅ Laminar A330 door numbers (`sim/cockpit2/switches/door_open[i]`, seen by the user): 0 L1, 1 R1, 2 L2, 3 R2, 4 L3, 5 R3, (6 L4, 7 R4 presumed), 8 forward cargo, 9 aft cargo, 10 bulk, 11 cockpit door (open at a gate start). |
