import json

from conftest import requires_devhost, wait_until
from smartload_ui.main_window import MainWindow
from smartload_ui.settings import Settings
from smartload_ui.views.expert import cg_text, door_text, fuel_text, phase_text

PROFILE = {
    "schema_version": 1, "id": "mock-doors",
    "match": {"icao": "A319"},
    "cabin": {"zones": [{"name": "Front", "seats": 50},
                        {"name": "Rear", "seats": 100}]},
    "doors": [{"id": "L1", "type": "pax", "index": 0, "default": True},
              {"id": "L2", "type": "pax", "index": 1},
              {"id": "FWD cargo", "type": "cargo", "index": 2}],
    "holds": [{"name": "Fwd", "max_kg": 2000, "door": "FWD cargo"},
              {"name": "Aft", "max_kg": 3000}],
}


def test_fuel_and_phase_text():
    assert fuel_text(6000, 0.8, "kg") == "6,000 kg = 7,500 l (0.80 kg/l)"
    assert fuel_text(6000, None, "kg").endswith("(0.80 kg/l)")
    assert phase_text({}) == "-"
    text = phase_text({"on_ground": True, "groundspeed_kt": 0.04,
                       "engines_running": False, "parking_brake": True,
                       "brake_holds": False, "beacon": False})
    assert text == ("on ground yes · GS 0.0 kt · engines off · park brake "
                    "set (no pressure) · beacon off")


def test_door_and_cg_text():
    assert door_text({"open": None}) == "unknown"
    assert door_text({"open": 1.0, "wanted": True}) == "open"
    assert door_text({"open": 0.0, "wanted": True}) == "opening"
    assert door_text({"open": 0.5, "wanted": False}) == "closing"
    assert door_text({"open": 0.0, "wanted": False}) == "closed"
    assert cg_text({"cg_mac_pct": 27.44}) == "CG 27.4 % MAC"
    assert cg_text({"cg_mac_pct": None}) == ""


@requires_devhost
def test_expert_zones_holds_doors(qapp, devhost, tmp_settings):
    (devhost.folder / "profiles").mkdir()
    (devhost.folder / "profiles" / "mock.json").write_text(
        json.dumps(PROFILE))
    devhost.command("reload")
    window = MainWindow(Settings(port=devhost.port, detail_level="expert"))
    window.start()
    expert = window.expert
    assert wait_until(lambda: len(expert.zone_spins) == 2
                      and window.view.state.get("state") == "IDLE")
    assert set(expert.door_checks) == {"L1", "L2"}
    assert expert.door_checks["L1"].isChecked()

    expert.distribution.setCurrentIndex(expert.distribution.findData(
        "manual"))
    expert.zone_spins[0].setValue(10)
    expert.zone_spins[1].setValue(20)
    expert.manual_holds.setChecked(True)
    expert.hold_spins[0].set_kg(100)
    expert.hold_spins[1].set_kg(200)
    expert.door_checks["L2"].setChecked(True)
    payload = window.view.loadsheet_payload()
    assert payload["pax"] == 30 and payload["pax_zones"] == [10, 20]
    assert payload["hold_cargo_kg"] == [100, 200]
    assert payload["cargo_kg"] == 300
    assert payload["doors"] == ["L1", "L2"]

    view = window.view
    view.fuel_spin.set_kg(3000)
    view.factor_combo.setCurrentIndex(view.factor_combo.findData(1))
    # The pax doors open once the jetway docked at session start (X-Plane's,
    # assumed 45 s) is in place.
    assert wait_until(lambda: (view.state.get("ground") or {}).get(
        "jetway_status") == "docked", 50)
    view.start_button.click()
    assert wait_until(lambda: (view.state.get("loadsheet") or {}).get(
        "pax_zones") == [10, 20])
    sheet = view.state["loadsheet"]
    assert sheet["hold_cargo_kg"] == [100, 200]
    assert sheet["doors"] == ["L1", "L2"]
    assert view.state["target"]["pax_zones"] == [10, 20]
    # Pax doors open while the operation waits; the cargo door too.
    assert wait_until(lambda: expert.door_labels["L1"].text() == "open"
                      and expert.door_labels["L2"].text() == "open"
                      and expert.door_labels["FWD cargo"].text() == "open")
    window.close()


@requires_devhost
def test_expert_extras(qapp, devhost, tmp_settings):
    (devhost.folder / "profiles").mkdir()
    (devhost.folder / "profiles" / "mock.json").write_text(
        json.dumps(PROFILE))
    devhost.command("reload")
    window = MainWindow(Settings(port=devhost.port, detail_level="expert"))
    window.start()
    expert = window.expert
    view = window.view
    assert wait_until(lambda: len(expert.zone_spins) == 2
                      and view.state.get("state") == "IDLE")
    options = window.options_view
    assert options.phase_label.text().startswith("Raw inputs: on ground yes")
    assert window.details.fuel_label.text().startswith(
        "Fuel on board: 3,000 kg = 3,750 l")

    # Adapter override (IDLE only)
    assert options.adapter.isEnabled()
    options.adapter.setCurrentIndex(options.adapter.findData("generic"))
    assert wait_until(lambda: window.aircraft.get("adapter_override")
                      == "generic")
    assert "Adapter: generic" in window.log_view.toPlainText()
    assert wait_until(lambda: len(expert.zone_spins) == 2)

    expert.seed.setValue(42)
    expert.door_rates["L1"].setValue(25)
    payload = view.loadsheet_payload()
    assert payload["seed"] == 42 and payload["door_rates"] == {"L1": 25}

    # Fuelling only
    view.pax_spin.setValue(50)
    view.fuel_spin.set_kg(6000)
    expert.op_buttons["fuel"].click()
    assert wait_until(lambda: (view.state.get("ops") or {}).get(
        "fuel", {}).get("status") in ("setup", "running"))
    assert view.state["ops"]["pax"]["status"] == "idle"
    assert view.state["loadsheet"]["seed"] == 42
    assert not expert.op_buttons["fuel"].isEnabled()
    assert expert.op_buttons["pax"].isEnabled()
    # Boarding added while fuelling runs
    expert.op_buttons["pax"].click()
    assert wait_until(lambda: view.state["ops"]["pax"]["status"] != "idle")
    assert not options.adapter.isEnabled()  # not while loading
    window.view._command("abort")
    assert wait_until(lambda: view.state.get("state") == "PLANNED")
    assert not options.adapter.isEnabled()  # only without a loadsheet
    window.close()
