"""One control window per user.

X-Plane can start the window (menu, key command or with each flight,
SPEC 12.6). A second start finds the running window through a local
socket, asks it to come to the front and exits.
"""

import getpass
import logging
import re

from PySide6.QtCore import QObject, Signal
from PySide6.QtNetwork import QLocalServer, QLocalSocket

log = logging.getLogger(__name__)

RAISE = b"raise\n"


def server_name():
    """Local socket name, per user (named pipes on Windows are global)."""
    try:
        user = getpass.getuser()
    except (KeyError, OSError):
        user = "user"
    return "smartLoad-UI-" + re.sub(r"[^A-Za-z0-9_.-]", "_", user)


class SingleInstance(QObject):
    raise_requested = Signal()

    def __init__(self, name=None, parent=None):
        super().__init__(parent)
        self.name = name or server_name()
        self._server = None

    def notify_running(self, timeout_ms=500):
        """True if another window runs; it was asked to come to the front."""
        socket = QLocalSocket()
        socket.connectToServer(self.name)
        if not socket.waitForConnected(timeout_ms):
            return False
        socket.write(RAISE)
        socket.waitForBytesWritten(timeout_ms)
        socket.disconnectFromServer()
        return True

    def listen(self):
        """Become the running window. False if that is not possible (the
        window works anyway, only without the check)."""
        server = QLocalServer(self)
        server.setSocketOptions(QLocalServer.UserAccessOption)
        if not server.listen(self.name):
            # A window that crashed can leave its socket file (Unix).
            QLocalServer.removeServer(self.name)
            if not server.listen(self.name):
                log.warning("Single-instance check not available: %s",
                            server.errorString())
                return False
        server.newConnection.connect(self._on_connection)
        self._server = server
        return True

    def close(self):
        if self._server is not None:
            self._server.close()
            self._server.deleteLater()
            self._server = None

    def _on_connection(self):
        # The other start writes at once and exits: reading right here
        # keeps no socket objects around.
        while self._server is not None and \
                self._server.hasPendingConnections():
            socket = self._server.nextPendingConnection()
            if socket.bytesAvailable() or socket.waitForReadyRead(500):
                if RAISE.strip() in bytes(socket.readAll()):
                    self.raise_requested.emit()
            socket.disconnectFromServer()
            socket.deleteLater()
