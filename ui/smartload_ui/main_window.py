"""Main control window."""

import logging
import time

from PySide6.QtCore import QByteArray, Qt
from PySide6.QtGui import QAction
from PySide6.QtWidgets import (
    QDialog, QDialogButtonBox, QFormLayout, QGroupBox, QHBoxLayout, QLabel,
    QLineEdit, QMainWindow, QPlainTextEdit, QSpinBox, QVBoxLayout, QWidget,
)

from smartload_ui import settings as settings_mod
from smartload_ui.connection import ConnectionState, PluginConnection

log = logging.getLogger(__name__)

LOG_MAX_LINES = 500

STATUS_COLORS = {
    ConnectionState.CONNECTED: "#2e9d4a",
    ConnectionState.HANDSHAKE: "#d39e00",
    ConnectionState.CONNECTING: "#d39e00",
    ConnectionState.DISCONNECTED: "#c0392b",
}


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
        self.connection = PluginConnection(self)
        self.connection.state_changed.connect(self._on_state_changed)
        self.connection.message_received.connect(self._on_message)
        self.connection.problem.connect(
            lambda text: self.add_log(text, "warning"))

        self.setWindowTitle("smartLoad")
        self._build_menu()
        self._build_ui()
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

        aircraft_box = QGroupBox("Aircraft")
        form = QFormLayout(aircraft_box)
        self.aircraft_labels = {}
        for key, title in (("description", "Aircraft"), ("icao", "ICAO"),
                           ("author", "Author"), ("adapter", "Adapter"),
                           ("profile", "Profile")):
            label = QLabel("-")
            label.setTextInteractionFlags(Qt.TextSelectableByMouse)
            form.addRow(title, label)
            self.aircraft_labels[key] = label
        layout.addWidget(aircraft_box)

        state_box = QGroupBox("Status")
        form = QFormLayout(state_box)
        self.state_label = QLabel("-")
        self.paused_label = QLabel("-")
        form.addRow("State", self.state_label)
        form.addRow("Simulator", self.paused_label)
        layout.addWidget(state_box)

        self.log_view = QPlainTextEdit()
        self.log_view.setReadOnly(True)
        self.log_view.setMaximumBlockCount(LOG_MAX_LINES)
        layout.addWidget(self.log_view, 1)

        self.setCentralWidget(central)
        self.resize(420, 480)

    # ---- actions ----------------------------------------------------------

    def start(self, host=None, port=None):
        """Connect to the plugin; host/port default to the settings."""
        self.connection.connect_to(host or self.settings.host,
                                   port or self.settings.port)

    def add_log(self, text, level="info"):
        stamp = time.strftime("%H:%M:%S")
        prefix = "" if level == "info" else f"{level.upper()}: "
        self.log_view.appendPlainText(f"{stamp}  {prefix}{text}")

    def _edit_connection(self):
        dialog = ConnectionDialog(self.settings.host, self.settings.port, self)
        if dialog.exec() != QDialog.Accepted:
            return
        self.settings.host = dialog.host_edit.text().strip() or "127.0.0.1"
        self.settings.port = dialog.port_spin.value()
        settings_mod.save(self.settings)
        self.start()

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
            self._clear_plugin_info()
        self.status_text.setText(text)
        self.status_dot.setStyleSheet(f"color: {STATUS_COLORS[state]};")

    def _clear_plugin_info(self):
        for label in self.aircraft_labels.values():
            label.setText("-")
        self.state_label.setText("-")
        self.paused_label.setText("-")

    def _on_message(self, message):
        msg_type = message["type"]
        payload = message["payload"]
        if msg_type == "aircraft":
            self._show_aircraft(payload)
        elif msg_type == "state":
            self.state_label.setText(str(payload.get("state", "-")))
            paused = payload.get("sim_paused")
            self.paused_label.setText(
                "-" if paused is None else ("paused" if paused else "running"))
        elif msg_type == "event":
            self.add_log(payload.get("message", ""),
                         payload.get("level", "info"))
        elif msg_type == "error":
            self.add_log(f"Plugin error: {payload.get('message', '')} "
                         f"({payload.get('code', '')})", "error")

    def _show_aircraft(self, payload):
        for key, label in self.aircraft_labels.items():
            value = payload.get(key)
            label.setText(str(value) if value not in (None, "") else "-")
        self.add_log(f"Aircraft: {payload.get('description') or '?'} "
                     f"({payload.get('icao') or '?'})")

    # ---- window -----------------------------------------------------------

    def closeEvent(self, event):  # noqa: N802 (Qt API)
        self.settings.window_geometry = bytes(
            self.saveGeometry().toBase64()).decode()
        settings_mod.save(self.settings)
        self.connection.disconnect_from()
        super().closeEvent(event)
