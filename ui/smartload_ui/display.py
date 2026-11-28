"""Units and text formatting for the UI (no Qt dependency)."""

KG_PER_LB = 0.45359237

UNITS = ("kg", "lbs")

STATE_TEXT = {
    "IDLE": "Ready",
    "PLANNED": "Loadsheet set",
    "LOADING": "Loading",
    "PAUSED": "Paused",
    "LOADED": "Loaded, ready for departure",
    "DEPARTED": "Departed",
    "ARRIVED": "Arrived",
    "UNLOADING": "Deboarding",
}

# Text for a running operation: {kind: (loading, unloading)}
RUNNING_TEXT = {
    "pax": ("Boarding", "Deboarding"),
    "cargo": ("Loading", "Unloading"),
    "fuel": ("Fuelling", "Defuelling"),
}

SETUP_TEXT = {
    "pax": "Opening doors",
    "cargo": "Positioning loaders",
    "fuel": "Connecting fuel truck",
}


def kg_to_unit(kg, units):
    """Convert kg into the display unit."""
    return kg / KG_PER_LB if units == "lbs" else kg


def unit_to_kg(value, units):
    """Convert a value in the display unit into kg."""
    return value * KG_PER_LB if units == "lbs" else value


def format_mass(kg, units):
    """'7,800 kg' / '17,196 lbs'."""
    return f"{kg_to_unit(kg, units):,.0f} {units}"


def format_xplane_version(version):
    """12431 -> "12.4.3" (XPLMGetVersions: major * 1000 + minor * 100 +
    patch * 10 + beta/revision digit)."""
    if not isinstance(version, int) or version < 1000:
        return str(version) if version is not None else "?"
    return f"{version // 1000}.{version // 100 % 10}.{version // 10 % 10}"


def profile_text(aircraft):
    """'profile ToLiss A319 (untested)' or 'no profile'."""
    profile = aircraft.get("profile")
    if not profile:
        return "no profile"
    return (f"profile {profile.get('name') or profile.get('id')} "
            f"({profile.get('status', 'untested')})")


def probe_lines(result):
    """Log lines [(text, level)] for a probe_result payload."""
    items = result.get("items", [])
    missing = [i["name"] for i in items if not i.get("found")]
    lines = [(f"Dataref probe ({result.get('adapter', '?')} adapter): "
              f"{len(items)} checked, {len(missing)} missing "
              f"(details in smartLoad.log)",
              "warning" if missing else "info")]
    lines += [(f"Not found: {name}", "warning") for name in missing]
    return lines


def format_duration(seconds):
    """Rough remaining time: '45 s', '12 min', '1 h 05 min'."""
    if seconds is None or seconds < 0:
        return ""
    seconds = int(round(seconds))
    if seconds < 60:
        return f"{seconds} s"
    minutes = (seconds + 30) // 60
    if minutes < 60:
        return f"{minutes} min"
    return f"{minutes // 60} h {minutes % 60:02d} min"


def state_text(state):
    return STATE_TEXT.get(state, state or "-")


def op_text(kind, op):
    """Status text of one operation from the plugin state."""
    if not op:
        return ""
    status = op.get("status")
    if op.get("blocked") and status not in ("idle", "done"):
        return f"Paused: {op['blocked']}"
    if status == "waiting":
        text = "Waiting"
    elif status == "setup":
        text = SETUP_TEXT.get(kind, "Preparing")
    elif status == "running":
        loading, unloading = RUNNING_TEXT.get(kind, ("Loading", "Unloading"))
        text = unloading if op.get("direction") == "unload" else loading
    elif status == "done":
        return "Done"
    else:
        return ""
    eta = format_duration(op.get("eta_s"))
    return f"{text} · {eta}" if eta else text


def op_percent(op, current, target):
    """Progress bar value 0..100 for one operation."""
    status = (op or {}).get("status")
    if status in ("waiting", "setup", "running"):
        return round(100 * float(op.get("progress", 0.0)))
    if status == "done" or abs(current - target) < 0.5:
        return 100 if (target > 0 or status == "done") else 0
    if target > 0:
        return max(0, min(100, round(100 * current / target)))
    return 0


# Status dots (O-16): placed / connected / open, moving, not set.
DOT = "\u25cf"
DOT_COLORS = {"set": "#2e9d4a", "moving": "#e67e22", "unset": "#9e9e9e",
              "failed": "#c0392b"}


def ground_dot(on, pending):
    """Dot kind for chocks or GPU from the plugin's ground state."""
    if pending in ("on", "off"):
        return "moving"
    return "set" if on else "unset"


def jetway_dot(ground):
    """Dot kind for the jetway: docked, moving / requested, retracted."""
    status = ground.get("jetway_status")
    if ground.get("jetway_pending") in ("on", "off") or status == "moving":
        return "moving"
    if status == "docked" or (status == "unknown" and ground.get("jetway")):
        return "set"
    return "unset"


def jetway_text(ground):
    """Status text of the jetway from the plugin's ground state."""
    on = bool(ground.get("jetway"))
    status = ground.get("jetway_status")
    pending = ground.get("jetway_pending")
    if ground.get("deboard_wait_jetway"):
        return "Deboarding waits for the jetway"
    if pending == "on":
        return "Jetway requested..."
    if pending == "off":
        return "Jetway retracts soon..."
    if status == "moving":
        return "Jetway docking..." if on else "Jetway retracting..."
    if status == "none":
        return "No jetway at this stand"
    return "Jetway docked" if on else "Jetway retracted"


# Better Pushback (SPEC 8.8.3): status -> text.
PUSHBACK_TEXT = {
    "unavailable": "Better Pushback not available",
    "off": "Better Pushback control off (Options)",
    "not_requested": "No pushback for this flight – Request pushback to "
                     "call the truck",
    "waiting": "Waiting",
    "driving_up": "Truck driving up",
    "waiting_brake": "Truck waiting for the parking brake",
    "connecting": "Connecting",
    "waiting_route": "Connected – Plan pushback once cleared by ATC",
    "connected": "Connected – release the parking brake to start the "
                 "pushback",
    "pushing": "Pushback in progress",
    "stopped": "Pushback finished – set the parking brake",
    "disconnecting": "Disconnecting",
    "disconnected": "Disconnected",
    "released": "Released – pin shown",
    "failed": "Better Pushback did not start or stopped – see the X-Plane "
              "message",
}

PUSHBACK_WAIT_TEXT = {
    "loading": "loading", "chocks": "chocks", "gpu": "GPU",
    "jetway": "jetway", "stopped": "aircraft stopped",
    "parking_brake": "parking brake",
}

PUSHBACK_GREEN = ("connected", "released")
PUSHBACK_GREY = ("unavailable", "off", "not_requested")


def pushback_status(pushback):
    """Status of the state's pushback object; older plugins: unavailable."""
    return (pushback or {}).get("status") or "unavailable"


def pushback_text(pushback):
    """Status text of the pushback group."""
    status = pushback_status(pushback)
    text = PUSHBACK_TEXT.get(status, status)
    if status == "waiting":
        missing = [PUSHBACK_WAIT_TEXT.get(w, w)
                   for w in pushback.get("waiting_for") or ()]
        if missing:
            text = "Waiting for: " + ", ".join(missing)
    elif status == "released" and pushback.get("clear_side"):
        text += f" on the {pushback['clear_side']}"
    if (status not in PUSHBACK_GREY + ("waiting", "failed")
            and not pushback.get("own", True)):
        text += " (started in Better Pushback)"
    return text


def pushback_dot(pushback):
    """Dot kind: connected / released green, failed red, idle grey."""
    status = pushback_status(pushback)
    if status in PUSHBACK_GREEN:
        return "set"
    if status == "failed":
        return "failed"
    if status in PUSHBACK_GREY:
        return "unset"
    return "moving"


def door_dot(text):
    """Dot kind for a door from its text ('open', 'opening', ...)."""
    return {"open": "set", "opening": "moving",
            "closing": "moving"}.get(text, "unset")
