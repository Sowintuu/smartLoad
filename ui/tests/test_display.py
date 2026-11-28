import pytest

from smartload_ui import display


def test_unit_conversion_roundtrip():
    assert display.kg_to_unit(1000, "kg") == 1000
    assert display.kg_to_unit(1000, "lbs") == pytest.approx(2204.62, 0.01)
    assert display.unit_to_kg(display.kg_to_unit(1234, "lbs"),
                              "lbs") == pytest.approx(1234)


def test_format_mass():
    assert display.format_mass(7800, "kg") == "7,800 kg"
    assert display.format_mass(1000, "lbs") == "2,205 lbs"


def test_format_duration():
    assert display.format_duration(None) == ""
    assert display.format_duration(-1) == ""
    assert display.format_duration(45) == "45 s"
    assert display.format_duration(89) == "1 min"
    assert display.format_duration(91) == "2 min"
    assert display.format_duration(3725) == "1 h 02 min"


def test_op_text():
    assert display.op_text("pax", None) == ""
    assert display.op_text("pax", {"status": "idle"}) == ""
    assert display.op_text("fuel", {"status": "setup", "eta_s": 900}) == \
        "Connecting fuel truck · 15 min"
    assert display.op_text("pax", {"status": "running",
                                   "direction": "unload",
                                   "eta_s": None}) == "Deboarding"
    assert display.op_text("cargo", {"status": "running",
                                     "blocked": "aircraft moving"}) == \
        "Paused: aircraft moving"
    assert display.op_text("cargo", {"status": "done",
                                     "blocked": "aircraft moving"}) == \
        "Done"


def test_op_percent():
    assert display.op_percent({"status": "running", "progress": 0.25},
                              10, 40) == 25
    assert display.op_percent({"status": "done"}, 0, 0) == 100
    assert display.op_percent({"status": "idle"}, 0, 0) == 0
    assert display.op_percent({"status": "idle"}, 50, 100) == 50
    assert display.op_percent(None, 100, 100) == 100


def test_format_xplane_version():
    assert display.format_xplane_version(12431) == "12.4.3"
    assert display.format_xplane_version(12000) == "12.0.0"
    assert display.format_xplane_version(None) == "?"


def test_profile_text():
    assert display.profile_text({"profile": None}) == "no profile"
    assert display.profile_text(
        {"profile": {"id": "toliss-a319", "name": "ToLiss A319",
                     "status": "tested"}}) == "profile ToLiss A319 (tested)"


def test_probe_lines():
    lines = display.probe_lines({
        "adapter": "toliss", "missing": 1,
        "items": [{"name": "a", "found": True},
                  {"name": "AirbusFBW/X", "found": False}]})
    assert lines[0] == ("Dataref probe (toliss adapter): 2 checked, "
                        "1 missing (details in smartLoad.log)", "warning")
    assert lines[1] == ("Not found: AirbusFBW/X", "warning")


def test_dots():
    assert display.ground_dot(True, None) == "set"
    assert display.ground_dot(False, None) == "unset"
    assert display.ground_dot(False, "on") == "moving"
    assert display.ground_dot(True, "off") == "moving"
    assert display.door_dot("open") == "set"
    assert display.door_dot("opening") == "moving"
    assert display.door_dot("closing") == "moving"
    assert display.door_dot("closed") == "unset"
    assert display.door_dot("unknown") == "unset"


def test_jetway():
    ground = {"jetway": True, "jetway_pending": None,
              "jetway_status": "moving"}
    assert display.jetway_dot(ground) == "moving"
    assert display.jetway_text(ground) == "Jetway docking..."
    ground["jetway_status"] = "docked"
    assert display.jetway_dot(ground) == "set"
    assert display.jetway_text(ground) == "Jetway docked"
    ground["deboard_wait_jetway"] = True
    assert display.jetway_text(ground) == "Deboarding waits for the jetway"
    ground = {"jetway": False, "jetway_pending": "on",
              "jetway_status": "retracted"}
    assert display.jetway_dot(ground) == "moving"
    assert display.jetway_text(ground) == "Jetway requested..."
    ground["jetway_pending"] = None
    assert display.jetway_dot(ground) == "unset"
    assert display.jetway_text(ground) == "Jetway retracted"
    ground["jetway_status"] = "none"
    assert display.jetway_text(ground) == "No jetway at this stand"
    # No status from the sim: smartLoad's own state counts.
    assert display.jetway_dot({"jetway": True,
                               "jetway_status": "unknown"}) == "set"


def test_pushback():
    assert display.pushback_text({}) == "Better Pushback not available"
    assert display.pushback_text(None) == "Better Pushback not available"
    assert display.pushback_dot({}) == "unset"
    waiting = {"status": "waiting", "own": False,
               "waiting_for": ["loading", "gpu", "parking_brake"]}
    assert (display.pushback_text(waiting)
            == "Waiting for: loading, GPU, parking brake")
    assert display.pushback_dot(waiting) == "moving"
    connected = {"status": "connected", "own": True}
    assert display.pushback_text(connected).startswith(
        "Connected – release the parking brake")
    assert display.pushback_dot(connected) == "set"
    released = {"status": "released", "own": True, "clear_side": "left"}
    assert (display.pushback_text(released)
            == "Released – pin shown on the left")
    pushing = {"status": "pushing", "own": False}
    assert display.pushback_text(pushing) == (
        "Pushback in progress (started in Better Pushback)")
    assert display.pushback_dot({"status": "failed"}) == "failed"
    route = {"status": "waiting_route", "own": True}
    assert display.pushback_text(route) == (
        "Connected – Plan pushback once cleared by ATC")
    assert display.pushback_dot(route) == "moving"
    none = {"status": "not_requested", "own": False}
    assert display.pushback_text(none).startswith("No pushback")
    assert display.pushback_dot(none) == "unset"
