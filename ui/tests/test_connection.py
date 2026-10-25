from conftest import (FakePluginThread, free_port, requires_devhost,
                      wait_until)
from smartload_ui import connection as connection_mod
from smartload_ui.connection import ConnectionState, PluginConnection


def collect(conn):
    messages = []
    conn.message_received.connect(messages.append)
    return messages


def test_handshake(qapp, fake_plugin):
    conn = PluginConnection()
    messages = collect(conn)
    conn.connect_to("127.0.0.1", fake_plugin.port)
    assert wait_until(lambda: conn.state is ConnectionState.CONNECTED)
    assert conn.welcome["plugin_version"] == "fake"
    assert wait_until(lambda: any(m["type"] == "aircraft" for m in messages))
    aircraft = next(m for m in messages if m["type"] == "aircraft")
    assert aircraft["payload"]["icao"] == "A319"

    msg_id = conn.send("get_state")
    assert wait_until(lambda: any(m.get("id") == msg_id for m in messages))
    conn.disconnect_from()
    assert conn.state is ConnectionState.DISCONNECTED
    assert conn.send("get_state") is None


def test_reconnects_when_plugin_starts_later(qapp):
    port = free_port()
    conn = PluginConnection()
    conn.connect_to("127.0.0.1", port)
    assert wait_until(lambda: conn.state is ConnectionState.CONNECTING, 1)
    server = FakePluginThread(port=port).start()
    try:
        assert wait_until(lambda: conn.state is ConnectionState.CONNECTED,
                          connection_mod.RECONNECT_MS / 1000 + 3)
    finally:
        conn.disconnect_from()
        server.stop()


def test_reconnects_after_plugin_restart(qapp):
    server = FakePluginThread().start()
    port = server.port
    conn = PluginConnection()
    conn.connect_to("127.0.0.1", port)
    try:
        assert wait_until(lambda: conn.state is ConnectionState.CONNECTED)
        server.stop()
        assert wait_until(lambda: conn.state is ConnectionState.CONNECTING)
        server = FakePluginThread(port=port).start()
        assert wait_until(lambda: conn.state is ConnectionState.CONNECTED,
                          connection_mod.RECONNECT_MS / 1000 + 3)
    finally:
        conn.disconnect_from()
        server.stop()


def test_newer_protocol_stops(qapp, fake_plugin, monkeypatch):
    monkeypatch.setattr(connection_mod, "PROTOCOL_VERSION", 99)
    conn = PluginConnection()
    problems = []
    conn.problem.connect(problems.append)
    conn.connect_to("127.0.0.1", fake_plugin.port)
    assert wait_until(lambda: bool(problems))
    assert conn.state is ConnectionState.DISCONNECTED


def test_main_window_shows_aircraft(qapp, fake_plugin, tmp_settings):
    from smartload_ui.main_window import MainWindow
    from smartload_ui.settings import Settings

    window = MainWindow(Settings(port=fake_plugin.port))
    window.start()
    assert wait_until(lambda: "A319" in window.aircraft_label.text())
    assert wait_until(lambda: "Ready" in window.view.state_label.text())
    assert "Connected to smartLoad fake" in window.status_text.text()
    window.close()
    assert (tmp_settings / "smartLoad" / "settings.json").exists()


@requires_devhost
def test_against_c_devhost(qapp, devhost):
    conn = PluginConnection()
    messages = collect(conn)
    try:
        conn.connect_to("127.0.0.1", devhost.port)
        assert wait_until(lambda: conn.state is ConnectionState.CONNECTED,
                          connection_mod.RECONNECT_MS / 1000 + 3)
        assert conn.welcome["plugin"] == "smartLoad"
        assert conn.welcome["protocol"] == 1
        assert wait_until(lambda: any(
            m["type"] == "aircraft" and m["payload"]["icao"] == "A319"
            for m in messages))
        replies = []
        conn.send("probe", on_reply=replies.append)
        assert wait_until(lambda: bool(replies))
        assert replies[0]["type"] == "probe_result"
        assert replies[0]["payload"]["missing"] == 0
        states_before = sum(m["type"] == "state" for m in messages)
        wait_until(lambda: False, 1.2)
        assert sum(m["type"] == "state" for m in messages) > states_before
    finally:
        conn.disconnect_from()
