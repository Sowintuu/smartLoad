# Changelog

All notable changes. Versions follow semantic versioning; X.Y.ZbN are
betas (stage branch, SkunkCrafts Updater channel Beta).

## [0.2.1b2] – 2026-11-28

### Plugin
- Better Pushback: the route is drawn once the truck is connected, so it
  can follow the ATC clearance (Better Pushback fixes the route as soon as
  the truck is called). The truck is called automatically when ready, with
  `BetterPushback/connect_first`, and waits with the nose wheel lifted
  (new status `waiting_route`) until **Plan pushback** has opened the
  planner and the route is drawn. **Cancel pushback** before the call: no
  truck for this flight; new **Request pushback** (action `request`,
  command `smartLoad/pushback_request`) calls it again. State field
  `requested`, status `not_planned` replaced by `not_requested`, new
  option `auto.pushback_planner` (open the planner by itself, default
  off). Needs a Better Pushback with `connect_first` and
  `bp/plan_complete`.

### Control window
- Pushback group: **Request pushback**, **Plan pushback** (only while the
  truck waits for the route), **Cancel pushback**; new option "Departure:
  open the pushback planner when the truck is connected".

## [0.2.1b1] – 2026-11-28

### Control window
- SimBrief import works on Linux distributions other than Debian/Ubuntu
  (e.g. Fedora, Arch, openSUSE): the release build no longer fails with
  "CERTIFICATE_VERIFY_FAILED". If the system certificate store is not
  found, the usual CA bundle locations and a bundled certifi file are used.

## [0.2.0] – 2026-11-28

First published release.

### Plugin
- Better Pushback control (only through its commands and datarefs):
  **Plan pushback** opens its planner; the truck is called once loading is
  complete, chocks and GPU are removed, the jetway retracts, the aircraft is
  stopped and the parking brake is set; "OK to disconnect" is given after
  the pilot set the parking brake. Status from not planned to released
  (pin). The parking brake stays with the pilot. No chocks while the truck
  is there; no arrival after a pushback until the engines have run.
  Request `pushback`, state `pushback`, events `PUSHBACK_*`, commands
  `smartLoad/pushback_plan` and `smartLoad/pushback_cancel`, option
  `auto.pushback`.
- Flight start at a gate: the parking brake is released once the chocks are
  in place.
- Jetway control: X-Plane 12 jetways (`sim/ground_ops/jetway`) and
  openSAM (commands and status dataref). Docked at a gate at flight start
  and after arrival, retracted once boarding is complete and the doors are
  closed, at beacon on and on departure. Automatic deboarding waits for
  the jetway; passengers wait while it moves. Command
  `smartLoad/jetway_toggle`, dataref `smartLoad/jetway`, options
  `arrival_jetway` and `departure_jetway`.
- Own aircraft profiles go to `profiles/user/` and have priority over the
  shipped ones in `profiles/`; updates replace the shipped profiles and
  never touch `profiles/user/`, `exports/` or `smartLoad.json`.

### Control window
- **Pushback** group on the Load tab (status dot, text, **Plan pushback**,
  **Cancel pushback**); option "Departure: control Better Pushback".
- Jetway row with status dot and **Dock jetway / Undock jetway** on the
  Load tab; two new ground service options.

### Packaging
- Updates with the SkunkCrafts Updater: every zip contains
  `skunkcrafts_updater.cfg`; channels **Release** (main) and **Beta**
  (test versions from the stage branch). On macOS the updater updates the
  plugin, the control window comes with the zip.
- Smaller control window (unused Qt parts left out; Linux zip about
  60 MB instead of about 110 MB).
- Releases: versions X.Y.Z from the main branch, betas X.Y.ZbN from the
  stage branch, published automatically.

## [0.1.0] – not published

Internal test version.

### Plugin (X-Plane 12, Linux / Windows / macOS)
- Real-time loading of passengers, bags, freight and fuel with realistic
  rates, setup times and sequence (fuel and cargo first, boarding at the
  latest after 10 min); speed 1×, 2×, 5×, 10× or instant.
- Fuel ends slightly above the order, like a real fueler.
- ToLiss A319 and A340-600 through ToLiss's own loading interface
  (profiles included), any other aircraft through the X-Plane weight and
  fuel datarefs; payload stations, CG, doors, distribution modes.
- Chocks and GPU (ToLiss own, X-Plane 12 ground services otherwise):
  arrival and departure rules, beacon rule, chocks stay until the parking
  brake holds; when loaded, chocks are placed and the parking brake is
  released (option).
- Automatic deboarding after arrival; detection of load changes made
  outside smartLoad (ISCS, weight & balance window).
- Warning when fuelling with passengers on board and the seat belt signs
  on.
- X-Plane commands and datarefs (`smartLoad/…`), Plugins menu, dataref
  probe and profile export.
- Starts the control window: Plugins → smartLoad → Start control window,
  command `smartLoad/start_ui`, or with each flight (option). Never twice;
  `ui.command` in `smartLoad.json` starts another program instead (e.g. the
  wheel). Sends `bye` when it stops.

### Control window
- SimBrief import (Pilot ID or username), weight limits from the aircraft
  and the flight plan, airline-style loadsheet.
- Simple, Standard and Expert detail levels; tabs Load, Weights, Cabin &
  doors; Options window (options shown read-only while not connected).
- Status dots for chocks, GPU and doors; kg / lbs.
- Only one window: a second start brings the open one to the front.
  Option "Close when X-Plane quits" (default: stays open, not connected).

### Packaging
- One zip per system (Linux, Windows, macOS) with plugin, profiles and
  control window (`smartLoad/ui/`); unpack it into `Resources/plugins/`.
  The control window is also available as Python wheel.
