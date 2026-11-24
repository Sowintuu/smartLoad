"""Application entry point."""

import argparse
import logging
import sys

from PySide6.QtCore import QLocale
from PySide6.QtWidgets import QApplication

from smartload_ui import __version__
from smartload_ui import settings as settings_mod
from smartload_ui.main_window import MainWindow
from smartload_ui.single_instance import SingleInstance

log = logging.getLogger(__name__)


def parse_args(argv):
    parser = argparse.ArgumentParser(
        prog="smartload-ui",
        description="Control window for the smartLoad X-Plane plugin.")
    parser.add_argument("--host", help="plugin host (default from settings)")
    parser.add_argument("--port", type=int,
                        help="plugin port (default from settings)")
    parser.add_argument("--debug", action="store_true",
                        help="verbose logging")
    parser.add_argument("--version", action="version",
                        version=f"%(prog)s {__version__}")
    return parser.parse_args(argv)


def use_english_numbers():
    """Number format of all widgets: the texts are English, and with e.g.
    a German locale "60.000 kg" would read like 60 kg."""
    QLocale.setDefault(QLocale(QLocale.Language.English,
                               QLocale.Country.UnitedStates))


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    logging.basicConfig(
        level=logging.DEBUG if args.debug else logging.INFO,
        format="%(asctime)s %(levelname)s %(name)s: %(message)s")

    app = QApplication(sys.argv[:1])
    app.setApplicationName("smartLoad")
    app.setApplicationVersion(__version__)
    use_english_numbers()

    guard = SingleInstance(parent=app)
    if guard.notify_running():
        log.info("smartLoad UI is already running, showing its window")
        return 0
    guard.listen()

    window = MainWindow(settings_mod.load())
    guard.raise_requested.connect(window.bring_to_front)
    window.show()
    # Command-line values apply to this run only and are not saved.
    window.start(args.host, args.port)
    return app.exec()
