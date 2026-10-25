import json

from conftest import requires_devhost, wait_until
from smartload_ui.main_window import MainWindow
from smartload_ui.settings import Settings
from smartload_ui.views.expert import cg_text, door_text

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
