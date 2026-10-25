"""Simple view: loadsheet, start/pause/deboard and progress bars."""

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QComboBox, QDoubleSpinBox, QGridLayout, QGroupBox, QHBoxLayout, QLabel,
    QMessageBox, QProgressBar, QPushButton, QSpinBox, QVBoxLayout, QWidget,
)

from smartload_ui import display

MAX_PAX = 999
MAX_CARGO_KG = 200000
MAX_FUEL_KG = 500000

# (label, factor) for the time factor selector; 0 = instant
TIME_FACTORS = (("1× (real time)", 1), ("2×", 2), ("5×", 5),
                ("10×", 10), ("Instant", 0))

# Plugin states in which a new flight can be loaded.
STARTABLE = ("IDLE", "PLANNED", "LOADED", "ARRIVED")
RUNNING = ("LOADING", "PAUSED", "UNLOADING")
# States in which the loadsheet is stored for later.
STORE_ONLY = ("DEPARTED", "UNLOADING")

OPS = (("pax", "Passengers"), ("cargo", "Cargo and bags"), ("fuel", "Fuel"))


class MassSpinBox(QDoubleSpinBox):
    """Spin box that shows kg or lbs but stores kg."""

    def __init__(self, max_kg, step_kg, parent=None):
        super().__init__(parent)
        self._max_kg = max_kg
        self._step_kg = step_kg
        self._units = "kg"
        self.setDecimals(0)
        self.setGroupSeparatorShown(True)
        self.setAlignment(Qt.AlignRight)
        self.set_units("kg")

    def set_units(self, units):
        kg = self.kg()
        self._units = units
        self.blockSignals(True)
        self.setRange(0, display.kg_to_unit(self._max_kg, units))
        self.setSingleStep(display.kg_to_unit(self._step_kg, units))
        self.setSuffix(f" {units}")
        self.setValue(display.kg_to_unit(kg, units))
        self.blockSignals(False)

    def kg(self):
        return display.unit_to_kg(self.value(), self._units)

    def set_kg(self, kg):
        self.setValue(display.kg_to_unit(kg, self._units))


class SimpleView(QWidget):
    """Loadsheet entry, controls and progress for the Simple level."""

    log_message = Signal(str, str)  # text, level

    def __init__(self, connection, settings, parent=None):
        super().__init__(parent)
        self.connection = connection
        self.settings = settings
        self.state = {}
        self._form_dirty = False
        self._build()
        self.set_units(settings.units)
        self.update_state({})

    # ---- construction -----------------------------------------------------

    def _build(self):
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)

        sheet_box = QGroupBox("Loadsheet")
        grid = QGridLayout(sheet_box)
        self.pax_spin = QSpinBox()
        self.pax_spin.setRange(0, MAX_PAX)
        self.pax_spin.setAlignment(Qt.AlignRight)
        self.cargo_spin = MassSpinBox(MAX_CARGO_KG, 100)
        self.fuel_spin = MassSpinBox(MAX_FUEL_KG, 100)
        for row, (label, widget) in enumerate((
                ("Passengers", self.pax_spin),
                ("Cargo (without bags)", self.cargo_spin),
                ("Block fuel", self.fuel_spin))):
            grid.addWidget(QLabel(label), row, 0)
            grid.addWidget(widget, row, 1)
            widget.valueChanged.connect(self._on_form_edited)
        layout.addWidget(sheet_box)

        controls = QGridLayout()
        self.start_button = QPushButton("Start loading")
        self.start_button.clicked.connect(self._on_start)
        self.pause_button = QPushButton("Pause")
        self.pause_button.clicked.connect(self._on_pause)
        self.stop_button = QPushButton("Stop")
        self.stop_button.clicked.connect(lambda: self._command("abort"))
        self.finish_button = QPushButton("Finish now")
        self.finish_button.clicked.connect(lambda: self._command("instant"))
        self.deboard_button = QPushButton("Deboard")
        self.deboard_button.clicked.connect(self._on_deboard)
        self.factor_combo = QComboBox()
        for label, factor in TIME_FACTORS:
            self.factor_combo.addItem(label, factor)
        self.factor_combo.currentIndexChanged.connect(self._on_factor)
        controls.addWidget(self.start_button, 0, 0, 1, 2)
        controls.addWidget(self.deboard_button, 0, 2)
        controls.addWidget(self.pause_button, 1, 0)
        controls.addWidget(self.stop_button, 1, 1)
        controls.addWidget(self.finish_button, 1, 2)
        speed = QHBoxLayout()
        speed.addWidget(QLabel("Speed"))
        speed.addWidget(self.factor_combo, 1)
        controls.addLayout(speed, 2, 0, 1, 3)
        layout.addLayout(controls)

        progress_box = QGroupBox("Progress")
        grid = QGridLayout(progress_box)
        self.rows = {}
        for row, (kind, title) in enumerate(OPS):
            bar = QProgressBar()
            bar.setRange(0, 100)
            bar.setTextVisible(False)
            amount = QLabel()
            amount.setAlignment(Qt.AlignRight | Qt.AlignVCenter)
            status = QLabel()
            grid.addWidget(QLabel(title), 2 * row, 0)
            grid.addWidget(amount, 2 * row, 1)
            grid.addWidget(bar, 2 * row + 1, 0, 1, 2)
            grid.addWidget(status, 2 * row + 1, 2)
            self.rows[kind] = (bar, amount, status)
        grid.setColumnStretch(0, 1)
        layout.addWidget(progress_box)

        self.state_label = QLabel()
        self.state_label.setWordWrap(True)
        self.weights_label = QLabel()
        self.weights_label.setWordWrap(True)
        layout.addWidget(self.state_label)
        layout.addWidget(self.weights_label)

    # ---- public -----------------------------------------------------------

    def set_units(self, units):
        self.settings.units = units
        self.cargo_spin.set_units(units)
        self.fuel_spin.set_units(units)
        self.update_state(self.state)

    def loadsheet_payload(self):
        """The form content as set_loadsheet payload (kg)."""
        return {
            "source": "manual",
            "pax": self.pax_spin.value(),
            "cargo_kg": round(self.cargo_spin.kg(), 1),
            "block_fuel_kg": round(self.fuel_spin.kg(), 1),
        }

    def update_state(self, state):
        """Show a state message payload from the plugin ({} = unknown)."""
        self.state = state
        connected = bool(state)
        plugin_state = state.get("state")
        self._fill_form(state.get("loadsheet"))
        self._update_buttons(connected, plugin_state, state)
        self._update_progress(state)
        self._update_summary(state)

    # ---- state display ----------------------------------------------------

    def _fill_form(self, sheet):
        """Take over the plugin's loadsheet unless the user is editing."""
        if not sheet or self._form_dirty:
            return
        for widget in (self.pax_spin, self.cargo_spin, self.fuel_spin):
            widget.blockSignals(True)
        self.pax_spin.setValue(int(sheet.get("pax", 0)))
        self.cargo_spin.set_kg(float(sheet.get("cargo_kg", 0.0)))
        self.fuel_spin.set_kg(float(sheet.get("block_fuel_kg", 0.0)))
        for widget in (self.pax_spin, self.cargo_spin, self.fuel_spin):
            widget.blockSignals(False)

    def _update_buttons(self, connected, plugin_state, state):
        paused = bool(state.get("paused"))
        current = state.get("current") or {}
        has_payload = (current.get("pax", 0) > 0
                       or current.get("bags", 0) > 0
                       or current.get("cargo_kg", 0) > 0)

        if plugin_state in ("LOADING", "PAUSED"):
            start_text = "Update loadsheet"
        elif plugin_state in STORE_ONLY:
            start_text = "Save for next flight"
        else:
            start_text = "Start loading"
        self.start_button.setText(start_text)
        self.start_button.setEnabled(connected)

        self.pause_button.setText("Resume" if paused else "Pause")
        self.pause_button.setEnabled(connected and plugin_state in RUNNING)
        self.stop_button.setEnabled(connected and plugin_state in RUNNING)
        self.finish_button.setEnabled(connected
                                      and plugin_state in RUNNING)
        self.deboard_button.setEnabled(
            connected and has_payload
            and plugin_state in STARTABLE + ("LOADING", "PAUSED"))

        factor = state.get("time_factor")
        index = self.factor_combo.findData(factor)
        self.factor_combo.setEnabled(connected)
        if index >= 0 and not self.factor_combo.hasFocus():
            self.factor_combo.blockSignals(True)
            self.factor_combo.setCurrentIndex(index)
            self.factor_combo.blockSignals(False)

    def _update_progress(self, state):
        units = self.settings.units
        ops = state.get("ops") or {}
        current = state.get("current") or {}
        target = state.get("target") or {}
        bag_kg = ((state.get("loadsheet") or {}).get("bags") or {}).get(
            "weight_kg", 15.0)

        def cargo_mass(load):
            return load.get("cargo_kg", 0.0) + load.get("bags", 0) * bag_kg

        values = {
            "pax": (current.get("pax", 0), target.get("pax", 0)),
            "cargo": (cargo_mass(current), cargo_mass(target)),
            "fuel": (current.get("fuel_kg", 0.0), target.get("fuel_kg", 0.0)),
        }
        for kind, (bar, amount, status) in self.rows.items():
            if not state:
                bar.setValue(0)
                amount.setText("-")
                status.setText("")
                continue
            cur, tgt = values[kind]
            op = ops.get(kind)
            bar.setValue(display.op_percent(op, cur, tgt))
            if kind == "pax":
                amount.setText(f"{cur} / {tgt}")
            else:
                amount.setText(f"{display.kg_to_unit(cur, units):,.0f} / "
                               f"{display.format_mass(tgt, units)}")
            status.setText(display.op_text(kind, op))
            blocked = bool(op and op.get("blocked")
                           and op.get("status") not in ("idle", "done"))
            status.setStyleSheet("color: #d35400;" if blocked else "")

    def _update_summary(self, state):
        if not state:
            self.state_label.setText("")
            self.weights_label.setText("")
            return
        text = display.state_text(state.get("state"))
        if state.get("paused") and state.get("state") == "UNLOADING":
            text += " (paused)"
        if state.get("sim_paused"):
            text += " · simulator paused"
        eta = display.format_duration(state.get("eta_s"))
        if eta:
            text += f" · {eta} left"
        if state.get("loadsheet_pending"):
            text += " · loadsheet saved for the next flight"
        self.state_label.setText(f"<b>{text}</b>")

        units = self.settings.units
        weights = state.get("weights") or {}
        payload = display.format_mass(weights.get("payload_kg", 0), units)
        fuel = display.format_mass(weights.get("fuel_kg", 0), units)
        total = weights.get("total_kg", 0.0)
        mtow = weights.get("mtow_kg")
        line = (f"Payload {payload} · Fuel {fuel} · "
                f"Total {display.format_mass(total, units)}")
        if mtow:
            line += f" (MTOW {display.format_mass(mtow, units)})"
        self.weights_label.setText(line)
        self.weights_label.setStyleSheet(
            "color: #c0392b;" if mtow and total > mtow else "")

    # ---- actions ----------------------------------------------------------

    def _on_form_edited(self):
        self._form_dirty = True

    def _reply_ok(self, message, what):
        if message.get("type") == "error":
            payload = message.get("payload", {})
            self.log_message.emit(
                f"{what}: {payload.get('message', payload.get('code', ''))}",
                "error")
            return False
        return True

    def _command(self, msg_type, payload=None, what=None):
        what = what or msg_type
        self.connection.send(msg_type, payload,
                             lambda msg: self._reply_ok(msg, what))

    def _on_start(self):
        plugin_state = self.state.get("state")
        payload = self.loadsheet_payload()

        def after_loadsheet(message):
            if not self._reply_ok(message, "Loadsheet"):
                return
            self._form_dirty = False
            if plugin_state in STARTABLE:
                self._command("start", {"ops": "all"}, "Start")
            elif plugin_state in STORE_ONLY:
                self.log_message.emit(
                    "Loadsheet saved; loading can start after arrival",
                    "info")

        self.connection.send("set_loadsheet", payload, after_loadsheet)

    def _on_pause(self):
        self._command("resume" if self.state.get("paused") else "pause")

    def _on_deboard(self):
        if self.state.get("state") in ("LOADING", "PAUSED"):
            answer = QMessageBox.question(
                self, "Deboard",
                "Loading is in progress. Stop it and deboard everybody?")
            if answer != QMessageBox.Yes:
                return
        self._command("deboard", what="Deboard")

    def _on_factor(self, index):
        factor = self.factor_combo.itemData(index)
        self._command("set_time_factor", {"factor": factor}, "Speed")
