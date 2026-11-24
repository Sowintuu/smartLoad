"""Main control window."""

import logging
import time

from PySide6.QtCore import QByteArray, Qt
from PySide6.QtGui import QAction, QActionGroup
from PySide6.QtWidgets import (
    QDialog, QDialogButtonBox, QFormLayout, QHBoxLayout, QLabel, QLineEdit,
    QMainWindow, QPlainTextEdit, QScrollArea, QSpinBox, QSplitter,
    QTabWidget, QVBoxLayout, QWidget,
)

from smartload_ui import display
from smartload_ui import settings as settings_mod
from smartload_ui.connection import ConnectionState, PluginConnection
from smartload_ui.dialogs import LoadsheetDialog
from smartload_ui.loadsheet_text import build_loadsheet
from smartload_ui.views.details import DetailsView
from smartload_ui.views.expert import ExpertView
from smartload_ui.views.load import LoadView
from smartload_ui.views.options import OptionsView

log = logging.getLogger(__name__)

LOG_MAX_LINES = 500

STATUS_COLORS = {
    ConnectionState.CONNECTED: "#2e9d4a",
    ConnectionState.HANDSHAKE: "#d39e00",
    ConnectionState.CONNECTING: "#d39e00",
    ConnectionState.DISCONNECTED: "#c0392b",
}

LOG_COLORS = {"warning": "#d35400", "error": "#c0392b"}

DETAIL_LEVELS = (("simple", "&Simple"), ("standard", "S&tandard"),
                 ("expert", "&Expert"))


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


class OptionsDialog(QDialog):
    """Settings that do not change every flight (non-modal)."""

    def __init__(self, options_view, parent=None):
        super().__init__(parent)
        self.setWindowTitle("smartLoad – Options")
        layout = QVBoxLayout(self)
        layout.addWidget(options_view)
        buttons = QDialogButtonBox(QDialogButtonBox.Close)
        buttons.rejected.connect(self.close)
        layout.addWidget(buttons)
        self.resize(460, 560)


def _scrolled(widget):
    """A tab page that scrolls vertically when the window is small."""
    scroll = QScrollArea()
    scroll.setWidgetResizable(True)
    scroll.setFrameShape(QScrollArea.NoFrame)
    scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarAlwaysOff)
    page = QWidget()
    layout = QVBoxLayout(page)
    layout.addWidget(widget)
    layout.addStretch(1)
    scroll.setWidget(page)
    return scroll


class MainWindow(QMainWindow):
    def __init__(self, settings, parent=None):
        super().__init__(parent)
        self.settings = settings
        if settings.detail_level not in dict(DETAIL_LEVELS):
            settings.detail_level = "simple"
        self.aircraft = {}
        self.state = {}
        self.loadsheet_dialog = None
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

        settings_menu = self.menuBar().addMenu("&Settings")
        options_action = QAction("&Options...", self)
        options_action.setShortcut("Ctrl+,")
        options_action.triggered.connect(self.show_options)
        settings_menu.addAction(options_action)

        view_menu = self.menuBar().addMenu("&View")
        level_menu = view_menu.addMenu("&Detail level")
        group = QActionGroup(self)
        self.level_actions = {}
        for level, title in DETAIL_LEVELS:
            action = QAction(title, self, checkable=True)
            action.setChecked(level == self.settings.detail_level)
            action.triggered.connect(
                lambda checked, lv=level: self.set_detail_level(lv))
            group.addAction(action)
            level_menu.addAction(action)
            self.level_actions[level] = action
        view_menu.addSeparator()
        loadsheet_action = QAction("&Loadsheet...", self)
        loadsheet_action.setShortcut("Ctrl+L")
        loadsheet_action.triggered.connect(self.show_loadsheet)
        view_menu.addAction(loadsheet_action)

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
        # Tabs for what changes every flight; the Options window for the
        # rest (docs/SPEC.md, 12.2).
        self.view = LoadView(self.connection, self.settings)
        self.view.log_message.connect(self.add_log)
        self.view.show_loadsheet.connect(self.show_loadsheet)
        self.details = DetailsView(self.settings)
        self.view.plan_changed.connect(self.details.set_form_plan)
        self.expert = ExpertView(self.settings)
        self.expert.edited.connect(self.view.expert_edited)
        self.expert.start_ops.connect(
            lambda ops: self.view.start_ops(ops, f"Start {ops[0]}"))
        self.view.expert = self.expert
        self.view.set_expert_box(self.expert.ops_box)
        self.tabs = QTabWidget()
        self.tabs.addTab(_scrolled(self.view.prep_page), "Preparation")
        self.tabs.addTab(_scrolled(self.view.load_page), "Load")
        self.tabs.addTab(_scrolled(self.details), "Weights")
        self.tabs.addTab(_scrolled(self.expert), "Cabin && doors")
        # tabs above, log below; the user can move the border
        self.splitter = QSplitter(Qt.Vertical)
        self.splitter.addWidget(self.tabs)
        layout.addWidget(self.splitter, 1)

        self.options_view = OptionsView(self.connection, self.settings)
        self.options_view.log_message.connect(self.add_log)
        self.options_view.ui_options_changed.connect(
            lambda: settings_mod.save(self.settings))
        self.options_view.adapter_selected.connect(self._set_adapter)
        self.options_view.units_selected.connect(self._set_units)
        self.options_view.on_top_toggled.connect(self._set_always_on_top)
        self.options_dialog = OptionsDialog(self.options_view, self)
        if self.settings.plugin_options:
            self.options_view.update_options(self.settings.plugin_options)
            self.options_view.set_connected(False)

        self.log_view = QPlainTextEdit()
        self.log_view.setReadOnly(True)
        self.log_view.setMaximumBlockCount(LOG_MAX_LINES)
        self.log_view.setMinimumHeight(60)
        self.splitter.addWidget(self.log_view)
        self.splitter.setStretchFactor(0, 5)
        self.splitter.setStretchFactor(1, 1)
        self.splitter.setSizes([700, 120])

        self.setCentralWidget(central)
        self.resize(460, 820)
        self._apply_detail_level()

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

    def _set_adapter(self, adapter):
        def on_reply(message):
            if message.get("type") == "error":
                self.add_log("Adapter not changed: "
                             f"{message['payload'].get('message')}", "error")
            else:
                self.add_log(f"Adapter: {adapter}")

        self.connection.send("set_adapter", {"adapter": adapter}, on_reply)

    def _set_always_on_top(self, enabled):
        self._apply_always_on_top(enabled)
        settings_mod.save(self.settings)

    def bring_to_front(self):
        """Another start of the window (e.g. from X-Plane) asks for it."""
        self.setWindowState(self.windowState() & ~Qt.WindowMinimized)
        self.show()
        self.raise_()
        self.activateWindow()

    def show_options(self):
        self.options_dialog.show()
        self.options_dialog.raise_()

    def _set_units(self, units):
        self.view.set_units(units)
        self.expert.set_units(units)
        self.options_view.set_units(units)
        self.details.update_state(self.state)
        settings_mod.save(self.settings)

    def set_detail_level(self, level):
        self.settings.detail_level = level
        self.level_actions[level].setChecked(True)
        self._apply_detail_level()
        settings_mod.save(self.settings)

    def _apply_detail_level(self):
        """Simple: Preparation and Load; Standard: + Weights; Expert: +
        Cabin & doors and the Expert box in the Load tab."""
        level = self.settings.detail_level
        self.view.set_detail_level(level)
        self.tabs.setTabVisible(2, level != "simple")
        self.expert.active = level == "expert"
        self.tabs.setTabVisible(3, self.expert.active)
        self.expert.ops_box.setVisible(self.expert.active)

    def loadsheet_text(self):
        if not self.state.get("loadsheet"):
            return "No loadsheet yet.\n"
        return build_loadsheet(self.state, self.aircraft,
                               self.settings.units)

    def show_loadsheet(self):
        if self.loadsheet_dialog is None:
            self.loadsheet_dialog = LoadsheetDialog(self.loadsheet_text, self)
        self.loadsheet_dialog.refresh()
        self.loadsheet_dialog.show()
        self.loadsheet_dialog.raise_()

    def _apply_always_on_top(self, enabled):
        self.settings.always_on_top = bool(enabled)
        # Changing window flags hides the window: ask before, show after.
        visible = self.isVisible()
        self.setWindowFlag(Qt.WindowStaysOnTopHint, bool(enabled))
        if visible:
            self.show()

    # ---- connection events ------------------------------------------------

    def _on_state_changed(self, state):
        conn = self.connection
        if state is ConnectionState.CONNECTED:
            welcome = conn.welcome or {}
            xplane = display.format_xplane_version(
                welcome.get("xplane_version"))
            text = (f"Connected to smartLoad "
                    f"{welcome.get('plugin_version', '?')} "
                    f"(X-Plane {xplane})")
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
            self.state = {}
            self.aircraft_label.setText("-")
            self.view.update_state({})
            self.details.update_state({})
            self.options_view.set_connected(False)
        self.status_text.setText(text)
        self.status_dot.setStyleSheet(f"color: {STATUS_COLORS[state]};")

    def _on_message(self, message):
        msg_type = message["type"]
        payload = message["payload"]
        if msg_type == "aircraft":
            self._show_aircraft(payload)
        elif msg_type == "state":
            self.state = payload
            self.view.update_state(payload)
            self.details.update_state(payload)
            self.expert.update_state(payload)
            self.options_view.update_state(payload)
        elif msg_type == "options":
            self.view.set_options(payload)
            self.options_view.update_options(payload)
            self.options_view.set_connected(True)
            if payload != self.settings.plugin_options:
                self.settings.plugin_options = payload
                settings_mod.save(self.settings)
        elif msg_type == "event":
            self.add_log(payload.get("message", ""),
                         payload.get("level", "info"))
            if (payload.get("code") == "LOADING_COMPLETE"
                    and self.settings.show_loadsheet_on_complete):
                # The state with the final load follows right after.
                self.connection.send("get_state",
                                     on_reply=self._show_final_loadsheet)
        elif msg_type == "bye":
            # The plugin stops: X-Plane quits or smartLoad was disabled.
            if self.settings.close_with_sim:
                self.close()
            else:
                self.add_log("X-Plane stopped smartLoad")
        elif msg_type == "error" and "id" not in message:
            # Errors to requests are reported by whoever sent them.
            self.add_log(f"Plugin error: {payload.get('message', '')} "
                         f"({payload.get('code', '')})", "error")

    def _show_final_loadsheet(self, message):
        if message.get("type") == "state":
            self.state = message["payload"]
            self.show_loadsheet()

    def _show_aircraft(self, payload):
        self.aircraft = payload
        self.view.set_aircraft(payload)
        self.details.set_aircraft(payload)
        self.expert.set_aircraft(payload)
        self.options_view.set_aircraft(payload)
        name = payload.get("description") or "Unknown aircraft"
        icao = payload.get("icao") or "?"
        adapter = payload.get("adapter", "none")
        self.aircraft_label.setText(f"<b>{name}</b> ({icao}) · "
                                    f"{adapter} adapter · "
                                    f"{display.profile_text(payload)}")
        units = self.settings.units
        tanks = ", ".join(
            f"{t.get('name')} "
            f"{display.format_mass(t.get('capacity_kg', 0), units)}"
            for t in payload.get("tanks", []))
        self.aircraft_label.setToolTip(
            f"Author: {payload.get('author') or '-'}\n"
            f"File: {payload.get('acf_file') or '-'}\n"
            f"Profile file: "
            f"{(payload.get('profile') or {}).get('file') or '-'}\n"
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
