"""Main control window."""

import logging
import time

from PySide6.QtCore import QByteArray, Qt
from PySide6.QtGui import QAction, QActionGroup
from PySide6.QtWidgets import (
    QDialog, QDialogButtonBox, QFormLayout, QHBoxLayout, QLabel, QLineEdit,
    QMainWindow, QPlainTextEdit, QSpinBox, QVBoxLayout, QWidget,
)

from smartload_ui import display
from smartload_ui import settings as settings_mod
from smartload_ui.connection import ConnectionState, PluginConnection
from smartload_ui.views.simple import SimpleView

log = logging.getLogger(__name__)

LOG_MAX_LINES = 500

STATUS_COLORS = {
    ConnectionState.CONNECTED: "#2e9d4a",
    ConnectionState.HANDSHAKE: "#d39e00",
    ConnectionState.CONNECTING: "#d39e00",
    ConnectionState.DISCONNECTED: "#c0392b",
}

LOG_COLORS = {"warning": "#d35400", "error": "#c0392b"}


class ConnectionDialog(QDialog):
    """Edit host and port of the plugin."""

    def __init__(self, host, port, parent=None):
        super().__init__(parent)
        self.setWindowTitle("Connection")
        self.host_edit = QLineEdit(host)
        self.port_spin = QSpinBox()
        self.port_spin.setRange(1, 65535)
        self.port_spin.setValue(port)
        buttons = QDialogButtonBox(
            QDialogButtonBox.Ok | QDialogButtonBox.Cancel)
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        layout = QFormLayout(self)
        layout.addRow("Host", self.host_edit)
        layout.addRow("Port", self.port_spin)
        layout.addRow(buttons)


class MainWindow(QMainWindow):
    def __init__(self, settings, parent=None):
        super().__init__(parent)
        self.settings = settings
        self.aircraft = {}
        self.connection = PluginConnection(self)
        self.connection.state_changed.connect(self._on_state_changed)
        self.connection.message_received.connect(self._on_message)
        self.connection.problem.connect(
            lambda text: self.add_log(text, "warning"))

        self.setWindowTitle("smartLoad")
        self._build_ui()
        self._build_menu()
        if settings.window_geometry:
            self.restoreGeometry(
                QByteArray.fromBase64(settings.window_geometry.encode()))
        self._apply_always_on_top(settings.always_on_top)
        self._on_state_changed(self.connection.state)

    # ---- construction -----------------------------------------------------

    def _build_menu(self):
        file_menu = self.menuBar().addMenu("&File")
        conn_action = QAction("&Connection...", self)
        conn_action.triggered.connect(self._edit_connection)
        file_menu.addAction(conn_action)
        file_menu.addSeparator()
        quit_action = QAction("&Quit", self)
        quit_action.setShortcut("Ctrl+Q")
        quit_action.triggered.connect(self.close)
        file_menu.addAction(quit_action)

        view_menu = self.menuBar().addMenu("&View")
        units_menu = view_menu.addMenu("&Units")
        group = QActionGroup(self)
        self.unit_actions = {}
        for units in display.UNITS:
            action = QAction(units, self, checkable=True)
            action.setChecked(units == self.settings.units)
            action.triggered.connect(
                lambda checked, u=units: self._set_units(u))
            group.addAction(action)
            units_menu.addAction(action)
            self.unit_actions[units] = action
        self.on_top_action = QAction("Always on &top", self)
        self.on_top_action.setCheckable(True)
        self.on_top_action.setChecked(self.settings.always_on_top)
        self.on_top_action.toggled.connect(self._apply_always_on_top)
        view_menu.addAction(self.on_top_action)

    def _build_ui(self):
        central = QWidget()
        layout = QVBoxLayout(central)

        status_row = QHBoxLayout()
        self.status_dot = QLabel("●")
        self.status_text = QLabel()
        self.status_text.setTextInteractionFlags(Qt.TextSelectableByMouse)
        status_row.addWidget(self.status_dot)
        status_row.addWidget(self.status_text, 1)
        layout.addLayout(status_row)

        self.aircraft_label = QLabel("-")
        self.aircraft_label.setWordWrap(True)
        layout.addWidget(self.aircraft_label)

        if self.settings.units not in display.UNITS:
            self.settings.units = "kg"
        self.view = SimpleView(self.connection, self.settings)
        self.view.log_message.connect(self.add_log)
        layout.addWidget(self.view)

        self.log_view = QPlainTextEdit()
        self.log_view.setReadOnly(True)
        self.log_view.setMaximumBlockCount(LOG_MAX_LINES)
        self.log_view.setMinimumHeight(80)
        layout.addWidget(self.log_view, 1)

        self.setCentralWidget(central)
        self.resize(440, 640)

    # ---- actions ----------------------------------------------------------

    def start(self, host=None, port=None):
        """Connect to the plugin; host/port default to the settings."""
        self.connection.connect_to(host or self.settings.host,
                                   port or self.settings.port)

    def add_log(self, text, level="info"):
        stamp = time.strftime("%H:%M:%S")
        prefix = "" if level == "info" else f"{level.upper()}: "
        self.log_view.appendPlainText(f"{stamp}  {prefix}{text}")
        if level in LOG_COLORS:
            self.statusBar().showMessage(text, 8000)

    def _edit_connection(self):
        dialog = ConnectionDialog(self.settings.host, self.settings.port, self)
        if dialog.exec() != QDialog.Accepted:
            return
        self.settings.host = dialog.host_edit.text().strip() or "127.0.0.1"
        self.settings.port = dialog.port_spin.value()
        settings_mod.save(self.settings)
        self.start()

    def _set_units(self, units):
        self.view.set_units(units)
        settings_mod.save(self.settings)

    def _apply_always_on_top(self, enabled):
        self.settings.always_on_top = bool(enabled)
        self.setWindowFlag(Qt.WindowStaysOnTopHint, bool(enabled))
        if self.isVisible():
            self.show()  # needed after changing window flags

    # ---- connection events ------------------------------------------------

    def _on_state_changed(self, state):
        conn = self.connection
        if state is ConnectionState.CONNECTED:
            welcome = conn.welcome or {}
            text = (f"Connected to smartLoad "
                    f"{welcome.get('plugin_version', '?')} "
                    f"(X-Plane {welcome.get('xplane_version', '?')})")
            self.add_log(text)
        elif state is ConnectionState.HANDSHAKE:
            text = f"Connected to {conn.address}, waiting for plugin..."
        elif state is ConnectionState.CONNECTING:
            text = (f"Looking for the plugin at {conn.address} "
                    f"(is X-Plane running?)")
        else:
            text = "Not connected"
        if state is not ConnectionState.CONNECTED:
            self.aircraft = {}
            self.aircraft_label.setText("-")
            self.view.update_state({})
        self.status_text.setText(text)
        self.status_dot.setStyleSheet(f"color: {STATUS_COLORS[state]};")

    def _on_message(self, message):
        msg_type = message["type"]
        payload = message["payload"]
        if msg_type == "aircraft":
            self._show_aircraft(payload)
        elif msg_type == "state":
            self.view.update_state(payload)
        elif msg_type == "event":
            self.add_log(payload.get("message", ""),
                         payload.get("level", "info"))
        elif msg_type == "error" and "id" not in message:
            # Errors to requests are reported by whoever sent them.
            self.add_log(f"Plugin error: {payload.get('message', '')} "
                         f"({payload.get('code', '')})", "error")

    def _show_aircraft(self, payload):
        self.aircraft = payload
        name = payload.get("description") or "Unknown aircraft"
        icao = payload.get("icao") or "?"
        adapter = payload.get("adapter", "none")
        self.aircraft_label.setText(f"<b>{name}</b> ({icao}) · "
                                    f"{adapter} adapter")
        units = self.settings.units
        tanks = ", ".join(
            f"{t.get('name')} "
            f"{display.format_mass(t.get('capacity_kg', 0), units)}"
            for t in payload.get("tanks", []))
        self.aircraft_label.setToolTip(
            f"Author: {payload.get('author') or '-'}\n"
            f"File: {payload.get('acf_file') or '-'}\n"
            f"Tanks: {tanks or '-'}")
        self.add_log(f"Aircraft: {name} ({icao})")
        if not payload.get("supported", True):
            self.add_log("This aircraft cannot be loaded (see smartLoad.log)",
                         "warning")

    # ---- window -----------------------------------------------------------

    def closeEvent(self, event):  # noqa: N802 (Qt API)
        self.settings.window_geometry = bytes(
            self.saveGeometry().toBase64()).decode()
        settings_mod.save(self.settings)
        self.connection.disconnect_from()
        super().closeEvent(event)
