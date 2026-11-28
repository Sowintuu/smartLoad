"""Load view and Standard level against the plugin core (C dev host)."""

import http.server
import json
import threading
from pathlib import Path

import pytest
from PySide6.QtCore import Qt

from conftest import requires_devhost, wait_until
from smartload_ui.main_window import MainWindow
from smartload_ui.settings import Settings

OFP = Path(__file__).parent / "data" / "simbrief_a319_kgs.json"


def make_window(port, **settings):
    window = MainWindow(Settings(port=port, **settings))
    window.start()
    assert wait_until(lambda: window.view.state.get("state") == "IDLE")
    return window


def plugin_state(window):
    return window.view.state.get("state")


def set_factor(view, factor):
    view.factor_combo.setCurrentIndex(view.factor_combo.findData(factor))
    assert wait_until(lambda: view.state.get("time_factor") == factor)


@requires_devhost
def test_instant_load_and_deboard(qapp, devhost, tmp_settings):
    window = make_window(devhost.port)
    view = window.view
    assert view.start_button.isEnabled()
    assert not view.deboard_button.isEnabled()  # empty aircraft

    view.pax_spin.setValue(120)
    view.cargo_spin.set_kg(1500)
    view.fuel_spin.set_kg(8000)
    set_factor(view, 0)
    view.start_button.click()
    assert wait_until(lambda: plugin_state(window) == "LOADED")
    current = view.state["current"]
    assert current["pax"] == 120
    assert current["bags"] == 120  # 1 bag per pax by default
    # A little more than ordered, like a real fueler.
    assert 8000 <= current["fuel_kg"] <= 8000 + 250
    assert view.rows["pax"][0].value() == 100
    assert view.rows["pax"][1].text() == "120 / 120"
    assert view.deboard_button.isEnabled()

    view.deboard_button.click()
    assert wait_until(lambda: plugin_state(window) == "IDLE"
                      and view.state["current"]["pax"] == 0)
    window.close()


@requires_devhost
def test_real_time_pause_and_departure(qapp, devhost, tmp_settings):
    window = make_window(devhost.port)
    view = window.view
    view.pax_spin.setValue(60)
    view.fuel_spin.set_kg(4000)
    set_factor(view, 10)
    view.start_button.click()
    assert wait_until(lambda: plugin_state(window) == "LOADING")
    assert view.start_button.text() == "Update loadsheet"
    assert wait_until(lambda: view.state["ops"]["fuel"]["status"]
                      in ("setup", "running"))
    assert "fuel truck" in view.rows["fuel"][2].text() \
        or "Fuelling" in view.rows["fuel"][2].text()

    view.pause_button.click()
    assert wait_until(lambda: plugin_state(window) == "PAUSED")
    assert view.pause_button.text() == "Resume"
    view.pause_button.click()
    assert wait_until(lambda: plugin_state(window) == "LOADING")

    view.finish_button.click()
    assert wait_until(lambda: plugin_state(window) == "LOADED")

    # Engines start: departed; a new loadsheet is kept for later.
    devhost.command("depart")
    assert wait_until(lambda: plugin_state(window) == "DEPARTED")
    assert view.start_button.text() == "Save for next flight"
    view.pax_spin.setValue(30)
    view.start_button.click()
    assert wait_until(lambda: view.state.get("loadsheet_pending"))

    devhost.command("arrive")
    assert wait_until(lambda: plugin_state(window) == "PLANNED", 15)
    window.close()


@requires_devhost
def test_units_and_errors(qapp, devhost, tmp_settings):
    window = make_window(devhost.port)
    view = window.view
    view.fuel_spin.set_kg(1000)
    window._set_units("lbs")
    assert view.fuel_spin.suffix() == " lbs"
    assert abs(view.fuel_spin.value() - 2204.6) < 1
    assert abs(view.loadsheet_payload()["block_fuel_kg"] - 1000) < 0.5
    window._set_units("kg")
    assert abs(view.fuel_spin.value() - 1000) < 0.5

    # Start in the air is refused and reported in the log.
    devhost.command("ground 0")
    devhost.command("engines 1")
    assert wait_until(lambda: plugin_state(window) == "DEPARTED")
    devhost.command("ground 1")
    devhost.command("engines 0")
    view.pax_spin.setValue(10)
    view.start_button.click()
    assert wait_until(lambda: view.state.get("loadsheet_pending"))
    view.deboard_button.setEnabled(True)
    view.deboard_button.click()
    assert wait_until(
        lambda: "departed" in window.log_view.toPlainText())
    window.close()


class OfpHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):  # noqa: N802 (http.server API)
        self.send_response(200)
        self.end_headers()
        self.wfile.write(OFP.read_bytes())

    def log_message(self, *args):
        pass


@pytest.fixture
def ofp_server():
    httpd = http.server.HTTPServer(("127.0.0.1", 0), OfpHandler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    yield f"http://127.0.0.1:{httpd.server_port}/fetch"
    httpd.shutdown()


@requires_devhost
def test_simbrief_to_final_loadsheet(qapp, devhost, ofp_server,
                                     tmp_settings):
    window = make_window(devhost.port, detail_level="standard")
    view = window.view
    assert wait_until(lambda: window.options_view.plugin_options_editable())
    view.fetcher.base_url = ofp_server
    view.pilot_edit.setText("1")
    view.fetch_button.click()
    assert wait_until(lambda: view.pax_spin.value() == 105)
    assert "DLH2061" in view.flight_label.text()
    assert view.bags_spin.value() == 105        # split from 100 kg pax
    assert round(view.bag_weight_spin.kg()) == 16
    assert round(view.trip_spin.kg()) == 2619
    assert window.settings.simbrief_id == "1"

    view.factor_combo.setCurrentIndex(view.factor_combo.findData(0))
    assert wait_until(lambda: view.state.get("time_factor") == 0)
    view.start_button.click()
    assert wait_until(lambda: view.state.get("state") == "LOADED")
    state = view.state
    assert state["limits"]["mzfw_kg"] == 58500
    assert state["limits"]["mtow_kg"] == 65119   # SimBrief < sim 75500
    assert state["loadsheet"]["flight"]["callsign"] == "DLH2061"
    zfw = state["weights"]["zfw_kg"]
    assert zfw == 40800 + 105 * 84 + 105 * 16

    # Final loadsheet opens by itself.
    assert wait_until(lambda: window.loadsheet_dialog is not None
                      and window.loadsheet_dialog.isVisible())
    text = window.loadsheet_dialog.text.toPlainText()
    assert text.startswith("LOADSHEET FINAL")
    assert "DLH2061" in text and f"ZERO FUEL WEIGHT        {zfw:.0f}" in text

    # Details: actual ZFW and max shown.
    cells = window.details.weight_cells["zfw_kg"]
    assert cells[0].text() == "51,323"         # SimBrief plan
    assert cells[2].text() == f"{zfw:,.0f}"
    assert cells[3].text() == "58,500"
    assert len(window.details.tank_rows) == 3
    window.close()


@requires_devhost
def test_options_and_limits(qapp, devhost, tmp_settings):
    window = make_window(devhost.port, detail_level="standard")
    view = window.view
    options = window.options_view
    assert wait_until(lambda: options.plugin_options_editable())
    options.block_limits.setChecked(True)
    options.fuel_rate.setValue(900)
    assert wait_until(lambda: view.options.get("loading", {}).get(
        "fuel_rate_kg_min") == 900)
    assert view.options["loading"]["block_above_limits"] is True

    # 40.8 t OEW + fuel above the sim MTOW of 75.5 t is refused.
    view.pax_spin.setValue(10)
    view.fuel_spin.set_kg(18000)
    view.cargo_spin.set_kg(20000)
    view.start_button.click()
    assert wait_until(lambda: "weight limit" in
                      window.log_view.toPlainText())
    assert view.state.get("state") == "PLANNED"
    assert "MTOW" in view.state["limits"]["exceeded"]
    assert "above MTOW" in view.weights_label.text()

    options.block_limits.setChecked(False)
    assert wait_until(lambda: not view.options["loading"][
        "block_above_limits"])
    window.set_detail_level("simple")
    assert not window.details.isVisible()
    assert not view.taxi_spin.isVisible()
    window.close()


def ground(view):
    return view.state.get("ground") or {}


@requires_devhost
def test_ground_services_turnaround(qapp, devhost, tmp_settings):
    window = make_window(devhost.port, detail_level="standard")
    view = window.view
    assert wait_until(lambda: window.options_view.plugin_options_editable())
    # Session start at the gate: chocks and GPU in place, parking brake
    # released on the chocks.
    assert ground(view).get("chocks") and ground(view).get("gpu")
    assert wait_until(lambda: not view.state["phase"]["parking_brake"])
    assert view.chocks_label.text() == "Chocks in place"
    assert view.chocks_button.text() == "Remove chocks"

    view.chocks_button.click()
    assert wait_until(lambda: not ground(view).get("chocks"))
    assert view.chocks_button.text() == "Place chocks"
    view.chocks_button.click()
    assert wait_until(lambda: ground(view).get("chocks"))

    # Shorter arrival detection for the test.
    window.connection.send("set_options",
                           {"auto": {"arrival_debounce_s": 1}})
    assert wait_until(lambda: view.options.get("auto", {}).get(
        "arrival_debounce_s") == 1)
    assert window.options_view.auto_checks["auto_deboard"].isChecked()

    # The pilot sets the brake again (no departure rules yet: chocks stay).
    devhost.command("brake 1")
    assert wait_until(lambda: view.state["phase"]["parking_brake"])
    view.pax_spin.setValue(40)
    view.fuel_spin.set_kg(4000)
    view.factor_combo.setCurrentIndex(view.factor_combo.findData(0))
    assert wait_until(lambda: view.state.get("time_factor") == 0)
    view.start_button.click()
    assert wait_until(lambda: view.state.get("state") == "LOADED")
    assert ground(view)["departure_armed"]
    assert view.ready_button.text() == "Departure rules active"
    # Loaded: the aircraft rests on the chocks, parking brake released.
    assert wait_until(lambda: not view.state["phase"]["parking_brake"])
    assert ground(view)["chocks"]
    assert "parking brake released" in window.log_view.toPlainText()

    # The pilot switches EXT PWR on and later off -> GPU removed; sets the
    # parking brake -> chocks removed.
    devhost.command("extpwr 1")
    assert wait_until(lambda: ground(view).get("ext_pwr"))
    devhost.command("extpwr 0")
    assert wait_until(lambda: not ground(view).get("gpu"))
    devhost.command("brake 1")
    assert wait_until(lambda: not ground(view).get("chocks"))
    devhost.command("beacon 1")

    devhost.command("depart")
    assert wait_until(lambda: view.state.get("state") == "DEPARTED")
    assert not view.chocks_button.isEnabled()

    # Arrival: chocks, GPU and deboarding (instant time factor).
    devhost.command("arrive")
    assert wait_until(lambda: view.state.get("state") == "IDLE"
                      and view.state["current"]["pax"] == 0, 15)
    assert ground(view)["chocks"] and ground(view)["gpu"]
    log = window.log_view.toPlainText()
    for text in ("Aircraft arrived", "Chocks placed", "GPU connected",
                 "Deboarding started"):
        assert text in log
    window.close()


@requires_devhost
def test_jetway(qapp, devhost, tmp_settings):
    window = make_window(devhost.port, detail_level="simple")
    view = window.view
    options = window.options_view
    assert wait_until(lambda: options.plugin_options_editable())
    for key in ("arrival_jetway", "departure_jetway"):
        assert options.auto_checks[key].isChecked()
    # Session start at the gate: X-Plane's jetway docks.
    assert wait_until(lambda: view.jetway_label.text() == "Jetway docking...")
    assert not view.jetway_button.isHidden()
    assert view.jetway_dot.property("dot") == "moving"
    assert view.jetway_button.text() == "Undock jetway"
    view.jetway_button.click()
    assert wait_until(
        lambda: view.jetway_label.text() == "Jetway retracting...")
    assert view.jetway_button.text() == "Dock jetway"

    # openSAM: its status is shown.
    devhost.command("opensam")
    devhost.command("reload")
    assert wait_until(lambda: (view.aircraft.get("capabilities") or {}).get(
        "jetway_provider") == "opensam")
    assert wait_until(lambda: view.jetway_label.text() == "Jetway docked")
    assert view.jetway_dot.property("dot") == "set"
    devhost.command("jwstatus 1")  # retracted from openSAM's menu
    assert wait_until(lambda: view.jetway_label.text() == "Jetway retracted")
    devhost.command("jwstatus 0")
    assert wait_until(
        lambda: view.jetway_label.text() == "No jetway at this stand")
    window.close()


@requires_devhost
def test_pushback(qapp, devhost, tmp_settings):
    window = make_window(devhost.port, detail_level="simple")
    view = window.view
    options = window.options_view
    assert wait_until(lambda: options.plugin_options_editable())
    assert options.auto_checks["pushback"].isChecked()
    assert not options.auto_checks["pushback_planner"].isChecked()
    # Without Better Pushback only the text.
    assert wait_until(lambda: view.state.get("pushback") is not None)
    assert view.pushback_label.text() == "Better Pushback not available"
    assert view.pushback_plan_button.isHidden()

    def status():
        return (view.state.get("pushback") or {}).get("status")

    # Requested by default: waits; no planning before the truck is there.
    devhost.command("bp add")
    assert wait_until(lambda: status() == "waiting", timeout=8.0)
    assert not view.pushback_plan_button.isHidden()
    assert view.pushback_label.text().startswith("Waiting for: loading")
    assert not view.pushback_plan_button.isEnabled()
    assert not view.pushback_request_button.isEnabled()
    assert view.pushback_cancel_button.isEnabled()

    # Cancelled (no truck for this flight), then requested again.
    view.pushback_cancel_button.click()
    assert wait_until(lambda: status() == "not_requested")
    assert view.pushback_request_button.isEnabled()
    assert not view.pushback_cancel_button.isEnabled()
    view.pushback_request_button.click()
    assert wait_until(lambda: status() == "waiting")

    # Loaded, EXT PWR off, parking brake set: the truck is called.
    set_factor(view, 0)
    view.pax_spin.setValue(30)
    view.start_button.click()
    assert wait_until(lambda: view.state.get("state") == "LOADED")
    devhost.command("extpwr 1")
    assert wait_until(lambda: view.state["ground"].get("ext_pwr"))
    devhost.command("extpwr 0")
    assert wait_until(lambda: not view.state["ground"].get("gpu"))
    devhost.command("brake 1")
    assert wait_until(lambda: status() == "driving_up")
    assert view.pushback_label.text() == "Truck driving up"
    assert view.pushback_cancel_button.isEnabled()
    assert not view.pushback_plan_button.isEnabled()

    # Better Pushback's steps; the pilot moves the parking brake.
    devhost.command("bp connect")
    assert wait_until(lambda: status() == "connecting")
    devhost.command("bp lift")
    assert wait_until(lambda: status() == "waiting_route")
    assert view.pushback_label.text() == (
        "Connected – Plan pushback once cleared by ATC")
    assert view.pushback_plan_button.isEnabled()
    view.pushback_plan_button.click()
    assert wait_until(lambda: "Draw the route in the Better Pushback"
                      in window.log_view.toPlainText())
    devhost.command("bp route")
    assert wait_until(lambda: status() == "connected")
    assert not view.pushback_plan_button.isEnabled()
    assert view.pushback_dot.property("dot") == "set"
    devhost.command("brake 0")
    devhost.command("gs 1")
    assert wait_until(lambda: status() == "pushing")
    devhost.command("bp done")
    devhost.command("gs 0")
    assert wait_until(lambda: status() == "stopped")
    assert view.pushback_label.text() == (
        "Pushback finished – set the parking brake")
    devhost.command("brake 1")
    assert wait_until(lambda: status() == "disconnecting")
    devhost.command("bp away")
    assert wait_until(lambda: status() == "disconnected")
    devhost.command("bp pin")
    assert wait_until(lambda: status() == "released")
    assert view.pushback_label.text() == "Released – pin shown on the right"
    devhost.command("bp gone")
    assert wait_until(lambda: "Released, pin shown on the right"
                      in window.log_view.toPlainText())

    # Option off.
    options.auto_checks["pushback"].setChecked(False)
    assert wait_until(lambda: status() == "off")
    assert view.pushback_plan_button.isHidden()
    window.close()


@requires_devhost
def test_chocks_wait_for_brake_pressure(qapp, devhost, tmp_settings):
    window = make_window(devhost.port, detail_level="standard")
    view = window.view
    assert wait_until(lambda: window.options_view.plugin_options_editable())
    set_factor(view, 0)
    view.ready_button.click()
    assert wait_until(lambda: ground(view).get("departure_armed"))

    # Parking brake set again, but the accumulator is empty.
    devhost.command("brakepress 0")
    devhost.command("brake 0")
    assert wait_until(lambda: not view.state["phase"]["parking_brake"])
    devhost.command("brake 1")
    assert wait_until(lambda: ground(view).get("chocks_wait_brake"))
    assert view.chocks_label.text() == \
        "Chocks stay: parking brake does not hold"
    assert ground(view)["chocks"]

    devhost.command("brakepress 1")
    assert wait_until(lambda: not ground(view).get("chocks"))
    assert view.chocks_label.text() == "No chocks"
    window.close()


def test_english_number_format(qapp):
    from PySide6.QtCore import QLocale

    from smartload_ui.app import use_english_numbers
    from smartload_ui.views.load import MassSpinBox

    QLocale.setDefault(QLocale(QLocale.Language.German,
                               QLocale.Country.Germany))
    use_english_numbers()
    spin = MassSpinBox(100000, 100)
    spin.set_kg(60000)
    assert spin.text() == "60,000 kg"


@requires_devhost
def test_probe_and_export(qapp, devhost, tmp_settings):
    window = make_window(devhost.port, detail_level="standard")
    options = window.options_view
    assert wait_until(lambda: options.plugin_options_editable())
    options.probe_button.click()
    assert wait_until(lambda: "Dataref probe (generic adapter): 25 checked, "
                      "0 missing" in window.log_view.toPlainText())
    options.export_button.click()
    exported = devhost.folder / "exports" / "mock.json"
    assert wait_until(lambda: f"Profile exported to {exported}"
                      in window.log_view.toPlainText())
    profile = json.loads(exported.read_text())
    assert profile["schema_version"] == 1
    assert profile["match"]["acf_file"] == "^mock\\.acf$"
    window.close()


@requires_devhost
def test_update_loadsheet_does_not_resume(qapp, devhost, tmp_settings):
    window = make_window(devhost.port, detail_level="standard")
    view = window.view
    view.pax_spin.setValue(100)
    view.fuel_spin.set_kg(5000)
    set_factor(view, 1)
    view.start_button.click()
    assert wait_until(lambda: view.state.get("state") == "LOADING")
    view.pause_button.click()
    assert wait_until(lambda: view.state.get("state") == "PAUSED")
    view.pax_spin.setValue(120)
    view.start_button.click()  # "Update loadsheet"
    assert wait_until(lambda: view.state["loadsheet"]["pax"] == 120)
    wait_until(lambda: False, 0.5)
    assert view.state.get("state") == "PAUSED"
    window.close()


def test_always_on_top_keeps_window_visible(qapp, tmp_settings):
    window = MainWindow(Settings(port=1))
    window.show()
    assert wait_until(window.isVisible)
    window.options_view.on_top.setChecked(True)
    assert window.isVisible()
    assert window.windowFlags() & Qt.WindowStaysOnTopHint
    window.options_view.on_top.setChecked(False)
    assert window.isVisible()
    window.close()


def test_tabs_and_options_window(qapp, tmp_settings):
    window = MainWindow(Settings(port=1, detail_level="simple"))
    window.show()
    tabs = window.tabs
    assert [tabs.tabText(i) for i in range(tabs.count())] == [
        "Preparation", "Load", "Weights", "Cabin && doors"]
    assert tabs.isTabVisible(0) and tabs.isTabVisible(1)
    assert not tabs.isTabVisible(2) and not tabs.isTabVisible(3)
    window.set_detail_level("standard")
    assert tabs.isTabVisible(2) and not tabs.isTabVisible(3)
    assert window.expert.ops_box.isHidden()
    window.set_detail_level("expert")
    assert tabs.isTabVisible(3)
    assert not window.expert.ops_box.isHidden()

    window.show_options()
    options = window.options_view
    assert window.options_dialog.isVisible()
    assert [options.tabs.tabText(i) for i in range(options.tabs.count())] \
        == ["Loading", "Ground services", "Other", "Diagnostics"]
    options.unit_buttons["lbs"].setChecked(True)
    assert window.settings.units == "lbs"
    window.options_dialog.close()
    window.close()


def test_plan_shown_before_sending(qapp, tmp_settings):
    window = MainWindow(Settings(port=1, detail_level="standard"))
    view = window.view
    view.sheet_info = {"plan": {"zfw_kg": 51323, "tow_kg": 56628}}
    view._show_flight()  # as after a SimBrief fetch
    plan_cell = window.details.weight_cells["zfw_kg"][0]
    assert plan_cell.text() == "51,323"
    window.close()


@requires_devhost
def test_small_items(qapp, devhost, tmp_settings):
    """O-11 seat belt warning, O-12 option, O-14 offline options, O-16."""
    from smartload_ui import settings as settings_mod

    window = make_window(devhost.port, detail_level="standard")
    view = window.view
    options = window.options_view
    assert wait_until(lambda: options.plugin_options_editable())
    # O-12: new option, on by default; O-13 labels.
    assert options.auto_checks["loaded_chocks_release_brake"].isChecked()
    assert options.auto_checks["arrival_chocks"].text() == (
        "Arrival: set chocks after engine shutdown")
    # O-16: chocks and GPU in place at the gate -> green dots.
    assert view.chocks_dot.property("dot") == "set"
    assert view.gpu_dot.property("dot") == "set"
    view.chocks_button.click()
    assert wait_until(lambda: view.chocks_dot.property("dot") == "unset")

    # O-11: passengers on board, fuelling, seat belt signs on.
    view.pax_spin.setValue(30)
    view.fuel_spin.set_kg(3000)
    view.factor_combo.setCurrentIndex(view.factor_combo.findData(0))
    assert wait_until(lambda: view.state.get("time_factor") == 0)
    view.start_button.click()
    assert wait_until(lambda: view.state.get("state") == "LOADED")
    view.fuel_spin.set_kg(9000)
    view.factor_combo.setCurrentIndex(view.factor_combo.findData(1))
    assert wait_until(lambda: view.state.get("time_factor") == 1)
    devhost.command("belts 1")
    view.start_button.click()
    assert wait_until(lambda: "Seat belt signs on!"
                      in view.rows["fuel"][2].text())
    assert "switch the seat belt signs off" in window.log_view.toPlainText()
    devhost.command("belts 0")
    assert wait_until(lambda: "Seat belt" not in view.rows["fuel"][2].text())

    # O-14: the options are remembered and shown read-only offline.
    assert window.settings.plugin_options.get("auto")
    window.close()
    devhost.stop()
    window = MainWindow(settings_mod.load())
    options = window.options_view
    assert not options.plugin_options_editable()
    assert options.loading_note.isVisibleTo(options)
    assert "last known values" in options.loading_note.text()
    assert options.auto_checks["loaded_chocks_release_brake"].isChecked()
    assert options.on_top.isEnabled()          # Other tab: always
    assert not options.diag_box.isEnabled()
    window.close()
