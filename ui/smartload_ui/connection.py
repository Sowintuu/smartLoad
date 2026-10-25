"""TCP connection to the smartLoad plugin.

Connects, performs the hello handshake and reconnects automatically while
the plugin is not reachable.
"""

import enum
import itertools
import logging

from PySide6.QtCore import QObject, QTimer, Signal
from PySide6.QtNetwork import QAbstractSocket, QTcpSocket

from smartload_ui import __version__
from smartload_ui.protocol import PROTOCOL_VERSION, LineDecoder, encode

log = logging.getLogger(__name__)

RECONNECT_MS = 2000


class ConnectionState(enum.Enum):
    DISCONNECTED = "disconnected"  # stopped, or rejected by the plugin
    CONNECTING = "connecting"      # trying to reach the plugin
    HANDSHAKE = "handshake"        # TCP connected, waiting for welcome
    CONNECTED = "connected"        # welcome received


class PluginConnection(QObject):
    """Connection to the plugin. All signals are emitted in the Qt thread."""

    state_changed = Signal(object)    # ConnectionState
    message_received = Signal(dict)   # every message from the plugin
    problem = Signal(str)             # human-readable error text

    def __init__(self, parent=None):
        super().__init__(parent)
        self._host = "127.0.0.1"
        self._port = 0
        self._state = ConnectionState.DISCONNECTED
        self._welcome = None
        self._ids = itertools.count(1)
        self._decoder = LineDecoder()
        self._socket = QTcpSocket(self)
        self._socket.connected.connect(self._on_connected)
        self._socket.disconnected.connect(self._on_disconnected)
        self._socket.readyRead.connect(self._on_ready_read)
        self._socket.errorOccurred.connect(self._on_error)
        self._timer = QTimer(self)
        self._timer.setSingleShot(True)
        self._timer.timeout.connect(self._try_connect)
        self._active = False
        self._pending = {}  # request id -> reply callback

    @property
    def state(self):
        return self._state

    @property
    def welcome(self):
        """Payload of the plugin's welcome message, or None."""
        return self._welcome

    @property
    def address(self):
        return f"{self._host}:{self._port}"

    def connect_to(self, host, port):
        """Start (or restart) connecting to host:port."""
        self.disconnect_from()
        self._host = host
        self._port = port
        self._active = True
        self._try_connect()

    def disconnect_from(self):
        """Close the connection and stop reconnecting."""
        self._active = False
        self._timer.stop()
        self._socket.abort()
        self._set_state(ConnectionState.DISCONNECTED)

    def send(self, msg_type, payload=None, on_reply=None):
        """Send a message. Returns its id, or None if not connected.

        on_reply(message) is called with the plugin's answer to this
        request (an "ack", "error" or other message carrying the id).
        """
        if self._socket.state() != QAbstractSocket.ConnectedState:
            return None
        msg_id = next(self._ids)
        if on_reply is not None:
            self._pending[msg_id] = on_reply
        self._socket.write(encode(msg_type, payload, msg_id))
        return msg_id

    # ---- internals --------------------------------------------------------

    def _set_state(self, state):
        if state is not ConnectionState.CONNECTED:
            self._welcome = None
        if state in (ConnectionState.CONNECTING,
                     ConnectionState.DISCONNECTED):
            # Replies to these requests will never arrive.
            self._pending.clear()
        if state is not self._state:
            self._state = state
            self.state_changed.emit(state)

    def _try_connect(self):
        if not self._active:
            return
        self._decoder.reset()
        self._set_state(ConnectionState.CONNECTING)
        self._socket.abort()
        self._socket.connectToHost(self._host, self._port)

    def _schedule_reconnect(self):
        if self._active and not self._timer.isActive():
            self._set_state(ConnectionState.CONNECTING)
            self._timer.start(RECONNECT_MS)

    def _on_connected(self):
        log.info("Connected to %s, sending hello", self.address)
        self._set_state(ConnectionState.HANDSHAKE)
        self.send("hello", {
            "client": f"smartLoad UI {__version__}",
            "version": __version__,
            "protocol": PROTOCOL_VERSION,
        })

    def _on_disconnected(self):
        log.info("Disconnected from %s", self.address)
        self._schedule_reconnect()

    def _on_error(self, error):
        if error != QAbstractSocket.RemoteHostClosedError:
            log.debug("Socket error: %s", self._socket.errorString())
        self._socket.abort()
        self._schedule_reconnect()

    def _on_ready_read(self):
        data = bytes(self._socket.readAll())
        for message in self._decoder.feed(data):
            self._handle(message)

    def _handle(self, message):
        msg_type = message["type"]
        payload = message["payload"]
        if msg_type == "welcome":
            self._welcome = payload
            self._set_state(ConnectionState.CONNECTED)
        elif msg_type == "error":
            code = payload.get("code", "")
            text = payload.get("message", code)
            if code == "protocol_unsupported":
                # Reconnecting would only fail again.
                self.problem.emit(text)
                self.disconnect_from()
                return
            if code == "too_many_clients":
                self.problem.emit(text)
        callback = self._pending.pop(message.get("id"), None)
        if callback is not None:
            callback(message)
        self.message_received.emit(message)
