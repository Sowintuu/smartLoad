"""SimBrief OFP import (docs/SPEC.md, section 12.3).

Fetching uses only the standard library; parsing has no Qt dependency.
"""

import dataclasses
import json
import threading
import urllib.error
import urllib.parse
import urllib.request

from PySide6.QtCore import QObject, Signal

from smartload_ui.display import KG_PER_LB
from smartload_ui.tls import default_context

SIMBRIEF_URL = "https://www.simbrief.com/api/xml.fetcher.php"
TIMEOUT_S = 15


class SimbriefError(Exception):
    """Fetching or reading an OFP failed; the message is user-readable."""


@dataclasses.dataclass
class Ofp:
    """The parts of a SimBrief OFP smartLoad uses. Masses in kg."""

    request_id: str = ""
    generated: int = 0           # Unix time
    callsign: str = ""
    airline: str = ""
    flight_number: str = ""
    origin: str = ""
    destination: str = ""
    aircraft_icao: str = ""
    aircraft_name: str = ""
    registration: str = ""
    pax: int = 0
    pax_weight_kg: float = 0.0   # may include bags (see bags)
    bags: int = 0
    bag_weight_kg: float = 0.0
    freight_kg: float = 0.0
    block_fuel_kg: float = 0.0
    taxi_fuel_kg: float = 0.0
    trip_fuel_kg: float = 0.0
    oew_kg: float = 0.0
    est_zfw_kg: float = 0.0
    est_tow_kg: float = 0.0
    est_ldw_kg: float = 0.0
    max_zfw_kg: float = 0.0
    max_tow_kg: float = 0.0
    max_ldw_kg: float = 0.0
    max_pax: int = 0

    @property
    def flight_text(self):
        """'DLH2061 EDDH-EDDM, A319 D-AXXX'."""
        flight = self.callsign or f"{self.airline}{self.flight_number}"
        text = f"{flight} {self.origin}-{self.destination}"
        parts = (self.aircraft_icao, self.registration)
        aircraft = " ".join(x for x in parts if x)
        return f"{text}, {aircraft}" if aircraft else text


def build_url(pilot, base_url=SIMBRIEF_URL):
    """Pilot ID (digits) or SimBrief username -> fetch URL."""
    pilot = pilot.strip()
    if not pilot:
        raise SimbriefError("Enter your SimBrief Pilot ID")
    key = "userid" if pilot.isdigit() else "username"
    return f"{base_url}?{urllib.parse.urlencode({key: pilot, 'json': 1})}"


def _get(data, *path):
    for key in path:
        if not isinstance(data, dict):
            return None
        data = data.get(key)
    return data


def _text(data, *path):
    value = _get(data, *path)
    return value.strip() if isinstance(value, str) else ""


def _number(data, *path):
    value = _get(data, *path)
    try:
        return float(value)
    except (TypeError, ValueError):
        return 0.0


def _status_error(data):
    status = _text(data, "fetch", "status")
    if status and status.lower() != "success":
        return status
    return None


def parse_ofp(data):
    """Read an OFP (the parsed JSON of the fetcher API)."""
    if not isinstance(data, dict):
        raise SimbriefError("SimBrief sent no flight plan")
    error = _status_error(data)
    if error:
        raise SimbriefError(f"SimBrief: {error}")
    if not isinstance(data.get("weights"), dict) or not isinstance(
            data.get("fuel"), dict):
        raise SimbriefError("The SimBrief flight plan has no weights")

    units = _text(data, "params", "units").lower()
    factor = KG_PER_LB if units.startswith("lb") else 1.0

    def mass(*path):
        return _number(data, *path) * factor

    pax = _number(data, "weights", "pax_count_actual") or _number(
        data, "weights", "pax_count")
    bags = _number(data, "weights", "bag_count_actual") or _number(
        data, "weights", "bag_count")
    return Ofp(
        request_id=_text(data, "params", "request_id"),
        generated=int(_number(data, "params", "time_generated")),
        callsign=_text(data, "atc", "callsign"),
        airline=_text(data, "general", "icao_airline"),
        flight_number=_text(data, "general", "flight_number"),
        origin=_text(data, "origin", "icao_code"),
        destination=_text(data, "destination", "icao_code"),
        aircraft_icao=(_text(data, "aircraft", "icao_code")
                       or _text(data, "aircraft", "icaocode")),
        aircraft_name=_text(data, "aircraft", "name"),
        registration=_text(data, "aircraft", "reg"),
        pax=int(pax),
        pax_weight_kg=mass("weights", "pax_weight"),
        bags=int(bags),
        bag_weight_kg=mass("weights", "bag_weight"),
        freight_kg=mass("weights", "freight_added"),
        block_fuel_kg=mass("fuel", "plan_ramp"),
        taxi_fuel_kg=mass("fuel", "taxi"),
        trip_fuel_kg=mass("fuel", "enroute_burn"),
        oew_kg=mass("weights", "oew"),
        est_zfw_kg=mass("weights", "est_zfw"),
        est_tow_kg=mass("weights", "est_tow"),
        est_ldw_kg=mass("weights", "est_ldw"),
        max_zfw_kg=mass("weights", "max_zfw"),
        max_tow_kg=mass("weights", "max_tow"),
        max_ldw_kg=mass("weights", "max_ldw"),
        max_pax=int(_number(data, "aircraft", "max_passengers")),
    )


def fetch_ofp(pilot, base_url=SIMBRIEF_URL, timeout=TIMEOUT_S):
    """Download and parse the latest OFP of a pilot. Blocks."""
    url = build_url(pilot, base_url)
    try:
        with urllib.request.urlopen(
                url, timeout=timeout,
                context=default_context()) as response:
            body = response.read()
    except urllib.error.HTTPError as exc:
        # SimBrief answers errors with HTTP 400 and a JSON status.
        try:
            error = _status_error(json.loads(exc.read()))
        except (ValueError, OSError):
            error = None
        raise SimbriefError(
            f"SimBrief: {error or f'HTTP error {exc.code}'}") from exc
    except (urllib.error.URLError, OSError) as exc:
        reason = getattr(exc, "reason", exc)
        raise SimbriefError(f"Cannot reach SimBrief ({reason})") from exc
    try:
        data = json.loads(body)
    except ValueError as exc:
        raise SimbriefError("SimBrief sent an invalid answer") from exc
    return parse_ofp(data)


def to_loadsheet(ofp, use_simbrief_weights=True, split_bags=True,
                 default_pax_weight_kg=84.0, default_bag_weight_kg=15.0,
                 bags_per_pax=1.0):
    """set_loadsheet payload for an OFP.

    SimBrief often has no bags and a passenger weight that includes the
    bags. With split_bags, that weight is split into the standard
    passenger weight and bags of the remaining weight, so the payload stays
    the same but bags get loaded into the holds.
    """
    pax = ofp.pax
    if not use_simbrief_weights:
        pax_weight = default_pax_weight_kg
        bags = round(pax * bags_per_pax)
        bag_weight = default_bag_weight_kg
    elif (split_bags and ofp.bags == 0 and pax > 0 and bags_per_pax > 0
          and ofp.pax_weight_kg > default_pax_weight_kg):
        pax_weight = default_pax_weight_kg
        bags = max(1, round(pax * bags_per_pax))
        bag_weight = (ofp.pax_weight_kg - pax_weight) * pax / bags
    else:
        pax_weight = ofp.pax_weight_kg or default_pax_weight_kg
        bags = ofp.bags
        bag_weight = ofp.bag_weight_kg or default_bag_weight_kg

    def kg(value):
        return round(value, 1)

    def limit(value):
        return kg(value) if value > 0 else None

    return {
        "source": "simbrief",
        "pax": pax,
        "pax_weight_kg": kg(pax_weight),
        "bags": {"count": bags, "weight_kg": kg(min(bag_weight, 100.0))},
        "cargo_kg": kg(ofp.freight_kg),
        "block_fuel_kg": kg(ofp.block_fuel_kg),
        "fuel": {"taxi_kg": limit(ofp.taxi_fuel_kg),
                 "trip_kg": limit(ofp.trip_fuel_kg)},
        "limits": {"mzfw_kg": limit(ofp.max_zfw_kg),
                   "mtow_kg": limit(ofp.max_tow_kg),
                   "mlw_kg": limit(ofp.max_ldw_kg),
                   "max_pax": ofp.max_pax or None},
        "flight": {"callsign": ofp.callsign,
                   "airline": ofp.airline,
                   "flight_number": ofp.flight_number,
                   "origin": ofp.origin,
                   "destination": ofp.destination,
                   "aircraft": ofp.aircraft_icao,
                   "registration": ofp.registration,
                   "ofp_id": ofp.request_id},
        "plan": {"oew_kg": limit(ofp.oew_kg),
                 "zfw_kg": limit(ofp.est_zfw_kg),
                 "tow_kg": limit(ofp.est_tow_kg),
                 "law_kg": limit(ofp.est_ldw_kg)},
    }


class SimbriefFetcher(QObject):
    """Fetches in a background thread; results arrive as Qt signals."""

    fetched = Signal(object)  # Ofp
    failed = Signal(str)

    def __init__(self, base_url=SIMBRIEF_URL, parent=None):
        super().__init__(parent)
        self.base_url = base_url
        self.busy = False

    def fetch(self, pilot):
        if self.busy:
            return
        self.busy = True
        threading.Thread(target=self._run, args=(pilot,),
                         daemon=True).start()

    def _run(self, pilot):
        try:
            ofp = fetch_ofp(pilot, self.base_url)
        except SimbriefError as exc:
            self.busy = False
            self.failed.emit(str(exc))
            return
        self.busy = False
        self.fetched.emit(ofp)
