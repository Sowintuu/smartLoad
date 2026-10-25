"""Airline-style loadsheet text (EDP/ACARS layout), no Qt dependency."""

import datetime

from smartload_ui import __version__
from smartload_ui.display import kg_to_unit

# strftime("%b") follows the process locale, which QApplication sets from
# the environment (e.g. "OKT" with LC_TIME=de_DE); loadsheets are English.
_MONTHS = ("JAN", "FEB", "MAR", "APR", "MAY", "JUN",
           "JUL", "AUG", "SEP", "OCT", "NOV", "DEC")


def _w(kg, units):
    """Weight without separators, as on a real loadsheet."""
    return f"{kg_to_unit(kg, units):.0f}"


def _line(label, value="", extra=""):
    return f"{label:<22}{value:>7}  {extra}".rstrip()


def underload(tow, tof, trip, limits):
    """(underload, limiting key) from the known limits, or (None, None).

    Allowed TOW = min(MZFW + take-off fuel, MTOW, MLW + trip fuel).
    """
    candidates = []
    if limits.get("mzfw_kg"):
        candidates.append((limits["mzfw_kg"] + tof, "MZFW"))
    if limits.get("mtow_kg"):
        candidates.append((limits["mtow_kg"], "MTOW"))
    if limits.get("mlw_kg") and trip:
        candidates.append((limits["mlw_kg"] + trip, "MLW"))
    if not candidates:
        return None, None
    allowed, key = min(candidates)
    return allowed - tow, key


def _flight(sheet):
    flight = sheet.get("flight") or {}
    name = flight.get("callsign") or (
        f"{flight.get('airline', '')}{flight.get('flight_number', '')}")
    route = "/".join(x for x in (flight.get("origin"),
                                 flight.get("destination")) if x)
    return name or "-", route or "-", flight


def build_loadsheet(state, aircraft, units="kg", now=None):
    """Loadsheet text for a plugin state and aircraft message.

    FINAL with the actual load once loading is complete, PRELIMINARY with
    the planned (target) load before.
    """
    now = now or datetime.datetime.now(datetime.timezone.utc)
    final = state.get("state") in ("LOADED", "DEPARTED")
    load = state.get("current" if final else "target") or {}
    weights = state.get("weights" if final else "target_weights") or {}
    limits = state.get("limits") or {}
    sheet = state.get("loadsheet") or {}
    fuel = sheet.get("fuel") or {}
    unit_name = "KG" if units == "kg" else "LB"
    name, route, flight = _flight(sheet)

    taxi = fuel.get("taxi_kg") or 0.0
    trip = fuel.get("trip_kg") or 0.0
    zfw = weights.get("zfw_kg", 0.0)
    block = weights.get("fuel_kg", 0.0)
    tof = block - taxi
    tow = zfw + tof
    law = tow - trip

    pax_weight = sheet.get("pax_weight_kg", 0.0)
    bags = sheet.get("bags") or {}
    bag_weight = bags.get("weight_kg", 0.0)
    pax = load.get("pax", 0)
    bag_count = load.get("bags", 0)
    freight = load.get("cargo_kg", 0.0)
    pax_mass = pax * pax_weight
    cpt_mass = bag_count * bag_weight + freight

    holds = []
    for info, hold in zip(aircraft.get("holds") or [],
                          load.get("holds") or []):
        mass = hold.get("bags", 0) * bag_weight + hold.get("cargo_kg", 0.0)
        holds.append(f"{info.get('name', '?')[:4].upper()}/"
                     f"{_w(mass, units)}")
    zones = aircraft.get("zones") or []
    if len(zones) > 1:
        pax_dist = " ".join(
            f"{z.get('name', '?')[:4].upper()}/{n}"
            for z, n in zip(zones, load.get("pax_zones") or []))
    else:
        pax_dist = f"TTL {pax}"

    under, limiting = underload(tow, tof, trip, limits)

    def maximum(key):
        value = limits.get(key)
        if not value:
            return ""
        mark = "  L" if limiting and key.upper().startswith(
            limiting) else ""
        return f"MAX {_w(value, units):>6}{mark}"

    lines = [
        f"{'LOADSHEET ' + ('FINAL' if final else 'PRELIMINARY'):<36}"
        f"{now:%H%M}".rjust(4),
        f"ALL WEIGHTS IN {unit_name}",
        "",
        f"{'FROM/TO':<11}{'FLIGHT':<10}{'A/C REG':<10}{'TYPE':<6}DATE",
        f"{route:<11}{name:<10}{flight.get('registration') or '-':<10}"
        f"{flight.get('aircraft') or aircraft.get('icao') or '-':<6}"
        f"{now:%d}{_MONTHS[now.month - 1]}{now:%y}",
        "",
        _line("LOAD IN CPTS", _w(cpt_mass, units), " ".join(holds)),
        _line("PASSENGER/CABIN BAG", _w(pax_mass, units), pax_dist),
        _line("TOTAL TRAFFIC LOAD", _w(pax_mass + cpt_mass, units)),
        _line("DRY OPERATING WEIGHT", _w(weights.get("oew_kg") or 0, units)),
        _line("ZERO FUEL WEIGHT", _w(zfw, units), maximum("mzfw_kg")),
        _line("TAKE OFF FUEL", _w(tof, units)),
        _line("TAKE OFF WEIGHT", _w(tow, units), maximum("mtow_kg")),
    ]
    if trip:
        lines += [
            _line("TRIP FUEL", _w(trip, units)),
            _line("LANDING WEIGHT", _w(law, units), maximum("mlw_kg")),
        ]
    if under is not None:
        lines.append(_line("UNDERLOAD", _w(under, units)))
    lines += [
        "",
        f"PAX {pax}  BAGS {bag_count} PCS  FREIGHT {_w(freight, units)}",
        f"BLOCK FUEL {_w(block, units)}  TAXI {_w(taxi, units)}",
        f"STD WEIGHTS PAX {_w(pax_weight, units)} BAG {_w(bag_weight, units)}",
    ]
    exceeded = limits.get("exceeded") or []
    if under is not None and under < 0:
        lines += ["", "*** OVERLOAD - CHECK WEIGHTS ***"]
    elif exceeded:
        lines += ["", f"*** LIMIT EXCEEDED: {' '.join(exceeded)} ***"]
    lines += ["", f"PREPARED BY SMARTLOAD {__version__}"]
    return "\n".join(lines) + "\n"
