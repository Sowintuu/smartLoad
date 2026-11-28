"""Options window content: settings that do not change every flight.

Tabs: Loading and Ground services (plugin options, set_options), Other
(UI settings; start from X-Plane is a plugin option), Diagnostics (adapter
override, raw inputs, probe, export).
"""

from PySide6.QtCore import Signal
from PySide6.QtWidgets import (
    QButtonGroup, QCheckBox, QComboBox, QDoubleSpinBox, QFormLayout,
    QGroupBox, QHBoxLayout, QLabel, QPushButton, QRadioButton, QSpinBox,
    QTabWidget, QVBoxLayout, QWidget,
)

from smartload_ui import display
from smartload_ui.views.expert import phase_text

# (label, protocol value)
ADAPTERS = (("Automatic", "auto"), ("Generic", "generic"),
            ("ToLiss", "toliss"))

SEQUENCES = (("Realistic (fuel and cargo first)", "realistic"),
             ("Everything at once", "parallel"))


class OptionsView(QWidget):
    """Plugin options are sent with set_options; UI options are local."""

    log_message = Signal(str, str)
    ui_options_changed = Signal()
    adapter_selected = Signal(str)  # auto, generic, toliss
    units_selected = Signal(str)
    on_top_toggled = Signal(bool)

    def __init__(self, connection, settings, parent=None):
        super().__init__(parent)
        self.connection = connection
        self.settings = settings
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        self.tabs = QTabWidget()
        layout.addWidget(self.tabs)

        box = QGroupBox("Loading options")
        form = QFormLayout(box)
        self.sequence = QComboBox()
        for label, value in SEQUENCES:
            self.sequence.addItem(label, value)
        self.fuel_with_pax = QCheckBox("Fuelling with passengers on board")
        self.unload_parallel = QCheckBox(
            "Unload the holds while passengers deboard")
        self.unload_parallel.setToolTip(
            "Off: the holds are unloaded after the last passenger has left")
        self.boarding_delay = QSpinBox()
        self.boarding_delay.setRange(0, 120)
        self.boarding_delay.setSuffix(" min")
        self.fuel_rate = QSpinBox()
        self.fuel_rate.setRange(50, 5000)
        self.fuel_rate.setSingleStep(50)
        self.fuel_rate.setSuffix(" kg/min")
        self.pause_fuel = QCheckBox("Pause fuelling while engines run")
        self.overfill = QCheckBox("Fuel slightly above the order")
        self.overfill.setToolTip(
            "Like a real fueler: up to 0.5 % of the uplift + 20 kg more "
            "(max. 250 kg), never less than ordered")
        self.block_limits = QCheckBox("Block loading above weight limits")
        self.empty_on_load = QCheckBox("Empty aircraft when loaded")
        self.empty_on_load.setToolTip(
            "Remove passengers and cargo when an aircraft is loaded at the "
            "gate (fuel stays)")
        self.continue_paused = QCheckBox("Continue while X-Plane is paused")
        self.fuel_with_pax.setToolTip(
            "Boarding may start before fuelling is complete")
        self.block_limits.setToolTip(
            "Refuse to start if the planned load is above MZFW, MTOW, MLW "
            "or the seats")
        self.pax_weight = QDoubleSpinBox()
        self.pax_weight.setRange(30, 200)
        self.pax_weight.setDecimals(0)
        self.pax_weight.setSuffix(" kg")
        self.bag_weight = QDoubleSpinBox()
        self.bag_weight.setRange(0, 100)
        self.bag_weight.setDecimals(0)
        self.bag_weight.setSuffix(" kg")
        self.bags_per_pax = QDoubleSpinBox()
        self.bags_per_pax.setRange(0, 5)
        self.bags_per_pax.setSingleStep(0.1)
        self.bags_per_pax.setDecimals(1)

        form.addRow("Sequence", self.sequence)
        form.addRow(self.fuel_with_pax)
        form.addRow(self.unload_parallel)
        form.addRow("Latest boarding start", self.boarding_delay)
        self.boarding_delay.setToolTip(
            "After you press Start loading, boarding begins by itself once "
            "fuelling is complete – or after this time if fuelling takes "
            "longer (only with \"Fuelling with passengers on board\")")
        form.addRow("Fuel flow", self.fuel_rate)
        form.addRow(self.pause_fuel)
        form.addRow(self.overfill)
        form.addRow(self.block_limits)
        form.addRow(self.empty_on_load)
        form.addRow(self.continue_paused)
        form.addRow("Std. passenger weight", self.pax_weight)
        form.addRow("Std. bag weight", self.bag_weight)
        form.addRow("Bags per passenger", self.bags_per_pax)
        self.loading_box = box
        self.loading_note = _note()
        self.tabs.addTab(_page(self.loading_note, box), "Loading")

        # widget -> (signal, option key, getter); key None = top level
        self.bindings = (
            (self.sequence, self.sequence.currentIndexChanged, "sequence",
             lambda: self.sequence.currentData()),
            (self.fuel_with_pax, self.fuel_with_pax.toggled, "fuel_with_pax",
             self.fuel_with_pax.isChecked),
            (self.unload_parallel, self.unload_parallel.toggled,
             "unload_parallel", self.unload_parallel.isChecked),
            (self.boarding_delay, self.boarding_delay.valueChanged,
             "boarding_delay_min", self.boarding_delay.value),
            (self.fuel_rate, self.fuel_rate.valueChanged, "fuel_rate_kg_min",
             self.fuel_rate.value),
            (self.pause_fuel, self.pause_fuel.toggled,
             "pause_fuel_engines_running", self.pause_fuel.isChecked),
            (self.overfill, self.overfill.toggled, "fuel_overfill",
             self.overfill.isChecked),
            (self.block_limits, self.block_limits.toggled,
             "block_above_limits", self.block_limits.isChecked),
            (self.empty_on_load, self.empty_on_load.toggled,
             "empty_payload_on_load", self.empty_on_load.isChecked),
            (self.pax_weight, self.pax_weight.valueChanged,
             "default_pax_weight_kg", self.pax_weight.value),
            (self.bag_weight, self.bag_weight.valueChanged,
             "default_bag_weight_kg", self.bag_weight.value),
            (self.bags_per_pax, self.bags_per_pax.valueChanged,
             "bags_per_pax", lambda: round(self.bags_per_pax.value(), 1)),
        )
        for _, signal, key, getter in self.bindings:
            signal.connect(lambda *_, k=key, g=getter: self._send(
                {"loading": {k: g()}}))
        self.continue_paused.toggled.connect(
            lambda on: self._send({"continue_when_paused": on}))

        auto_box = QGroupBox("Ground services")
        auto_form = QFormLayout(auto_box)
        self.auto_checks = {}
        for key, text, tip in (
                ("session_start_ground_services",
                 "Flight start: chocks, GPU and jetway when starting at a "
                 "gate",
                 "The parking brake is released once the chocks are in "
                 "place"),
                ("loaded_chocks_release_brake",
                 "Loading complete: set chocks, release parking brake",
                 "As in the Airbus procedure the aircraft then rests on the "
                 "chocks. Set the parking brake again before pushback; the "
                 "chocks are removed then."),
                ("departure_gpu", "Departure: remove GPU when EXT PWR is off",
                 ""),
                ("departure_chocks",
                 "Departure: remove chocks when the parking brake is set",
                 ""),
                ("remove_on_beacon",
                 "Departure: remove chocks, GPU and jetway at beacon on", ""),
                ("departure_jetway",
                 "Departure: retract jetway when boarded and doors closed",
                 "1-2 min after boarding is complete and all passenger "
                 "doors are closed"),
                ("pushback", "Departure: control Better Pushback",
                 "The truck is called once loading is complete, chocks and "
                 "GPU are removed and the jetway retracts. It connects "
                 "without a route; Plan pushback in the Load tab once "
                 "cleared by ATC. The parking brake stays with the pilot"),
                ("pushback_planner",
                 "Departure: open the pushback planner when the truck is "
                 "connected",
                 "Otherwise press Plan pushback in the Load tab"),
                ("arrival_chocks",
                 "Arrival: set chocks after engine shutdown", ""),
                ("arrival_gpu", "Arrival: set GPU after engine shutdown",
                 ""),
                ("arrival_jetway",
                 "Arrival: dock jetway after engine shutdown",
                 "Automatic deboarding waits until the jetway is docked; "
                 "Deboard starts it at once"),
                ("auto_deboard", "Arrival: deboard automatically", "")):
            check = QCheckBox(text)
            check.setToolTip(tip)
            check.toggled.connect(
                lambda on, k=key: self._send({"auto": {k: on}}))
            auto_form.addRow(check)
            self.auto_checks[key] = check
        self.deboard_delay = QSpinBox()
        self.deboard_delay.setRange(0, 3600)
        self.deboard_delay.setSingleStep(10)
        self.deboard_delay.setSuffix(" s")
        self.deboard_delay.valueChanged.connect(
            lambda v: self._send({"auto": {"deboard_delay_s": v}}))
        auto_form.addRow("Arrival: deboarding starts after",
                         self.deboard_delay)
        self.auto_box = auto_box
        self.auto_note = _note()
        self.tabs.addTab(_page(self.auto_note, auto_box), "Ground services")

        sb_box = QGroupBox("SimBrief")
        sb_form = QFormLayout(sb_box)
        ui_box = QGroupBox("Window")
        ui_form = QFormLayout(ui_box)
        self.use_sb_weights = QCheckBox("Use SimBrief pax and bag weights")
        self.use_sb_weights.setToolTip(
            "Off: use the standard weights and bags per passenger")
        self.split_bags = QCheckBox("Split SimBrief pax weight into bags")
        self.split_bags.setToolTip(
            "SimBrief passenger weights often include the bags. smartLoad "
            "then loads passengers with the standard weight and puts the "
            "rest into bags, so the total stays the same.")
        self.show_loadsheet = QCheckBox("Show final loadsheet automatically")
        self.close_with_sim = QCheckBox("Close when X-Plane quits")
        self.close_with_sim.setToolTip(
            "Also when smartLoad is disabled in X-Plane. Off: the window "
            "stays open and shows \"Not connected\"")
        for box_widget, attr in ((self.use_sb_weights,
                                  "use_simbrief_weights"),
                                 (self.split_bags, "split_simbrief_bags"),
                                 (self.show_loadsheet,
                                  "show_loadsheet_on_complete"),
                                 (self.close_with_sim, "close_with_sim")):
            box_widget.setChecked(getattr(settings, attr))
            box_widget.toggled.connect(
                lambda on, a=attr: self._set_ui_option(a, on))
            (sb_form if "simbrief" in attr else ui_form).addRow(box_widget)
        units_row = QHBoxLayout()
        self.unit_buttons = {}
        group = QButtonGroup(self)
        for units in display.UNITS:
            button = QRadioButton(units)
            button.setChecked(units == settings.units)
            button.toggled.connect(
                lambda on, u=units: on and self.units_selected.emit(u))
            group.addButton(button)
            units_row.addWidget(button)
            self.unit_buttons[units] = button
        units_row.addStretch(1)
        ui_form.addRow("Units", units_row)
        self.on_top = QCheckBox("Always on top")
        self.on_top.setChecked(settings.always_on_top)
        self.on_top.setToolTip("Has no effect under Wayland (KDE: use "
                               "\"Keep Above Others\" of the window menu)")
        self.on_top.toggled.connect(self.on_top_toggled)
        ui_form.addRow(self.on_top)
        start_box = QGroupBox("Start from X-Plane")
        start_layout = QVBoxLayout(start_box)
        self.auto_start = QCheckBox("Start this window with each flight")
        self.auto_start.setToolTip(
            "X-Plane starts the window a few seconds after a flight is "
            "loaded, unless it is already open. By hand: Plugins → "
            "smartLoad → Start control window, or the command "
            "smartLoad/start_ui")
        self.auto_start.toggled.connect(
            lambda on: self._send({"ui": {"auto_start": on}}))
        start_layout.addWidget(self.auto_start)
        self.start_box = start_box
        self.start_note = _note()
        self.tabs.addTab(_page(sb_box, ui_box, self.start_note, start_box),
                         "Other")

        diag_box = QGroupBox("Diagnostics")
        diag = QVBoxLayout(diag_box)
        adapter_row = QHBoxLayout()
        self.adapter = QComboBox()
        for text, value in ADAPTERS:
            self.adapter.addItem(text, value)
        self.adapter.setToolTip(
            "For this aircraft until another one loads; only without a "
            "loadsheet")
        self.adapter.currentIndexChanged.connect(self._on_adapter)
        adapter_row.addWidget(QLabel("Adapter"))
        adapter_row.addWidget(self.adapter, 1)
        diag.addLayout(adapter_row)
        self.phase_label = QLabel("-")
        self.phase_label.setWordWrap(True)
        self.phase_label.setToolTip("What smartLoad reads from the aircraft")
        diag.addWidget(self.phase_label)
        diag_row = QHBoxLayout()
        diag.addLayout(diag_row)
        self.probe_button = QPushButton("Run dataref probe")
        self.probe_button.setToolTip(
            "Check every dataref and command smartLoad uses for this "
            "aircraft")
        self.export_button = QPushButton("Export aircraft profile")
        self.export_button.setToolTip(
            "Write a profile skeleton with the values from the sim to the "
            "smartLoad/exports folder")
        self.probe_button.clicked.connect(self._probe)
        self.export_button.clicked.connect(self._export)
        diag_row.addWidget(self.probe_button)
        diag_row.addWidget(self.export_button)
        self.diag_box = diag_box
        self.diag_note = _note()
        self.tabs.addTab(_page(self.diag_note, diag_box), "Diagnostics")
        self._have_options = False
        self.set_connected(False)

    def set_connected(self, connected):
        """Plugin options can only be changed through the plugin.

        Offline, the last known values stay visible but read-only; the
        Other tab (UI settings) is always available.
        """
        editable = connected and self._have_options
        self.loading_box.setEnabled(editable)
        self.auto_box.setEnabled(editable)
        self.start_box.setEnabled(editable)
        self.diag_box.setEnabled(connected)
        if connected:
            text = "" if self._have_options else "Waiting for the plugin..."
        elif self._have_options:
            text = ("Not connected: last known values. Connect to X-Plane "
                    "to change these options.")
        else:
            text = ("Not connected: the options appear when smartLoad "
                    "runs in X-Plane.")
        for note in (self.loading_note, self.auto_note, self.start_note):
            note.setText(text)
            note.setVisible(bool(text))
        self.diag_note.setText("Not connected." if not connected else "")
        self.diag_note.setVisible(not connected)

    def plugin_options_editable(self):
        return self.loading_box.isEnabled()

    def set_aircraft(self, aircraft):
        index = self.adapter.findData(aircraft.get("adapter_override")
                                      or "auto")
        self.adapter.blockSignals(True)
        self.adapter.setCurrentIndex(max(index, 0))
        self.adapter.blockSignals(False)

    def update_state(self, state):
        self.phase_label.setText("Raw inputs: "
                                 + phase_text(state.get("phase")))
        # Another adapter sets the aircraft up again: only without a
        # loadsheet.
        self.adapter.setEnabled(state.get("state") == "IDLE")

    def set_units(self, units):
        button = self.unit_buttons.get(units)
        if button is not None and not button.isChecked():
            button.blockSignals(True)
            button.setChecked(True)
            button.blockSignals(False)

    def _on_adapter(self, *_):
        self.adapter_selected.emit(self.adapter.currentData())

    def _probe(self):
        def on_reply(message):
            if message.get("type") == "probe_result":
                for text, level in display.probe_lines(message["payload"]):
                    self.log_message.emit(text, level)
            else:
                self.log_message.emit(
                    f"Probe failed: {message['payload'].get('message')}",
                    "error")

        self.connection.send("probe", None, on_reply)

    def _export(self):
        def on_reply(message):
            if message.get("type") == "export_result":
                self.log_message.emit(
                    f"Profile exported to {message['payload'].get('file')}",
                    "info")
            else:
                self.log_message.emit(
                    f"Export failed: {message['payload'].get('message')}",
                    "error")

        self.connection.send("export_profile", None, on_reply)

    def update_options(self, options):
        """Show the plugin's options (blocks signals while doing it)."""
        loading = options.get("loading") or {}
        autos = options.get("auto") or {}
        widgets = ([b[0] for b in self.bindings]
                   + [self.continue_paused, self.deboard_delay,
                      self.auto_start]
                   + list(self.auto_checks.values()))
        for widget in widgets:
            widget.blockSignals(True)
        index = self.sequence.findData(loading.get("sequence"))
        if index >= 0:
            self.sequence.setCurrentIndex(index)
        for widget, key in ((self.fuel_with_pax, "fuel_with_pax"),
                            (self.unload_parallel, "unload_parallel"),
                            (self.pause_fuel, "pause_fuel_engines_running"),
                            (self.overfill, "fuel_overfill"),
                            (self.block_limits, "block_above_limits"),
                            (self.empty_on_load, "empty_payload_on_load")):
            widget.setChecked(bool(loading.get(key)))
        for widget, key in ((self.boarding_delay, "boarding_delay_min"),
                            (self.fuel_rate, "fuel_rate_kg_min"),
                            (self.pax_weight, "default_pax_weight_kg"),
                            (self.bag_weight, "default_bag_weight_kg"),
                            (self.bags_per_pax, "bags_per_pax")):
            if key in loading:
                widget.setValue(loading[key])
        self.continue_paused.setChecked(
            bool(options.get("continue_when_paused")))
        for key, check in self.auto_checks.items():
            check.setChecked(bool(autos.get(key)))
        if "deboard_delay_s" in autos:
            self.deboard_delay.setValue(int(autos["deboard_delay_s"]))
        self.auto_start.setChecked(
            bool((options.get("ui") or {}).get("auto_start")))
        for widget in widgets:
            widget.blockSignals(False)
        self._have_options = True

    def _send(self, payload):
        def on_reply(message):
            if message.get("type") == "error":
                self.log_message.emit(
                    f"Option not saved: {message['payload'].get('message')}",
                    "error")

        self.connection.send("set_options", payload, on_reply)

    def _set_ui_option(self, attr, value):
        setattr(self.settings, attr, value)
        self.ui_options_changed.emit()


def _note():
    label = QLabel()
    label.setWordWrap(True)
    label.setStyleSheet("color: #d35400;")
    label.setVisible(False)
    return label


def _page(*boxes):
    """A tab page with the group boxes at the top."""
    page = QWidget()
    layout = QVBoxLayout(page)
    for box in boxes:
        layout.addWidget(box)
    layout.addStretch(1)
    return page
