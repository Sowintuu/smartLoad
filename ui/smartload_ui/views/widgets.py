"""Small widgets shared by the views."""

from PySide6.QtWidgets import QLabel

from smartload_ui import display

DOT_TIPS = {"set": "In place / open", "moving": "Being placed or moved",
            "unset": "Not in place / closed", "failed": "Failed"}


def make_dot():
    """A status dot (O-16); grey until set_dot() says otherwise."""
    label = QLabel(display.DOT)
    set_dot(label, "unset")
    return label


def set_dot(label, kind):
    """kind: 'set' (green), 'moving' (orange) or 'unset' (grey)."""
    label.setStyleSheet(f"color: {display.DOT_COLORS[kind]};")
    label.setToolTip(DOT_TIPS[kind])
    label.setProperty("dot", kind)
