# Changelog

All notable changes. Versions follow semantic versioning; versions below
1.0 are pre-releases for testing.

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

### Control window
- SimBrief import (Pilot ID or username), weight limits from the aircraft
  and the flight plan, airline-style loadsheet.
- Simple, Standard and Expert detail levels; tabs Load, Weights, Cabin &
  doors; Options window (options shown read-only while not connected).
- Status dots for chocks, GPU and doors; kg / lbs.
