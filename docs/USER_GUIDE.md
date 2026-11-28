# smartLoad – User guide

smartLoad loads your aircraft in X-Plane 12 the way a real turnaround
works: passengers board through the doors, bags and freight go into the
holds, the fuel truck pumps at a realistic rate, and the ground crew places
and removes chocks and the ground power unit (GPU). Everything is driven
from a small control window. The full technical description is in
[SPEC.md](SPEC.md).

## Installation

From a release (GitHub → Releases), take the zip for your system:
`smartLoad-<version>-linux-x64.zip`, `-windows-x64.zip` or `-macos.zip`.

1. Unpack it into `X-Plane 12/Resources/plugins/`. You get
   `plugins/smartLoad/` with the plugin, the aircraft profiles and the
   control window (folder `ui/`).
2. Start X-Plane, load a flight and choose **Plugins → smartLoad → Start
   control window**. You can bind the command `smartLoad/start_ui` to a
   key, or let X-Plane open the window with every flight (Settings →
   Options → Other → "Start this window with each flight"). You can also
   start the window yourself: `smartLoad/ui/smartLoad-UI`,
   `smartLoad\ui\smartLoad-UI.exe` or `smartLoad/ui/smartLoad-UI.app`.
   Starting it again just brings the open window to the front.
3. The apps are not signed. Windows asks via "More info → Run anyway" the
   first time (start it once by double-click). macOS: open
   `smartLoad-UI.app` once with right-click → Open; if X-Plane still cannot
   start it, remove the download flag in Terminal:
   `xattr -dr com.apple.quarantine "<X-Plane 12>/Resources/plugins/smartLoad"`.
   The macOS app is for Apple silicon; on Intel Macs use the wheel (below).

**Updating with the SkunkCrafts Updater (recommended):** install the
[SkunkCrafts Updater](https://updater.skunkcrafts.com/) (version 4.2 or
later). It finds smartLoad in `Resources/plugins/smartLoad/` by itself
(file `skunkcrafts_updater.cfg`) and updates the plugin, the profiles
and – on Linux and Windows – the control window. In the drop-down next to
smartLoad choose the channel:

- **Release** – the tested versions (default).
- **Beta** – test versions with the newest features and fixes; they may
  contain errors. Switch back to Release any time; the next update then
  installs the release.

Close the control window before updating. If X-Plane is running, the
updater asks whether to update now or once X-Plane is closed; updating
with X-Plane closed is the safe way. Your settings (`smartLoad.json`),
your own profiles (`profiles/user/`), exports and log files are never
changed. On macOS the updater updates the plugin; the control window
comes with the zip.

**Updating by hand:** delete the old `plugins/smartLoad` folder first, but
keep your settings `smartLoad.json` and your own profiles
`profiles/user/` (copy them back afterwards), then unpack the new zip.

**Other Python setups, Intel Macs, a window on another computer:**
install the wheel with Python 3.10+: `pip install
smartload_ui-<version>-py3-none-any.whl`, then `smartload-ui`. To start
such a window from X-Plane, set its command in `smartLoad.json` (while
X-Plane is not running), e.g. `"ui": {"command": "/Users/me/venv/bin/smartload-ui"}`.

From source (Linux): `scripts/install_linux.sh "/path/to/X-Plane 12"`
builds, tests and installs the plugin; the control window with
`cd ui && python3 -m venv .venv && . .venv/bin/activate && pip install -e .`
and `smartload-ui`.

Then:
- Start X-Plane and load a flight. The window shows "Connected to
   smartLoad …" and the aircraft. (In X-Plane's main menu the plugin does
   not answer yet – that is normal.)

## Supported aircraft

| Aircraft | How |
|---|---|
| ToLiss A319, A340-600 | ToLiss adapter + shipped profile: passengers, cargo per hold and fuel through ToLiss's own loading interface; ToLiss chocks, GPU, doors and CG. |
| Other ToLiss Airbus | ToLiss adapter without profile (untested): works, but without limits, seats and door list. |
| Any other aircraft | Generic adapter: X-Plane's payload and fuel datarefs, X-Plane 12's own (visible) chocks and GPU cart. A profile adds limits, zones, holds, doors and payload stations. |

The aircraft line in the window says which adapter and profile are used,
e.g. "ToLiss A319 (A319) · toliss adapter · profile ToLiss A319 (untested)".

## A typical turnaround

1. **Start at a gate**, engines off. smartLoad empties the cabin and holds
   (fuel stays; option "Empty aircraft when loaded"), places the chocks,
   orders the GPU and docks the jetway (see "Jetways" below). With the
   chocks in place it releases the parking brake (set it again before
   pushback). On a ToLiss it also takes over the doors (all closed).
2. **Plan the load**: enter your SimBrief Pilot ID and press **Fetch**, or
   type passengers, cargo and block fuel. The SimBrief values only fill the
   form; you can change everything.
3. **Start loading**. Fuel and cargo start first, boarding at the latest 10
   minutes after the start (option). Doors open when they are needed. Use
   the **Speed** selector (1×–10×, Instant) if you are in a hurry, **Finish
   now** to complete at once, **Pause**/**Stop** to interrupt.
4. **Loadsheet**: when everything is loaded the final loadsheet opens
   (button **Loadsheet** or Ctrl+L any time).
5. **Departure**: once loading is complete (or after **Ready for
   departure**) the ground crew watches the aircraft:
   - EXT PWR switched off in the cockpit → GPU removed.
   - Parking brake set (again) → chocks removed – but only when the brake
     really holds (a cold & dark Airbus has no brake pressure; set the
     brake after the hydraulics are on).
   - Boarding complete and all passenger doors closed → jetway retracted
     after 1–2 minutes.
   - Beacon on → chocks, GPU and jetway removed.
   - With Better Pushback: see "Pushback" below.
6. **Arrival**: stopped with parking brake set, engines and beacon off for
   10 s → chocks, then GPU, and the jetway docks after 30–90 s;
   deboarding starts automatically after 60 s (option), but not before the
   jetway is docked. Holds are unloaded while the passengers leave (option "Unload
   the holds while passengers deboard").

You can always use the buttons **Remove chocks / Place chocks**,
**Disconnect GPU / Connect GPU** and **Dock jetway / Undock jetway**, the
X-Plane menu **Plugins → smartLoad**, or the commands `smartLoad/…`
(bindable in X-Plane's keyboard settings).

## Jetways

smartLoad moves the jetway with **openSAM** if it is installed (it handles
SAM and X-Plane 12 jetways and tells smartLoad whether a jetway is docked),
otherwise with X-Plane 12's own command **Service the airplane with
jetways** (`sim/ground_ops/jetway`). The original Stairport SAM plugin cannot
be controlled from outside; use openSAM instead.

- X-Plane 12 alone does not report whether a jetway is there or docked.
  smartLoad assumes it docks in about 45 s. If you move the jetway with
  X-Plane's own command or menu, smartLoad does not notice it; use the
  smartLoad button instead.
- With openSAM, a stand without a jetway shows "No jetway at this stand".
  Jetways docked or retracted from openSAM's menu are taken over.
- Passengers wait while the jetway moves ("waiting for jetway"). If the
  jetway does not come after arrival, press **Deboard**: deboarding starts
  at once.
- Options (Options → Ground services): "Arrival: dock jetway after engine
  shutdown", "Departure: retract jetway when boarded and doors closed";
  "Flight start" and "beacon on" cover the jetway as well.

## Pushback (Better Pushback)

If the Better Pushback plugin is installed, smartLoad calls the pushback
truck for you. Without it the **Pushback** group on the Load tab only says
"Better Pushback not available".

1. The truck is called by itself when loading is complete, chocks and GPU
   are removed, the jetway has started to retract (if there is one), the
   aircraft is stopped and the parking brake is set. The group shows what
   it is still waiting for.
2. The truck drives up and connects without a route, then waits with the
   nose wheel lifted: "Connected – Plan pushback once cleared by ATC".
3. Once ATC has given you the pushback clearance, press **Plan pushback**.
   Better Pushback's planner opens in X-Plane: draw the route as cleared
   and close the planner. Closed without a route, you can open it again.
   (Option "Departure: open the pushback planner when the truck is
   connected" opens it for you.) The route cannot be drawn earlier: Better
   Pushback fixes it as soon as the truck is called.
4. "Connected – release the parking brake to start the pushback": **you
   release the parking brake**. smartLoad never moves the parking brake
   for the pushback; released before the route is set, nothing happens.
5. At the end of the route set the parking brake. smartLoad then gives
   Better Pushback the "OK to disconnect" itself, and the status shows
   "Released – pin shown on the left/right" when the driver shows the pin.

**Cancel pushback** before the truck is called means no truck for this
flight (e.g. a power-out stand); **Request pushback** calls it again. Once
called, **Cancel pushback** sends the truck away (connected: it
disconnects first). A pushback started from Better Pushback's own menu is
only shown. While the truck is there no chocks can be placed, and after a
pushback the arrival rule waits until the engines have run. Switch the
control off in Options → Ground services ("Departure: control Better
Pushback"). Commands: `smartLoad/pushback_request`,
`smartLoad/pushback_plan`, `smartLoad/pushback_cancel`.

## The window

At the top: connection and aircraft. Below that, tabs, and the event log
at the bottom (drag the border to give it more or less room).

- **Preparation**: SimBrief and the loadsheet form.
- **Load**: everything you need while loading on one page – the controls,
  chocks and GPU, and the progress.
- **Weights**: ZFW / TOW / LAW (plan, target, actual, max – red when above
  a limit), CG (% MAC, ToLiss), fuel in kg and litres, tanks and holds.
- **Cabin & doors**: distribution of the passengers (even, front first,
  rear first, random, manual per zone), freight per hold (each hold shows
  whether it has its own bulk/ULD loader), which passenger doors to use and
  their boarding rate, and the live state of every door.

**View → Detail level** decides how much you see: *Simple* only Preparation
and Load with passengers, cargo and block fuel; *Standard* adds passenger and
bag weights, bags, taxi and trip fuel and the Weights tab; *Expert* adds
the Cabin & doors tab and, in the Load tab, buttons to start boarding,
cargo or fuelling on their own and a random seed for reproducible runs.

**Settings → Options…** (Ctrl+,) holds what you set once:
- *Loading*: sequence, fuelling with passengers on board, unloading the
  holds while passengers deboard, latest boarding start, fuel flow and the
  other loading rules, standard weights.
- *Ground services*: each automatic chocks/GPU/deboarding rule, including
  "Loading complete: set chocks, release parking brake" (the aircraft rests
  on the chocks; set the brake again before pushback and the chocks are
  removed).

Loading and ground service options are stored in the plugin. Without a
connection the window shows the last known values greyed out; connect to
X-Plane to change them.

Green, orange and grey dots in front of chocks, GPU and each door show at a
glance what is in place or open (orange: being placed, removed or moving).
If you fuel with passengers on board and the seat belt signs are on, the
fuel row shows "Seat belt signs on!" – switch them off; fuelling continues.
- *Other*: SimBrief (passenger/bag weights, bag split), Window
  (automatic loadsheet, close when X-Plane quits, units, always on top (no
  effect under Wayland – use your window manager's "keep above")) and
  "Start this window with each flight" (stored in the plugin).
- *Diagnostics*: the adapter for this aircraft, the raw inputs smartLoad
  reads (on ground, ground speed, engines, parking brake, beacon), the
  dataref probe and the profile export.

## Doors (ToLiss and profiles with doors)

smartLoad opens a door when an operation needs it and closes it 1–3
minutes (passenger doors) or 0.5–2 minutes (cargo doors) after the work,
like the crew would. While a door is still opening, or if you close it,
the operation shows "waiting for door". smartLoad never reopens a door you
closed. On departure all doors close.

## Using the ToLiss loading tools at the same time

If you change passengers, cargo or fuel in the ToLiss ISCS (or another
tool) while smartLoad is in control, smartLoad notices it: running
operations pause ("Load changed outside smartLoad …"), the new values
become smartLoad's current load, and **Resume** continues from there.
smartLoad never writes over your change.

## Profiles

Profiles are JSON files describing an aircraft: limits (MZFW, MTOW, MLW,
weight variants), cabin zones with seats, holds with limits, doors, tank
names and fuelling sequence, payload stations. smartLoad looks for
`smartLoad.json` in the aircraft folder first, then for your own profiles
in `Resources/plugins/smartLoad/profiles/user/`, then for the shipped ones
in `Resources/plugins/smartLoad/profiles/`. Format: [SPEC.md](SPEC.md),
section 10.

Put your own or changed profiles into `profiles/user/` (create the
folder), not into `profiles/`: updates replace the shipped profiles, but
never touch `profiles/user/`. A matching profile there wins over the
shipped one.

**Settings → Options → Diagnostics → Export aircraft profile** writes a starting
profile with everything smartLoad read from the sim to
`smartLoad/exports/`. Complete it (limits, seats) and copy it to
`profiles/user/` or into the aircraft folder as `smartLoad.json`.

## Troubleshooting

- **Run dataref probe** (Settings → Options → Diagnostics, or the X-Plane
  menu)
  checks every dataref and command smartLoad uses for the aircraft; the
  window lists the missing ones, `smartLoad.log` has the details.
- Log files: `Resources/plugins/smartLoad/smartLoad.log`, and X-Plane's
  `Log.txt` (lines starting with `smartLoad:`). If the window does not
  open from X-Plane: `smartLoad.log` says why, and
  `smartLoad-UI.log` (Linux, macOS) has the window's own messages.
- Settings: `Resources/plugins/smartLoad/smartLoad.json` (also changed by
  the window's options).
- The window cannot connect: is a flight loaded (not the main menu)? Is
  port 52525 free?
- Loading does not continue: look at the status next to the progress bars
  – "aircraft moving", "engines running" (fuel), "waiting for door",
  "simulator paused" (option "Continue while X-Plane is paused").
