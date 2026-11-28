"""Load view: SimBrief, loadsheet entry, controls and progress.

Simple level: passengers, cargo, fuel. Standard level adds the passenger
and bag weights, bags and taxi/trip fuel.
"""

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QComboBox, QDoubleSpinBox, QGridLayout, QGroupBox, QHBoxLayout, QLabel,
    QLineEdit, QMessageBox, QProgressBar, QPushButton, QSpinBox, QToolButton,
    QVBoxLayout, QWidget,
)

from smartload_ui import display, simbrief
from smartload_ui.views.widgets import make_dot, set_dot

MAX_PAX = 999
MAX_BAGS = 2000
MAX_CARGO_KG = 200000
MAX_FUEL_KG = 500000
MAX_TAXI_KG = 20000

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

    def __init__(self, max_kg, step_kg, decimals=0, parent=None):
        super().__init__(parent)
        self._max_kg = max_kg
        self._step_kg = step_kg
        self._units = "kg"
        self.setDecimals(decimals)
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


class LoadView(QWidget):
    """Loadsheet entry, controls and progress."""

    log_message = Signal(str, str)  # text, level
    show_loadsheet = Signal()
    plan_changed = Signal(dict)  # plan of the form's flight (SimBrief)

    def __init__(self, connection, settings, parent=None):
        super().__init__(parent)
        self.connection = connection
        self.settings = settings
        self.state = {}
        self.aircraft = {}
        self.options = {}
        # flight/plan/limits of the current loadsheet (SimBrief)
        self.sheet_info = {}
        self._form_dirty = False
        # Expert fields (views.expert.ExpertView), set by the main window
        self.expert = None
        self.fetcher = simbrief.SimbriefFetcher(parent=self)
        self.fetcher.fetched.connect(self._on_fetched)
        self.fetcher.failed.connect(self._on_fetch_failed)
        self._build()
        self.set_units(settings.units)
        self.set_detail_level(settings.detail_level)
        self.update_state({})

    # ---- construction -----------------------------------------------------

    def _build(self):
        # Two pages for the main window's tabs: "Preparation" (SimBrief,
        # loadsheet) and "Load" (everything needed while operating).
        self.prep_page = QWidget(self)
        self.load_page = QWidget(self)
        layout = QVBoxLayout(self.prep_page)
        layout.setContentsMargins(0, 0, 0, 0)

        sb_box = QGroupBox("SimBrief")
        grid = QGridLayout(sb_box)
        self.pilot_edit = QLineEdit(self.settings.simbrief_id)
        self.pilot_edit.setPlaceholderText("Pilot ID or username")
        self.pilot_edit.returnPressed.connect(self._on_fetch)
        self.fetch_button = QPushButton("Fetch")
        self.fetch_button.clicked.connect(self._on_fetch)
        self.flight_label = QLabel("No flight plan")
        self.flight_label.setWordWrap(True)
        self.clear_button = QToolButton()
        self.clear_button.setText("×")
        self.clear_button.setToolTip("Forget the flight plan")
        self.clear_button.clicked.connect(self._clear_flight)
        grid.addWidget(QLabel("Pilot ID"), 0, 0)
        grid.addWidget(self.pilot_edit, 0, 1)
        grid.addWidget(self.fetch_button, 0, 2)
        grid.addWidget(self.flight_label, 1, 0, 1, 2)
        grid.addWidget(self.clear_button, 1, 2, Qt.AlignRight)
        layout.addWidget(sb_box)

        sheet_box = QGroupBox("Loadsheet")
        grid = QGridLayout(sheet_box)
        self.pax_spin = QSpinBox()
        self.pax_spin.setRange(0, MAX_PAX)
        self.pax_spin.setAlignment(Qt.AlignRight)
        self.pax_weight_spin = MassSpinBox(200, 1)
        self.bags_spin = QSpinBox()
        self.bags_spin.setRange(-1, MAX_BAGS)
        self.bags_spin.setSpecialValueText("auto")
        self.bags_spin.setValue(-1)
        self.bags_spin.setAlignment(Qt.AlignRight)
        self.bags_spin.setToolTip("auto: bags per passenger from the options")
        self.bag_weight_spin = MassSpinBox(100, 1)
        self.cargo_spin = MassSpinBox(MAX_CARGO_KG, 100)
        self.fuel_spin = MassSpinBox(MAX_FUEL_KG, 100)
        self.taxi_spin = MassSpinBox(MAX_TAXI_KG, 50)
        self.trip_spin = MassSpinBox(MAX_FUEL_KG, 100)
        self.taxi_spin.setSpecialValueText("unknown")
        self.trip_spin.setSpecialValueText("unknown")
        self.pax_weight_spin.set_kg(84)
        self.bag_weight_spin.set_kg(15)
        rows = (
            ("Passengers", self.pax_spin, False),
            ("Passenger weight", self.pax_weight_spin, True),
            ("Bags", self.bags_spin, True),
            ("Bag weight", self.bag_weight_spin, True),
            ("Cargo (without bags)", self.cargo_spin, False),
            ("Block fuel", self.fuel_spin, False),
            ("Taxi fuel", self.taxi_spin, True),
            ("Trip fuel", self.trip_spin, True),
        )
        self.standard_widgets = []
        for row, (label, widget, standard) in enumerate(rows):
            label_widget = QLabel(label)
            grid.addWidget(label_widget, row, 0)
            grid.addWidget(widget, row, 1)
            widget.valueChanged.connect(self._on_form_edited)
            if standard:
                self.standard_widgets += [label_widget, widget]
        layout.addWidget(sheet_box)
        layout = QVBoxLayout(self.load_page)
        layout.setContentsMargins(0, 0, 0, 0)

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
        self.loadsheet_button = QPushButton("Loadsheet")
        self.loadsheet_button.clicked.connect(self.show_loadsheet)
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
        controls.addLayout(speed, 2, 0, 1, 2)
        controls.addWidget(self.loadsheet_button, 2, 2)
        layout.addLayout(controls)
        # Expert box (single operations, seed), see set_expert_box()
        self.expert_slot = QVBoxLayout()
        self.expert_slot.setContentsMargins(0, 0, 0, 0)
        layout.addLayout(self.expert_slot)

        ground_box = QGroupBox("Ground services")
        grid = QGridLayout(ground_box)
        self.chocks_label = QLabel()
        self.gpu_label = QLabel()
        self.chocks_dot = make_dot()
        self.gpu_dot = make_dot()
        self.chocks_button = QPushButton("Remove chocks")
        self.chocks_button.clicked.connect(lambda: self._toggle_ground(
            "chocks"))
        self.gpu_button = QPushButton("Disconnect GPU")
        self.gpu_button.clicked.connect(lambda: self._toggle_ground("gpu"))
        self.jetway_label = QLabel()
        self.jetway_dot = make_dot()
        self.jetway_button = QPushButton("Dock jetway")
        self.jetway_button.setToolTip(
            "X-Plane 12 jetways or openSAM. Docks after engine shutdown and "
            "retracts once boarding is complete and the doors are closed")
        self.jetway_button.clicked.connect(
            lambda: self._toggle_ground("jetway"))
        self.ready_button = QPushButton("Ready for departure")
        self.ready_button.setToolTip(
            "Ground crew removes the GPU when EXT PWR is switched off and "
            "the chocks when the parking brake is set (automatic once "
            "loading is complete)")
        self.ready_button.clicked.connect(
            lambda: self._command("ready_for_departure",
                                  what="Ready for departure"))
        grid.addWidget(self.chocks_dot, 0, 0)
        grid.addWidget(self.chocks_label, 0, 1)
        grid.addWidget(self.chocks_button, 0, 2)
        grid.addWidget(self.gpu_dot, 1, 0)
        grid.addWidget(self.gpu_label, 1, 1)
        grid.addWidget(self.gpu_button, 1, 2)
        grid.addWidget(self.jetway_dot, 2, 0)
        grid.addWidget(self.jetway_label, 2, 1)
        grid.addWidget(self.jetway_button, 2, 2)
        grid.addWidget(self.ready_button, 3, 0, 1, 3)
        grid.setColumnStretch(1, 1)
        self.standard_widgets.append(self.ready_button)
        layout.addWidget(ground_box)

        pushback_box = QGroupBox("Pushback")
        grid = QGridLayout(pushback_box)
        self.pushback_dot = make_dot()
        self.pushback_label = QLabel(display.pushback_text({}))
        self.pushback_label.setWordWrap(True)
        pushback_box.setToolTip(
            "The truck comes by itself once loading is complete, chocks and "
            "GPU are removed and the jetway retracts. It connects without a "
            "route and waits; draw the route once cleared by ATC, then "
            "release the parking brake to push")
        self.pushback_request_button = QPushButton("Request pushback")
        self.pushback_request_button.setToolTip(
            "Call the truck again for this departure (after Cancel "
            "pushback or a failure)")
        self.pushback_request_button.clicked.connect(
            lambda: self._command("pushback", {"action": "request"},
                                  "Request pushback"))
        self.pushback_plan_button = QPushButton("Plan pushback")
        self.pushback_plan_button.setToolTip(
            "Opens the Better Pushback planner in X-Plane while the "
            "connected truck waits for the route; draw it and close the "
            "planner")
        self.pushback_plan_button.clicked.connect(
            lambda: self._command("pushback", {"action": "plan"},
                                  "Plan pushback"))
        self.pushback_cancel_button = QPushButton("Cancel pushback")
        self.pushback_cancel_button.setToolTip(
            "Before the truck is called: no truck for this flight. "
            "Afterwards: the truck leaves or stops and disconnects")
        self.pushback_cancel_button.clicked.connect(
            lambda: self._command("pushback", {"action": "cancel"},
                                  "Cancel pushback"))
        grid.addWidget(self.pushback_dot, 0, 0)
        grid.addWidget(self.pushback_label, 0, 1, 1, 3)
        grid.addWidget(self.pushback_request_button, 1, 1)
        grid.addWidget(self.pushback_plan_button, 1, 2)
        grid.addWidget(self.pushback_cancel_button, 1, 3)
        grid.setColumnStretch(1, 1)
        layout.addWidget(pushback_box)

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
        for spin in (self.pax_weight_spin, self.bag_weight_spin,
                     self.cargo_spin, self.fuel_spin, self.taxi_spin,
                     self.trip_spin):
            spin.set_units(units)
        self.update_state(self.state)

    def set_expert_box(self, box):
        """Shows the Expert box below the controls."""
        self.expert_slot.addWidget(box)

    def set_detail_level(self, level):
        for widget in self.standard_widgets:
            widget.setVisible(level != "simple")

    def set_aircraft(self, aircraft):
        self.aircraft = aircraft

    def set_options(self, options):
        """Plugin options: default weights for new loadsheets."""
        first = not self.options
        self.options = options
        loading = options.get("loading") or {}
        defaults = ((self.pax_weight_spin, "default_pax_weight_kg"),
                    (self.bag_weight_spin, "default_bag_weight_kg"))
        if first and not self._form_dirty and not self.state.get("loadsheet"):
            for spin, key in defaults:
                if key in loading:
                    spin.blockSignals(True)
                    spin.set_kg(loading[key])
                    spin.blockSignals(False)

    def loadsheet_payload(self):
        """The form content as set_loadsheet payload (kg)."""
        payload = {
            "source": self.sheet_info.get("source", "manual"),
            "pax": self.pax_spin.value(),
            "pax_weight_kg": round(self.pax_weight_spin.kg(), 1),
            "bags": {"weight_kg": round(self.bag_weight_spin.kg(), 1)},
            "cargo_kg": round(self.cargo_spin.kg(), 1),
            "block_fuel_kg": round(self.fuel_spin.kg(), 1),
            "fuel": {"taxi_kg": round(self.taxi_spin.kg(), 1) or None,
                     "trip_kg": round(self.trip_spin.kg(), 1) or None},
        }
        if self.bags_spin.value() >= 0:
            payload["bags"]["count"] = self.bags_spin.value()
        for key in ("limits", "flight", "plan"):
            if self.sheet_info.get(key):
                payload[key] = self.sheet_info[key]
        if self.expert is not None:
            self.expert.extend_payload(payload)
        return payload

    def update_state(self, state):
        """Show a state message payload from the plugin ({} = unknown)."""
        self.state = state
        connected = bool(state)
        plugin_state = state.get("state")
        self._fill_form(state.get("loadsheet"))
        self._update_buttons(connected, plugin_state, state)
        self._update_progress(state)
        self._update_ground(connected, plugin_state, state)
        self._update_pushback(connected, state)
        self._update_summary(state)

    # ---- SimBrief ---------------------------------------------------------

    def _on_fetch(self):
        pilot = self.pilot_edit.text().strip()
        if not pilot:
            self.log_message.emit("Enter your SimBrief Pilot ID", "warning")
            return
        self.settings.simbrief_id = pilot
        self.fetch_button.setEnabled(False)
        self.fetch_button.setText("Fetching...")
        self.fetcher.fetch(pilot)

    def _fetch_done(self):
        self.fetch_button.setEnabled(True)
        self.fetch_button.setText("Fetch")

    def _on_fetch_failed(self, text):
        self._fetch_done()
        self.log_message.emit(text, "error")

    def _on_fetched(self, ofp):
        self._fetch_done()
        loading = self.options.get("loading") or {}
        sheet = simbrief.to_loadsheet(
            ofp,
            use_simbrief_weights=self.settings.use_simbrief_weights,
            split_bags=self.settings.split_simbrief_bags,
            default_pax_weight_kg=loading.get("default_pax_weight_kg", 84),
            default_bag_weight_kg=loading.get("default_bag_weight_kg", 15),
            bags_per_pax=loading.get("bags_per_pax", 1.0))
        self._set_form(sheet)
        self._form_dirty = True
        fuel = display.format_mass(ofp.block_fuel_kg, self.settings.units)
        self.log_message.emit(f"SimBrief: {ofp.flight_text}, {ofp.pax} pax, "
                              f"block fuel {fuel}", "info")
        icao = (self.aircraft.get("icao") or "").upper()
        if icao and ofp.aircraft_icao and ofp.aircraft_icao.upper() != icao:
            self.log_message.emit(
                f"The flight plan is for a {ofp.aircraft_icao}, "
                f"but the aircraft is a {icao}", "warning")

    def _clear_flight(self):
        self.sheet_info = {}
        self._form_dirty = True
        self._show_flight()

    def _show_flight(self):
        self.plan_changed.emit(self.sheet_info.get("plan") or {})
        flight = self.sheet_info.get("flight") or {}
        if not flight:
            self.flight_label.setText("No flight plan")
            self.clear_button.setEnabled(False)
            return
        name = flight.get("callsign") or (
            f"{flight.get('airline', '')}{flight.get('flight_number', '')}")
        aircraft = " ".join(x for x in (flight.get("aircraft"),
                                        flight.get("registration")) if x)
        self.flight_label.setText(
            f"<b>{name}</b> {flight.get('origin', '')}–"
            f"{flight.get('destination', '')} {aircraft}")
        self.clear_button.setEnabled(True)

    # ---- state display ----------------------------------------------------

    def _set_form(self, sheet):
        """Fill all fields from a loadsheet (plugin or SimBrief)."""
        widgets = (self.pax_spin, self.pax_weight_spin, self.bags_spin,
                   self.bag_weight_spin, self.cargo_spin, self.fuel_spin,
                   self.taxi_spin, self.trip_spin)
        for widget in widgets:
            widget.blockSignals(True)
        bags = sheet.get("bags") or {}
        fuel = sheet.get("fuel") or {}
        self.pax_spin.setValue(int(sheet.get("pax", 0)))
        if sheet.get("pax_weight_kg"):
            self.pax_weight_spin.set_kg(float(sheet["pax_weight_kg"]))
        self.bags_spin.setValue(int(bags.get("count", -1)))
        if bags.get("weight_kg") is not None:
            self.bag_weight_spin.set_kg(float(bags["weight_kg"]))
        self.cargo_spin.set_kg(float(sheet.get("cargo_kg", 0.0)))
        self.fuel_spin.set_kg(float(sheet.get("block_fuel_kg", 0.0)))
        self.taxi_spin.set_kg(float(fuel.get("taxi_kg") or 0.0))
        self.trip_spin.set_kg(float(fuel.get("trip_kg") or 0.0))
        for widget in widgets:
            widget.blockSignals(False)
        self.sheet_info = {key: sheet.get(key) for key in
                           ("source", "limits", "flight", "plan")
                           if sheet.get(key)}
        if self.expert is not None:
            self.expert.set_from_sheet(sheet)
        self._show_flight()

    def _fill_form(self, sheet):
        """Take over the plugin's loadsheet unless the user is editing."""
        if not sheet or self._form_dirty:
            return
        self._set_form(sheet)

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
        self.loadsheet_button.setEnabled(bool(state.get("loadsheet")))

        factor = state.get("time_factor")
        index = self.factor_combo.findData(factor)
        self.factor_combo.setEnabled(connected)
        if index >= 0 and not self.factor_combo.hasFocus():
            self.factor_combo.blockSignals(True)
            self.factor_combo.setCurrentIndex(index)
            self.factor_combo.blockSignals(False)

    def _update_ground(self, connected, plugin_state, state):
        ground = state.get("ground") or {}
        visible = self.aircraft.get("capabilities") or {}
        for kind, label, dot, button, texts, place in (
                ("chocks", self.chocks_label, self.chocks_dot,
                 self.chocks_button,
                 ("Chocks in place", "No chocks", "Placing chocks",
                  "Removing chocks"), ("Place chocks", "Remove chocks")),
                ("gpu", self.gpu_label, self.gpu_dot, self.gpu_button,
                 ("GPU connected", "No GPU", "Connecting GPU",
                  "Disconnecting GPU"), ("Connect GPU", "Disconnect GPU"))):
            on = bool(ground.get(kind))
            pending = ground.get(f"{kind}_pending")
            set_dot(dot, display.ground_dot(on, pending) if state
                    else "unset")
            if not state:
                text = "-"
            elif pending == "on":
                text = texts[2] + "..."
            elif pending == "off":
                text = texts[3] + "..."
            else:
                text = texts[0] if on else texts[1]
            if kind == "chocks" and ground.get("chocks_wait_brake"):
                text = "Chocks stay: parking brake does not hold"
            hidden = state and not visible.get(f"{kind}_visible", True)
            label.setToolTip("Not shown in this aircraft" if hidden else "")
            label.setText(text)
            button.setText(place[1] if on else place[0])
            button.setEnabled(connected and (
                on or plugin_state not in ("DEPARTED", None)))
        self._update_jetway(connected, plugin_state, state, ground)
        armed = bool(ground.get("departure_armed"))
        self.ready_button.setEnabled(
            connected and not armed
            and plugin_state in ("IDLE", "PLANNED", "LOADING", "PAUSED",
                                 "ARRIVED"))
        self.ready_button.setText("Departure rules active" if armed
                                  else "Ready for departure")

    def _update_jetway(self, connected, plugin_state, state, ground):
        caps = self.aircraft.get("capabilities") or {}
        # Older plugins send no jetway fields: no row.
        shown = bool(caps.get("jetway"))
        for widget in (self.jetway_dot, self.jetway_label,
                       self.jetway_button):
            widget.setVisible(shown)
        if not shown:
            return
        on = bool(ground.get("jetway"))
        set_dot(self.jetway_dot,
                display.jetway_dot(ground) if state else "unset")
        self.jetway_label.setText(display.jetway_text(ground) if state
                                  else "-")
        provider = caps.get("jetway_provider")
        self.jetway_label.setToolTip(
            "openSAM" if provider == "opensam"
            else "X-Plane 12 jetways (status not reported, assumed)")
        self.jetway_button.setText("Undock jetway" if on else "Dock jetway")
        self.jetway_button.setEnabled(connected and (
            on or plugin_state not in ("DEPARTED", None)))

    def _update_pushback(self, connected, state):
        pushback = state.get("pushback") or {}
        status = display.pushback_status(pushback)
        usable = connected and status not in ("unavailable", "off")
        for widget in (self.pushback_dot, self.pushback_request_button,
                       self.pushback_plan_button,
                       self.pushback_cancel_button):
            widget.setVisible(usable)
        self.pushback_label.setText(display.pushback_text(pushback))
        if not usable:
            return
        set_dot(self.pushback_dot, display.pushback_dot(pushback))
        idle = status in ("not_requested", "released", "failed")
        self.pushback_request_button.setEnabled(idle)
        self.pushback_plan_button.setEnabled(status == "waiting_route")
        self.pushback_cancel_button.setEnabled(not idle)

    def _toggle_ground(self, kind):
        on = bool((self.state.get("ground") or {}).get(kind))
        self._command("ground", {kind: not on}, what="Ground services")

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
            text = display.op_text(kind, op)
            warning = (op or {}).get("warning")
            if warning:
                # e.g. seat belt signs while fuelling: it continues
                text = (f"{text} \u00b7 " if text else "") + (
                    warning[0].upper() + warning[1:] + "!")
            status.setText(text)
            blocked = bool(op and op.get("blocked")
                           and op.get("status") not in ("idle", "done"))
            blocked = blocked or bool(warning)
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
        deboard_in = (state.get("ground") or {}).get("deboard_in_s")
        if (state.get("ground") or {}).get("deboard_wait_jetway"):
            text += " · deboarding once the jetway is docked"
        elif deboard_in is not None:
            text += (" · deboarding in "
                     f"{display.format_duration(deboard_in) or '0 s'}")
        self.state_label.setText(f"<b>{text}</b>")

        units = self.settings.units
        weights = state.get("weights") or {}
        payload = display.format_mass(weights.get("payload_kg", 0), units)
        fuel = display.format_mass(weights.get("fuel_kg", 0), units)
        total = weights.get("total_kg", 0.0)
        line = (f"Payload {payload} · Fuel {fuel} · "
                f"Total {display.format_mass(total, units)}")
        exceeded = (state.get("limits") or {}).get("exceeded") or []
        if exceeded:
            line += f" · above {', '.join(exceeded)}"
        self.weights_label.setText(line)
        self.weights_label.setStyleSheet(
            "color: #c0392b;" if exceeded else "")

    # ---- actions ----------------------------------------------------------

    def _on_form_edited(self):
        self._form_dirty = True

    def expert_edited(self):
        """An Expert field changed: like an edit of the form."""
        self._on_form_edited()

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
        """Start loading; while loading "Update loadsheet", while
        unloading "Save for next flight": then only the loadsheet."""
        self._send_sheet_then(lambda: self._command(
            "start", {"ops": "all"}, "Start"))

    def start_ops(self, ops, what="Start"):
        """Expert: starts single operations (list of "pax", "cargo",
        "fuel"), also while others are loading."""
        plugin_state = self.state.get("state")
        if plugin_state == "LOADING" and not self._form_dirty:
            self._command("start", {"ops": ops}, what)
            return
        self._send_sheet_then(
            lambda: self._command("start", {"ops": ops}, what),
            also_in=("LOADING",))

    def _send_sheet_then(self, start, also_in=()):
        plugin_state = self.state.get("state")
        payload = self.loadsheet_payload()

        def after_loadsheet(message):
            if not self._reply_ok(message, "Loadsheet"):
                return
            self._form_dirty = False
            if plugin_state in STARTABLE or plugin_state in also_in:
                start()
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
