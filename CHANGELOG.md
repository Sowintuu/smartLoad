# Changelog

All notable changes. Versions follow semantic versioning; versions below
1.0 are pre-releases for testing.

## [Unreleased] – branch `feature/better-pushback`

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

### Control window
- **Pushback** group on the Load tab (status dot, text, **Plan pushback**,
  **Cancel pushback**); option "Departure: control Better Pushback".

## [Unreleased] – branch `feature/jetways`

### Plugin
- Jetway control: X-Plane 12 jetways (`sim/ground_ops/jetway`) and
  openSAM (commands and status dataref). Docked at a gate at flight start
  and after arrival, retracted once boarding is complete and the doors are
  closed, at beacon on and on departure. Automatic deboarding waits for
  the jetway; passengers wait while it moves. Command
  `smartLoad/jetway_toggle`, dataref `smartLoad/jetway`, options
  `arrival_jetway` and `departure_jetway`.

### Control window
- Jetway row with status dot and **Dock jetway / Undock jetway** on the
  Load tab; two new ground service options.

## [0.1.0] – unreleased

First test release.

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
