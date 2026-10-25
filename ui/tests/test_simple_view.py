"""Simple view against the real plugin core (C dev host)."""

from conftest import requires_devhost, wait_until
from smartload_ui.main_window import MainWindow
from smartload_ui.settings import Settings


def make_window(port):
    window = MainWindow(Settings(port=port))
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
    assert abs(current["fuel_kg"] - 8000) < 1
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
