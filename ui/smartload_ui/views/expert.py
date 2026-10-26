"""Expert level: passengers per zone, freight per hold, doors, single
operations, seed, adapter override, raw phase inputs."""

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QGridLayout, QGroupBox, QHBoxLayout, QLabel,
    QPushButton, QSpinBox, QVBoxLayout, QWidget,
)

from smartload_ui import display
from smartload_ui.views.load import STARTABLE, MassSpinBox

# (label, protocol value)
ADAPTERS = (("Automatic", "auto"), ("Generic", "generic"),
            ("ToLiss", "toliss"))
# (button text, operation)
SINGLE_OPS = (("Start boarding", "pax"), ("Start cargo", "cargo"),
              ("Start fuelling", "fuel"))
DEFAULT_FUEL_DENSITY = 0.8  # kg/l, Jet A-1

# (label, protocol value)
DISTRIBUTIONS = (("Even (by seats)", "even"), ("Front first", "front"),
                 ("Rear first", "rear"), ("Random", "random"),
                 ("Manual", "manual"))


def fuel_text(fuel_kg, density, units):
    """'6,000 kg = 7,500 l (0.80 kg/l)'."""
    density = density or DEFAULT_FUEL_DENSITY
    return (f"{display.format_mass(fuel_kg, units)} = "
            f"{fuel_kg / density:,.0f} l ({density:.2f} kg/l)")


def phase_text(phase):
    """Raw phase inputs of the state, for debugging."""
    if not phase:
        return "-"
    return (f"on ground {'yes' if phase.get('on_ground') else 'no'} · "
            f"GS {phase.get('groundspeed_kt', 0):.1f} kt · engines "
            f"{'running' if phase.get('engines_running') else 'off'} · "
            f"park brake {'set' if phase.get('parking_brake') else 'off'}"
            f"{'' if phase.get('brake_holds', True) else ' (no pressure)'}"
            f" · beacon {'on' if phase.get('beacon') else 'off'}")


def door_text(door_state):
    """'open', 'opening', 'closing', 'closed' or 'unknown'."""
    ratio = door_state.get("open")
    if ratio is None:
        return "unknown"
    if ratio >= 0.9:
        return "open"
    if ratio <= 0.05:
        return "opening" if door_state.get("wanted") else "closed"
    return "opening" if door_state.get("wanted") else "closing"


class ExpertView(QWidget):
    """Adds distribution, pax_zones, hold_cargo_kg and doors to the
    loadsheet when the Expert level is active."""

    edited = Signal()
    start_ops = Signal(list)       # ["pax"] etc.
    adapter_selected = Signal(str)  # auto, generic, toliss

    def __init__(self, settings, parent=None):
        super().__init__(parent)
        self.settings = settings
        self.active = False
        self._quiet = False  # programmatic changes are no user edits
        self.aircraft = {}
        self.zone_spins = []
        self.zone_labels = []
        self.hold_spins = []
        self.door_checks = {}
        self.door_labels = {}
        self.door_rates = {}
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)

        self.ops_box = QGroupBox("Loading (Expert)")
        ops = QGridLayout(self.ops_box)
        row = QHBoxLayout()
        self.op_buttons = {}
        for text, op in SINGLE_OPS:
            button = QPushButton(text)
            button.clicked.connect(lambda _, o=op: self.start_ops.emit([o]))
            row.addWidget(button)
            self.op_buttons[op] = button
        ops.addLayout(row, 0, 0, 1, 2)
        self.seed = QSpinBox()
        self.seed.setRange(-1, 999999)
        self.seed.setSpecialValueText("random")
        self.seed.setValue(-1)
        self.seed.setToolTip("The same seed gives the same loading run")
        self.seed.valueChanged.connect(self._user_edit)
        ops.addWidget(QLabel("Random seed"), 1, 0)
        ops.addWidget(self.seed, 1, 1)
        self.adapter = QComboBox()
        for text, value in ADAPTERS:
            self.adapter.addItem(text, value)
        self.adapter.setToolTip("For this aircraft until another one loads")
        self.adapter.currentIndexChanged.connect(self._on_adapter)
        ops.addWidget(QLabel("Adapter"), 2, 0)
        ops.addWidget(self.adapter, 2, 1)
        self.fuel_label = QLabel("-")
        ops.addWidget(QLabel("Fuel on board"), 3, 0)
        ops.addWidget(self.fuel_label, 3, 1)
        self.phase_label = QLabel("-")
        self.phase_label.setWordWrap(True)
        ops.addWidget(self.phase_label, 4, 0, 1, 2)
        ops.setColumnStretch(1, 1)
        layout.addWidget(self.ops_box)

        self.cabin_box = QGroupBox("Cabin")
        cabin = QVBoxLayout(self.cabin_box)
        self.distribution = QComboBox()
        for label, value in DISTRIBUTIONS:
            self.distribution.addItem(label, value)
        self.distribution.currentIndexChanged.connect(self._on_distribution)
        cabin.addWidget(self.distribution)
        self.zone_grid = QGridLayout()
        cabin.addLayout(self.zone_grid)
        layout.addWidget(self.cabin_box)

        self.hold_box = QGroupBox("Freight per hold")
        holds = QVBoxLayout(self.hold_box)
        self.manual_holds = QCheckBox("Set the freight per hold")
        self.manual_holds.setToolTip(
            "Off: freight is spread over the holds by their size; bags "
            "always are")
        self.manual_holds.toggled.connect(self._on_manual_holds)
        holds.addWidget(self.manual_holds)
        self.hold_grid = QGridLayout()
        holds.addLayout(self.hold_grid)
        layout.addWidget(self.hold_box)

        self.door_box = QGroupBox("Doors")
        self.door_grid = QGridLayout(self.door_box)
        layout.addWidget(self.door_box)

    # ---- public -----------------------------------------------------------

    def set_aircraft(self, aircraft):
        self._quiet = True
        try:
            self._build_rows(aircraft)
        finally:
            self._quiet = False

    def _build_rows(self, aircraft):
        self.aircraft = aircraft
        self._clear(self.zone_grid)
        self._clear(self.hold_grid)
        self._clear(self.door_grid)
        self.zone_spins, self.zone_labels, self.hold_spins = [], [], []
        self.door_checks, self.door_labels, self.door_rates = {}, {}, {}
        index = self.adapter.findData(aircraft.get("adapter_override")
                                      or "auto")
        self.adapter.blockSignals(True)
        self.adapter.setCurrentIndex(max(index, 0))
        self.adapter.blockSignals(False)
        for row, zone in enumerate(aircraft.get("zones") or []):
            spin = QSpinBox()
            spin.setRange(0, zone.get("seats") or 999)
            spin.setAlignment(Qt.AlignRight)
            spin.valueChanged.connect(self._user_edit)
            seats = zone.get("seats")
            info = QLabel()
            self.zone_grid.addWidget(
                QLabel(f"{zone.get('name', '?')}"
                       f"{f' ({seats} seats)' if seats else ''}"), row, 0)
            self.zone_grid.addWidget(spin, row, 1)
            self.zone_grid.addWidget(info, row, 2)
            self.zone_spins.append(spin)
            self.zone_labels.append(info)
        for row, hold in enumerate(aircraft.get("holds") or []):
            spin = MassSpinBox(hold.get("max_kg") or 200000, 50)
            spin.set_units(self.settings.units)
            spin.valueChanged.connect(self._user_edit)
            self.hold_grid.addWidget(QLabel(hold.get("name", "?")), row, 0)
            self.hold_grid.addWidget(spin, row, 1)
            rate = hold.get("rate_kg_min")
            self.hold_grid.addWidget(QLabel(
                f"own loader {rate:.0f} kg/min" if rate else
                "shared loader"), row, 2)
            self.hold_spins.append(spin)
        for row, door in enumerate(aircraft.get("doors") or []):
            name = door.get("name", "?")
            if door.get("type") == "pax":
                widget = QCheckBox(name)
                widget.setChecked(bool(door.get("default")))
                widget.toggled.connect(self._user_edit)
                self.door_checks[name] = widget
                rate = QSpinBox()
                rate.setRange(0, 60)
                rate.setSpecialValueText("default")
                rate.setSuffix(" pax/min")
                rate.setToolTip(
                    f"Boarding rate of {name} for this flight"
                    + (f" (profile: {door['boarding_rate']:.0f})"
                       if door.get("boarding_rate") else ""))
                rate.valueChanged.connect(self._user_edit)
                self.door_rates[name] = rate
                self.door_grid.addWidget(rate, row, 2)
            else:
                widget = QLabel(name)
            label = QLabel("-")
            self.door_grid.addWidget(widget, row, 0)
            self.door_grid.addWidget(label, row, 1)
            self.door_labels[name] = label
        self.door_box.setVisible(bool(self.door_labels))
        if not (aircraft.get("capabilities") or {}).get("doors_controlled"):
            self.door_box.setTitle("Doors (not controlled in this aircraft)")
        else:
            self.door_box.setTitle("Doors")
        self._on_distribution()
        self._on_manual_holds(self.manual_holds.isChecked())

    def set_units(self, units):
        for spin in self.hold_spins:
            spin.set_units(units)

    def extend_payload(self, payload):
        """Adds the Expert fields to a set_loadsheet payload."""
        if not self.active:
            return payload
        mode = self.distribution.currentData()
        payload["distribution"] = mode
        if mode == "manual" and self.zone_spins:
            zones = [spin.value() for spin in self.zone_spins]
            payload["pax_zones"] = zones
            payload["pax"] = sum(zones)
        if self.manual_holds.isChecked() and self.hold_spins:
            holds = [round(spin.kg(), 1) for spin in self.hold_spins]
            payload["hold_cargo_kg"] = holds
            payload["cargo_kg"] = round(sum(holds), 1)
        doors = [name for name, check in self.door_checks.items()
                 if check.isChecked()]
        if doors:
            payload["doors"] = doors
        rates = {name: spin.value() for name, spin in self.door_rates.items()
                 if spin.value() > 0}
        if rates:
            payload["door_rates"] = rates
        if self.seed.value() >= 0:
            payload["seed"] = self.seed.value()
        return payload

    def set_from_sheet(self, sheet):
        """Shows the plugin's loadsheet (without emitting edited)."""
        widgets = ([self.distribution, self.manual_holds, self.seed]
                   + self.zone_spins + self.hold_spins
                   + list(self.door_checks.values())
                   + list(self.door_rates.values()))
        for widget in widgets:
            widget.blockSignals(True)
        index = self.distribution.findData(sheet.get("distribution", "even"))
        self.distribution.setCurrentIndex(max(index, 0))
        for spin, pax in zip(self.zone_spins, sheet.get("pax_zones") or []):
            spin.setValue(int(pax))
        holds = sheet.get("hold_cargo_kg")
        self.manual_holds.setChecked(bool(holds))
        for spin, kg in zip(self.hold_spins, holds or []):
            spin.set_kg(float(kg))
        chosen = sheet.get("doors")
        if chosen:
            for name, check in self.door_checks.items():
                check.setChecked(name in chosen)
        rates = sheet.get("door_rates") or {}
        for name, spin in self.door_rates.items():
            spin.setValue(int(rates.get(name, 0)))
        self.seed.setValue(int(sheet.get("seed", -1)))
        for widget in widgets:
            widget.blockSignals(False)
        self._quiet = True
        self._on_distribution()
        self._on_manual_holds(self.manual_holds.isChecked())
        self._quiet = False

    def update_state(self, state):
        current = (state.get("current") or {}).get("pax_zones") or []
        target = (state.get("target") or {}).get("pax_zones") or []
        for i, label in enumerate(self.zone_labels):
            cur = current[i] if i < len(current) else 0
            tgt = target[i] if i < len(target) else 0
            label.setText(f"{cur} / {tgt}" if state else "-")
        for door in state.get("doors") or []:
            label = self.door_labels.get(door.get("name"))
            if label is not None:
                label.setText(door_text(door))
        current_kg = (state.get("current") or {}).get("fuel_kg")
        self.fuel_label.setText(
            fuel_text(current_kg, self.aircraft.get("fuel_density_kg_l"),
                      self.settings.units)
            if current_kg is not None else "-")
        self.phase_label.setText(phase_text(state.get("phase")))
        # the plugin adds operations while loading; paused or unloading
        # it cannot
        can_start = state.get("state") in STARTABLE + ("LOADING",)
        loading = state.get("state") == "LOADING"
        ops = state.get("ops") or {}
        for op, button in self.op_buttons.items():
            status = (ops.get(op) or {}).get("status", "idle")
            button.setEnabled(bool(state) and can_start
                              and (status == "idle"
                                   or (status == "done" and not loading)))
        # another adapter sets the aircraft up again: only without a
        # loadsheet
        self.adapter.setEnabled(state.get("state") == "IDLE")

    # ---- internals --------------------------------------------------------

    @staticmethod
    def _clear(grid):
        while grid.count():
            item = grid.takeAt(0)
            if item.widget() is not None:
                item.widget().deleteLater()

    def _on_adapter(self, *_):
        if not self._quiet:
            self.adapter_selected.emit(self.adapter.currentData())

    def _user_edit(self, *_):
        if not self._quiet:
            self.edited.emit()

    def _on_distribution(self, *_):
        manual = self.distribution.currentData() == "manual"
        for spin in self.zone_spins:
            spin.setEnabled(manual)
        self._user_edit()

    def _on_manual_holds(self, on):
        for spin in self.hold_spins:
            spin.setEnabled(on)
        self._user_edit()


def cg_text(state):
    """'CG 27.4 % MAC' or '' if the aircraft does not provide it."""
    cg = state.get("cg_mac_pct")
    return f"CG {cg:.1f} % MAC" if cg is not None else ""
