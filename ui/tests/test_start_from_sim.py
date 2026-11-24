"""Start from X-Plane (SPEC 12.6): single instance, auto start, bye."""

import uuid

from conftest import requires_devhost, wait_until
from smartload_ui import settings as settings_mod
from smartload_ui.main_window import MainWindow
from smartload_ui.settings import Settings
from smartload_ui.single_instance import SingleInstance, server_name


def test_server_name_is_safe():
    name = server_name()
    assert name.startswith("smartLoad-UI-")
    assert all(ch.isalnum() or ch in "_.-" for ch in name)


def test_second_start_raises_the_first(qapp):
    name = f"smartLoad-UI-test-{uuid.uuid4().hex}"
    first = SingleInstance(name)
    raised = []
    first.raise_requested.connect(lambda: raised.append(True))
    assert not SingleInstance(name).notify_running(100)
    assert first.listen()
    try:
        assert SingleInstance(name).notify_running()
        assert wait_until(lambda: raised)
    finally:
        first.close()
    assert not SingleInstance(name).notify_running(100)


def test_bring_to_front_restores_a_minimized_window(qapp, tmp_settings):
    window = MainWindow(Settings(port=1))
    window.showMinimized()
    window.bring_to_front()
    assert window.isVisible() and not window.isMinimized()
    window.close()


@requires_devhost
def test_auto_start_option(qapp, devhost, tmp_settings):
    window = MainWindow(Settings(port=devhost.port))
    window.start()
    options = window.options_view
    assert wait_until(lambda: options.start_box.isEnabled())
    assert not options.auto_start.isChecked()
    options.auto_start.setChecked(True)
    assert wait_until(
        lambda: window.settings.plugin_options.get("ui", {}).get(
            "auto_start") is True)
    # The plugin keeps it in smartLoad.json.
    assert '"auto_start":\ttrue' in (devhost.folder
                                     / "smartLoad.json").read_text()
    window.close()
    assert not options.start_box.isEnabled()


@requires_devhost
def test_window_stays_open_when_x_plane_quits(qapp, devhost, tmp_settings):
    window = MainWindow(Settings(port=devhost.port))
    window.show()
    window.start()
    assert wait_until(lambda: window.view.state.get("state") == "IDLE")
    devhost.stop()
    assert wait_until(lambda: "X-Plane stopped smartLoad"
                      in window.log_view.toPlainText())
    assert window.isVisible()
    window.close()


@requires_devhost
def test_window_closes_with_x_plane(qapp, devhost, tmp_settings):
    window = MainWindow(Settings(port=devhost.port))
    window.show()
    options = window.options_view
    assert not options.close_with_sim.isChecked()
    options.close_with_sim.setChecked(True)
    assert window.settings.close_with_sim
    window.start()
    assert wait_until(lambda: window.view.state.get("state") == "IDLE")
    devhost.stop()
    assert wait_until(lambda: not window.isVisible())
    assert settings_mod.load().close_with_sim
