import datetime

from smartload_ui.loadsheet_text import build_loadsheet, underload

NOW = datetime.datetime(2026, 10, 25, 7, 42,
                        tzinfo=datetime.timezone.utc)

AIRCRAFT = {"icao": "A319", "holds": [{"name": "Cargo"}],
            "zones": [{"name": "Cabin"}]}


def make_state(state="LOADED"):
    load = {"pax": 105, "pax_zones": [105], "bags": 105, "cargo_kg": 500,
            "holds": [{"bags": 105, "cargo_kg": 500}], "fuel_kg": 5505}
    weights = {"oew_kg": 40800, "zfw_kg": 40800 + 105 * 84 + 105 * 16 + 500,
               "fuel_kg": 5505}
    return {
        "state": state,
        "current": load, "target": load,
        "weights": weights, "target_weights": weights,
        "limits": {"mzfw_kg": 58500, "mtow_kg": 65119, "mlw_kg": 62500,
                   "exceeded": []},
        "loadsheet": {
            "pax_weight_kg": 84, "bags": {"count": 105, "weight_kg": 16},
            "fuel": {"taxi_kg": 200, "trip_kg": 2619},
            "flight": {"callsign": "DLH2061", "origin": "EDDH",
                       "destination": "EDDM", "registration": "D-AXXX",
                       "aircraft": "A319"},
        },
    }


def test_final_loadsheet():
    text = build_loadsheet(make_state(), AIRCRAFT, "kg", NOW)
    lines = text.splitlines()
    assert lines[0].startswith("LOADSHEET FINAL")
    assert lines[0].endswith("0742")
    assert "EDDH/EDDM  DLH2061   D-AXXX    A319  25OCT26" in text
    # ZFW 40800 + 8820 + 1680 + 500 = 51800
    assert "ZERO FUEL WEIGHT        51800  MAX  58500" in text
    assert "TAKE OFF FUEL            5305" in text
    # TOW 57105 vs MTOW 65119 limiting (MZFW+TOF 63805 < 65119!)
    assert "TAKE OFF WEIGHT         57105" in text
    assert "LANDING WEIGHT          54486  MAX  62500" in text
    assert "UNDERLOAD                6700" in text
    assert "MAX  58500  L" in text  # MZFW is limiting
    assert "LOAD IN CPTS             2180  CARG/2180" in text
    assert "PASSENGER/CABIN BAG      8820  TTL 105" in text
    assert "EXCEEDED" not in text


def test_preliminary_and_lbs_and_missing_data():
    state = make_state("PLANNED")
    text = build_loadsheet(state, AIRCRAFT, "lbs", NOW)
    assert text.startswith("LOADSHEET PRELIMINARY")
    assert "ALL WEIGHTS IN LB" in text
    assert "114199" in text  # ZFW 51800 kg in lbs

    state["loadsheet"]["fuel"] = {}
    state["limits"] = {"mtow_kg": 50000, "exceeded": ["MTOW"]}
    text = build_loadsheet(state, AIRCRAFT, "kg", NOW)
    assert "LANDING WEIGHT" not in text
    assert "OVERLOAD" in text


def test_underload():
    limits = {"mzfw_kg": 58500, "mtow_kg": 65119, "mlw_kg": 62500}
    assert underload(57105, 5305, 2619, limits) == (6700, "MZFW")
    assert underload(57105, 5305, 0, {"mtow_kg": 60000}) == (2895, "MTOW")
    assert underload(1, 1, 1, {}) == (None, None)


def test_date_is_english_regardless_of_locale():
    import locale

    old = locale.setlocale(locale.LC_TIME)
    try:
        for name in ("de_DE.UTF-8", "de_DE.utf8", "de_DE"):
            try:
                locale.setlocale(locale.LC_TIME, name)
                break
            except locale.Error:
                continue
        text = build_loadsheet(make_state(), AIRCRAFT, "kg", NOW)
        assert "25OCT26" in text
    finally:
        locale.setlocale(locale.LC_TIME, old)
