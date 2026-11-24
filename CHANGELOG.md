# Changelog

All notable changes. Versions follow semantic versioning; versions below
1.0 are pre-releases for testing.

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
