"""Weights tab: weights against limits, CG, fuel, tanks and holds."""

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QGridLayout, QGroupBox, QLabel, QProgressBar, QVBoxLayout, QWidget,
)

from smartload_ui import display
from smartload_ui.views.expert import cg_text, fuel_text

# (row title, weights key, limit key, plan key)
WEIGHT_ROWS = (
    ("Zero fuel weight", "zfw_kg", "mzfw_kg", "zfw_kg"),
    ("Take-off weight", "tow_kg", "mtow_kg", "tow_kg"),
    ("Landing weight", "law_kg", "mlw_kg", "law_kg"),
)
COLUMNS = ("", "Plan", "Target", "Actual", "Max")
RED = "color: #c0392b;"


class DetailsView(QWidget):
    def __init__(self, settings, parent=None):
        super().__init__(parent)
        self.settings = settings
        self.aircraft = {}
        self.state = {}
        # plan of the form (SimBrief), shown before the loadsheet is sent
        self.form_plan = {}
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)

        self.weights_box = QGroupBox("Weights (kg)")
        box = self.weights_box
        grid = QGridLayout(box)
        for col, title in enumerate(COLUMNS):
            label = QLabel(f"<b>{title}</b>")
            label.setAlignment(Qt.AlignRight)
            grid.addWidget(label, 0, col)
        self.weight_cells = {}
        for row, (title, key, _, _) in enumerate(WEIGHT_ROWS, start=1):
            grid.addWidget(QLabel(title), row, 0)
            cells = []
            for col in range(1, len(COLUMNS)):
                cell = QLabel("-")
                cell.setAlignment(Qt.AlignRight)
                grid.addWidget(cell, row, col)
                cells.append(cell)
            self.weight_cells[key] = cells
        self.cg_label = QLabel()
        grid.addWidget(self.cg_label, len(WEIGHT_ROWS) + 1, 0, 1,
                       len(COLUMNS))
        self.fuel_label = QLabel("-")
        grid.addWidget(self.fuel_label, len(WEIGHT_ROWS) + 2, 0, 1,
                       len(COLUMNS))
        grid.setColumnStretch(0, 1)
        layout.addWidget(box)

        self.tank_box = QGroupBox("Fuel tanks")
        self.tank_grid = QGridLayout(self.tank_box)
        layout.addWidget(self.tank_box)
        self.hold_box = QGroupBox("Cargo holds")
        self.hold_grid = QGridLayout(self.hold_box)
        layout.addWidget(self.hold_box)
        self.tank_rows = []
        self.hold_rows = []

    # ---- public -----------------------------------------------------------

    def set_aircraft(self, aircraft):
        self.aircraft = aircraft
        self.tank_rows = self._make_rows(
            self.tank_grid, [t.get("name", "?") for t in
                             aircraft.get("tanks") or []])
        self.hold_rows = self._make_rows(
            self.hold_grid, [h.get("name", "?") for h in
                             aircraft.get("holds") or []])
        self.update_state(self.state)

    def set_form_plan(self, plan):
        self.form_plan = plan or {}
        self._update_weights(self.state)

    def update_state(self, state):
        self.state = state
        self._update_weights(state)
        self._update_parts(state)

    # ---- internals --------------------------------------------------------

    @staticmethod
    def _make_rows(grid, names):
        while grid.count():
            item = grid.takeAt(0)
            if item.widget() is not None:
                item.widget().deleteLater()
        rows = []
        for row, name in enumerate(names):
            bar = QProgressBar()
            bar.setRange(0, 100)
            bar.setTextVisible(False)
            bar.setMaximumHeight(10)
            amount = QLabel("-")
            amount.setAlignment(Qt.AlignRight)
            grid.addWidget(QLabel(name), row, 0)
            grid.addWidget(bar, row, 1)
            grid.addWidget(amount, row, 2)
            rows.append((bar, amount))
        grid.setColumnStretch(1, 1)
        return rows

    def _update_weights(self, state):
        units = self.settings.units
        sheet = state.get("loadsheet") or {}
        plan = self.form_plan or sheet.get("plan") or {}
        target = state.get("target_weights") or {}
        actual = state.get("weights") or {}
        limits = state.get("limits") or {}

        self.weights_box.setTitle(f"Weights ({units})")
        self.cg_label.setText(cg_text(state))
        self.cg_label.setVisible(bool(self.cg_label.text()))
        fuel_kg = (state.get("current") or {}).get("fuel_kg")
        self.fuel_label.setText(
            "Fuel on board: " + fuel_text(
                fuel_kg, self.aircraft.get("fuel_density_kg_l"), units)
            if fuel_kg is not None else "")

        def fmt(value):
            return f"{display.kg_to_unit(value, units):,.0f}" if value else "-"

        for _, key, limit_key, plan_key in WEIGHT_ROWS:
            plan_cell, target_cell, actual_cell, max_cell = \
                self.weight_cells[key]
            limit = limits.get(limit_key)
            plan_cell.setText(fmt(plan.get(plan_key)))
            target_cell.setText(fmt(target.get(key)))
            actual_cell.setText(fmt(actual.get(key)))
            max_cell.setText(fmt(limit))
            for cell, value in ((target_cell, target.get(key)),
                                (actual_cell, actual.get(key))):
                over = bool(limit and value and value > limit + 0.5)
                cell.setStyleSheet(RED if over else "")

    def _update_parts(self, state):
        units = self.settings.units
        current = state.get("current") or {}
        target = state.get("target") or {}
        bag_kg = ((state.get("loadsheet") or {}).get("bags") or {}).get(
            "weight_kg", 15.0)

        tanks_cur = current.get("tanks") or []
        tanks_tgt = target.get("tanks") or []
        info = self.aircraft.get("tanks") or []
        for i, (bar, amount) in enumerate(self.tank_rows):
            cur = tanks_cur[i] if i < len(tanks_cur) else 0.0
            tgt = tanks_tgt[i] if i < len(tanks_tgt) else 0.0
            cap = info[i].get("capacity_kg", 0) if i < len(info) else 0
            bar.setValue(round(100 * cur / cap) if cap else 0)
            amount.setText(display.format_mass(cur, units))
            bar.setToolTip(f"Target {display.format_mass(tgt, units)}")

        holds_cur = current.get("holds") or []
        holds_tgt = target.get("holds") or []
        for i, (bar, amount) in enumerate(self.hold_rows):
            cur = holds_cur[i] if i < len(holds_cur) else {}
            tgt = holds_tgt[i] if i < len(holds_tgt) else {}
            cur_kg = cur.get("cargo_kg", 0.0) + cur.get("bags", 0) * bag_kg
            tgt_kg = tgt.get("cargo_kg", 0.0) + tgt.get("bags", 0) * bag_kg
            # nothing planned and nothing in it: empty bar, not "100 %"
            bar.setValue(round(100 * cur_kg / tgt_kg) if tgt_kg else 0)
            amount.setText(f"{cur.get('bags', 0)}/{tgt.get('bags', 0)} bags, "
                           f"{display.format_mass(cur_kg, units)}")
            bar.setToolTip(f"Target {display.format_mass(tgt_kg, units)}")
