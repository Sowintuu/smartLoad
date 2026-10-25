import http.server
import json
import threading
from pathlib import Path

import pytest

from conftest import wait_until
from smartload_ui import simbrief

DATA = Path(__file__).parent / "data" / "simbrief_a319_kgs.json"


def load_fixture():
    return json.loads(DATA.read_text())


def test_parse_real_ofp():
    ofp = simbrief.parse_ofp(load_fixture())
    assert ofp.callsign == "DLH2061"
    assert (ofp.origin, ofp.destination) == ("EDDH", "EDDM")
    assert ofp.aircraft_icao == "A319"
    assert ofp.pax == 105 and ofp.bags == 0
    assert ofp.pax_weight_kg == 100
    assert ofp.block_fuel_kg == 5505
    assert ofp.taxi_fuel_kg == 200 and ofp.trip_fuel_kg == 2619
    assert ofp.max_zfw_kg == 58500 and ofp.max_tow_kg == 65119
    assert ofp.max_ldw_kg == 62500 and ofp.max_pax == 126
    assert ofp.flight_text == "DLH2061 EDDH-EDDM, A319 D-AXXX"


def test_parse_lbs():
    data = load_fixture()
    data["params"]["units"] = "lbs"
    data["fuel"]["plan_ramp"] = "10000"
    ofp = simbrief.parse_ofp(data)
    assert ofp.block_fuel_kg == pytest.approx(4535.9, 0.01)
    assert ofp.pax == 105  # counts are not converted


def test_parse_errors():
    with pytest.raises(simbrief.SimbriefError, match="Unknown UserID"):
        simbrief.parse_ofp({"fetch": {"status": "Error: Unknown UserID"}})
    with pytest.raises(simbrief.SimbriefError):
        simbrief.parse_ofp({"fetch": {"status": "Success"}})
    with pytest.raises(simbrief.SimbriefError):
        simbrief.parse_ofp([])


def test_build_url():
    assert "userid=12345" in simbrief.build_url(" 12345 ")
    assert "username=pilot" in simbrief.build_url("pilot")
    with pytest.raises(simbrief.SimbriefError):
        simbrief.build_url("  ")


def test_loadsheet_splits_bags():
    ofp = simbrief.parse_ofp(load_fixture())
    sheet = simbrief.to_loadsheet(ofp)
    assert sheet["pax"] == 105
    assert sheet["pax_weight_kg"] == 84
    assert sheet["bags"] == {"count": 105, "weight_kg": 16}
    # Payload stays as planned by SimBrief.
    payload = (sheet["pax"] * sheet["pax_weight_kg"]
               + sheet["bags"]["count"] * sheet["bags"]["weight_kg"]
               + sheet["cargo_kg"])
    assert payload == pytest.approx(10500)
    assert sheet["fuel"] == {"taxi_kg": 200, "trip_kg": 2619}
    assert sheet["limits"]["mzfw_kg"] == 58500
    assert sheet["flight"]["registration"] == "D-AXXX"
    assert sheet["plan"]["zfw_kg"] == 51323


def test_loadsheet_variants():
    ofp = simbrief.parse_ofp(load_fixture())
    sheet = simbrief.to_loadsheet(ofp, split_bags=False)
    assert sheet["pax_weight_kg"] == 100
    assert sheet["bags"]["count"] == 0

    sheet = simbrief.to_loadsheet(ofp, use_simbrief_weights=False,
                                  default_pax_weight_kg=88,
                                  bags_per_pax=0.5)
    assert sheet["pax_weight_kg"] == 88
    assert sheet["bags"] == {"count": 52, "weight_kg": 15}

    ofp.bags, ofp.bag_weight_kg, ofp.pax_weight_kg = 90, 20.0, 84.0
    sheet = simbrief.to_loadsheet(ofp)
    assert sheet["bags"] == {"count": 90, "weight_kg": 20}

    ofp.max_tow_kg = 0
    assert simbrief.to_loadsheet(ofp)["limits"]["mtow_kg"] is None


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):  # noqa: N802 (http.server API)
        if "userid=1" in self.path:
            body, code = DATA.read_bytes(), 200
        else:
            body = b'{"fetch":{"status":"Error: Unknown UserID"}}'
            code = 400
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


@pytest.fixture
def server():
    httpd = http.server.HTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=httpd.serve_forever, daemon=True)
    thread.start()
    yield f"http://127.0.0.1:{httpd.server_port}/fetch"
    httpd.shutdown()


def test_fetch(server):
    assert simbrief.fetch_ofp("1", server).pax == 105
    with pytest.raises(simbrief.SimbriefError, match="Unknown UserID"):
        simbrief.fetch_ofp("2", server)
    with pytest.raises(simbrief.SimbriefError, match="Cannot reach"):
        simbrief.fetch_ofp("1", "http://127.0.0.1:1/none", timeout=2)


def test_fetcher_signals(qapp, server):
    fetcher = simbrief.SimbriefFetcher(server)
    results = []
    fetcher.fetched.connect(results.append)
    fetcher.failed.connect(results.append)
    fetcher.fetch("1")
    assert wait_until(lambda: results)
    assert results[0].callsign == "DLH2061"
    fetcher.fetch("2")
    assert wait_until(lambda: len(results) == 2)
    assert "Unknown UserID" in results[1]
